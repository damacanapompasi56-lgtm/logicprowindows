#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "BinaryData.h"
#include "Lang.h"

// UI text is written in the sources as UTF-8 (MSVC builds with /utf-8); this turns it into a juce::String, in English
// when that language is chosen (Settings > Genel > Dil; see Lang.h)
inline juce::String tr (const char* utf8)
{
    if (lang::english())
        if (const auto* en = lang::lookup (utf8)) return juce::String::fromUTF8 (en);
    return juce::String::fromUTF8 (utf8);
}

// capitals that also work for Turkish (i -> İ, ı -> I, ş -> Ş ...), for small captions
inline juce::String upper (const juce::String& s)
{
    juce::String out;
    for (auto c : s)
    {
        switch (c)
        {
            case 0x69:  out << juce::String::charToString ((juce::juce_wchar) 0x130); break; // i
            case 0x131: out << "I"; break;                                                 // ı
            case 0x15f: out << juce::String::charToString ((juce::juce_wchar) 0x15e); break; // ş
            case 0x11f: out << juce::String::charToString ((juce::juce_wchar) 0x11e); break; // ğ
            case 0xfc:  out << juce::String::charToString ((juce::juce_wchar) 0xdc); break;  // ü
            case 0xf6:  out << juce::String::charToString ((juce::juce_wchar) 0xd6); break;  // ö
            case 0xe7:  out << juce::String::charToString ((juce::juce_wchar) 0xc7); break;  // ç
            default:    out << juce::String::charToString (juce::CharacterFunctions::toUpperCase (c));
        }
    }
    return out;
}

// the whole UI draws with the SF Pro files that are compiled into the exe (BinaryData, see CMakeLists.txt), so nothing
// depends on what is installed on the machine. weights are found from the file names; a weight that is missing falls
// back to the nearest one. small sizes use the Text family when it is there, otherwise Display.
//
// use: names, buttons, menus, labels = regular; selected tab, active button, value boxes = medium;
// window titles and the small LCD captions (BAR, BEAT, TEMPO) = semibold; big LCD digits = light
class Fonts
{
public:
    enum Weight { wThin = 100, wLight = 300, wRegular = 400, wMedium = 500, wSemibold = 600, wBold = 700 };

    static juce::Font light (float h)          { return make (wLight, h); }
    static juce::Font regular (float h)        { return make (wRegular, h); }
    static juce::Font medium (float h)         { return make (wMedium, h); }
    static juce::Font semibold (float h)       { return make (wSemibold, h); }
    static juce::Font semiboldItalic (float h) { return make (wSemibold, h, true); }

    static juce::Font make (int weight, float height, bool italic = false)
    {
        if (auto t = get().pick (weight, italic, height))
            return juce::Font (juce::FontOptions (t).withHeight (height));
        return juce::Font (juce::FontOptions (height)); // no font files at all: the system sans
    }

    // the typeface for a font that asks for the default sans: bold maps to semibold, italic is kept
    static juce::Typeface::Ptr forDefault (const juce::Font& f)
    {
        return get().pick (f.isBold() ? wSemibold : wRegular, f.isItalic(), f.getHeight());
    }

    static bool available() { return ! get().faces.empty(); }
    static void shutdown() { get().faces.clear(); } // before JUCE goes down: the typefaces hold native handles

    // which weights were found (for the About box and the self-test)
    static juce::StringArray describe()
    {
        juce::StringArray out;
        for (auto& f : get().faces)
            out.add (juce::String (f.text ? "Text " : "Display ") + juce::String (f.weight) + (f.italic ? " italic" : ""));
        return out;
    }

    // width of text where every digit takes the same cell, so changing numbers do not jitter
    static float tabularWidth (const juce::String& text, const juce::Font& font)
    {
        const float cell = digitCell (font);
        float w = 0.0f;
        for (auto ch : text)
            w += juce::CharacterFunctions::isDigit (ch) ? cell : advance (font, juce::String::charToString (ch));
        return w;
    }

    // draws text with tabular figures: each digit is centred in a cell as wide as the widest digit
    static void drawTabular (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                             juce::Justification just, const juce::Font& font)
    {
        g.setFont (font);
        const float cell = digitCell (font), total = tabularWidth (text, font);
        float x = area.getX();
        if (just.testFlags (juce::Justification::horizontallyCentred)) x = area.getCentreX() - total * 0.5f;
        else if (just.testFlags (juce::Justification::right)) x = area.getRight() - total;

        for (auto ch : text)
        {
            const auto s = juce::String::charToString (ch);
            const float w = juce::CharacterFunctions::isDigit (ch) ? cell : advance (font, s);
            g.drawText (s, juce::Rectangle<float> (x, area.getY(), w, area.getHeight()),
                        juce::Justification::centred, false);
            x += w;
        }
    }

private:
    struct Face
    {
        juce::Typeface::Ptr typeface;
        int weight = 400;
        bool italic = false, text = false;
    };

    std::vector<Face> faces;

    static Fonts& get()
    {
        static Fonts instance;
        return instance;
    }

    Fonts()
    {
        for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        {
            const auto* resource = BinaryData::namedResourceList[i];
            const juce::String file (BinaryData::getNamedResourceOriginalFilename (resource));
            if (! file.endsWithIgnoreCase (".otf") && ! file.endsWithIgnoreCase (".ttf")) continue;

            int size = 0;
            const auto* data = BinaryData::getNamedResource (resource, size);
            if (data == nullptr || size <= 0) continue;

            Face f;
            f.typeface = juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
            if (f.typeface == nullptr) continue;
            parseName (file, f);
            faces.push_back (f);
        }
    }

    // SFPRODISPLAYSEMIBOLDITALIC.OTF, SF-Pro-Text-Medium.otf, ... -> family, weight, italic
    static void parseName (const juce::String& fileName, Face& f)
    {
        const auto n = fileName.toUpperCase().removeCharacters (" -_");
        f.italic = n.contains ("ITALIC");
        f.text = n.contains ("TEXT");
        static const std::pair<const char*, int> names[] {
            { "ULTRALIGHT", 200 }, { "EXTRALIGHT", 200 }, { "THIN", 100 }, { "LIGHT", 300 }, { "REGULAR", 400 },
            { "MEDIUM", 500 }, { "SEMIBOLD", 600 }, { "DEMIBOLD", 600 }, { "EXTRABOLD", 800 }, { "HEAVY", 800 },
            { "BLACK", 900 }, { "BOLD", 700 } };
        f.weight = 400;
        for (auto& [key, w] : names)
            if (n.contains (key)) { f.weight = w; break; }
    }

    // family (Text under 20 px if there is one), then upright or italic as asked if there is one, then the nearest weight
    juce::Typeface::Ptr pick (int weight, bool italic, float height) const
    {
        if (faces.empty()) return nullptr;

        auto has = [this] (auto pred) { return std::any_of (faces.begin(), faces.end(), pred); };
        const bool wantText = height < 20.0f;
        const bool familyOk = has ([wantText] (const Face& f) { return f.text == wantText; });
        const bool styleOk = has ([&] (const Face& f) { return f.italic == italic && (! familyOk || f.text == wantText); });

        const Face* best = nullptr;
        int bestScore = 1 << 30;
        for (auto& f : faces)
        {
            if (familyOk && f.text != wantText) continue;
            if (styleOk && f.italic != italic) continue;
            const int score = std::abs (f.weight - weight) * 2 + (f.weight < weight ? 1 : 0); // ties go to the heavier one
            if (score < bestScore) { bestScore = score; best = &f; }
        }
        return best != nullptr ? best->typeface : faces.front().typeface;
    }

    static float advance (const juce::Font& font, const juce::String& s)
    {
        return juce::GlyphArrangement::getStringWidth (font, s);
    }

    static float digitCell (const juce::Font& font)
    {
        float cell = 0.0f;
        for (char d = '0'; d <= '9'; ++d)
            cell = juce::jmax (cell, advance (font, juce::String::charToString ((juce::juce_wchar) d)));
        return cell;
    }
};

// every weight resolves (missing ones fall back) and tabular digits all get the same width
inline bool fontSelfTest()
{
    if (! Fonts::available()) return true; // built without font files: the system sans is used, nothing to check
    bool ok = true;
    for (int w : { 100, 300, 400, 500, 600, 700, 900 })
        for (bool italic : { false, true })
            for (float h : { 9.0f, 24.0f })
                ok = ok && Fonts::make (w, h, italic).getTypefacePtr() != nullptr;
    const auto f = Fonts::light (24.0f);
    return ok && std::abs (Fonts::tabularWidth ("111", f) - Fonts::tabularWidth ("888", f)) < 0.01f;
}
