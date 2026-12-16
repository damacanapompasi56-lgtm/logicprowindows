#pragma once
#include "Settings.h"

// the start page: on the left the logo and the program's name, in the middle two large cards (Yeni Proje, Proje Aç)
// with the choice of an empty project or a Beat project, on the right the recent projects (a small picture of their
// tracks, the name and the date; a click opens one), the version at the bottom. picking anything opens the main view
class StartPage : public juce::Component
{
public:
    std::function<void (const juce::String&)> onNew; // template name ("" = empty)
    std::function<void()> onOpen, onSettings;
    std::function<void (const juce::File&)> onRecent;

    StartPage (juce::RecentlyOpenedFilesList& r, juce::AudioDeviceManager& d) : recent (r), devices (d)
    {
        setWantsKeyboardFocus (false);
        setRepaintsOnMouseActivity (true);
        refresh();
    }

    void refresh()
    {
        items.clear();
        for (int i = 0; i < recent.getNumFiles(); ++i)
        {
            const auto f = recent.getFile (i);
            if (! f.existsAsFile()) continue;
            Item it;
            it.file = f;
            it.when = f.getLastModificationTime();
            readPreview (f, it);
            items.push_back (std::move (it));
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        const auto mouse = getMouseXYRelative();

        // background: graphite with a soft light from the upper left
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff23272e), 0.0f, 0.0f, juce::Colour (0xff15171b), 0.0f, r.getHeight(), false));
        g.fillAll();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x223d7fd0), r.getWidth() * 0.18f, r.getHeight() * 0.2f,
                                                 juce::Colours::transparentBlack, r.getWidth() * 0.6f, r.getHeight() * 0.9f, true));
        g.fillAll();

        // left: logo, name, tagline; audio status and settings at the bottom
        DeskLook::drawLogo (g, logoArea.toFloat());
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (26.0f));
        g.drawText (APP_NAME, brand.getX(), logoArea.getBottom() + 18, brand.getWidth(), 34, juce::Justification::centred);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (13.0f));
        g.drawText (tr ("Kayıt  ·  Düzenleme  ·  Miks"), brand.getX(), logoArea.getBottom() + 54, brand.getWidth(), 20, juce::Justification::centred);

        auto* dev = devices.getCurrentAudioDevice();
        const auto status = dev == nullptr ? tr ("Ses aygıtı açık değil")
                                           : dev->getName() + tr ("  ·  ") + juce::String (dev->getCurrentSampleRate() / 1000.0, 1)
                                                 + tr (" kHz  ·  ") + juce::String (dev->getCurrentBufferSizeSamples()) + tr (" örnek");
        g.setFont (Fonts::regular (11.5f));
        g.drawFittedText (status, brand.getX(), settingsLink.getY() - 26, brand.getWidth(), 18, juce::Justification::centred, 1);
        const bool overSettings = settingsLink.contains (mouse);
        DeskLook::drawGlass (g, settingsLink.toFloat(), 6.0f);
        if (overSettings) { g.setColour (juce::Colours::white.withAlpha (0.06f)); g.fillRoundedRectangle (settingsLink.toFloat().reduced (1.0f), 5.0f); }
        g.setColour (theme::text);
        g.setFont (Fonts::medium (12.5f));
        g.drawText (tr ("Ses ve ayarlar…"), settingsLink, juce::Justification::centred);

        // middle: the two cards and the template choice
        paintCard (g, newCard, tr ("Yeni Proje"), tr (templates[chosenTemplate].detail), true, newCard.contains (mouse));
        paintCard (g, openCard, tr ("Proje Aç"), tr ("Bilgisayardaki bir projeyi seç"), false, openCard.contains (mouse));
        g.setColour (theme::dim);
        g.setFont (Fonts::semibold (10.5f));
        g.drawText (tr ("YENİ PROJE TÜRÜ"), pills.getX(), pills.getY() - 22, pills.getWidth(), 16, juce::Justification::centredLeft);
        for (int i = 0; i < numTemplates; ++i)
        {
            const auto p = pillRect (i).toFloat();
            const bool on = i == chosenTemplate, over = p.contains (mouse.toFloat());
            g.setColour (on ? theme::accent.withAlpha (0.9f) : juce::Colours::white.withAlpha (over ? 0.10f : 0.05f));
            g.fillRoundedRectangle (p, p.getHeight() * 0.5f);
            g.setColour (on ? juce::Colours::white.withAlpha (0.25f) : juce::Colours::white.withAlpha (0.08f));
            g.drawRoundedRectangle (p.reduced (0.5f), p.getHeight() * 0.5f, 1.0f);
            g.setColour (on ? juce::Colours::white : theme::text);
            g.setFont (on ? Fonts::medium (12.5f) : Fonts::regular (12.5f));
            g.drawText (tr (templates[i].name), p, juce::Justification::centred);
        }

        // right: recent projects
        DeskLook::drawGlass (g, listPanel.toFloat(), 10.0f);
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (15.0f));
        g.drawText (tr ("Son projeler"), list.getX(), listPanel.getY() + 14, list.getWidth(), 22, juce::Justification::centredLeft);
        if (items.empty())
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (12.5f));
            g.drawFittedText (tr ("Henüz proje yok. Ortadaki \"Yeni Proje\" ile başlayın."), list.withHeight (40),
                              juce::Justification::centredLeft, 2);
        }
        for (int i = 0; i < (int) items.size(); ++i)
        {
            const auto row = rowRect (i);
            if (row.getBottom() > list.getBottom()) break;
            paintItem (g, items[(size_t) i], row, row.contains (mouse));
        }

        // bottom: version
        g.setColour (theme::dim.withAlpha (0.8f));
        g.setFont (Fonts::regular (11.0f));
        g.drawText (APP_NAME + tr ("  ·  sürüm ") + APP_VERSION, getLocalBounds().removeFromBottom (30), juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (32, 28).withTrimmedBottom (20);
        brand = r.removeFromLeft (juce::jlimit (220, 300, getWidth() / 5));
        const int logo = juce::jmin (136, brand.getWidth() - 40);
        logoArea = brand.withHeight (logo).withSizeKeepingCentre (logo, logo).withY (brand.getY() + juce::jmax (20, brand.getHeight() / 6));
        settingsLink = brand.removeFromBottom (34).withSizeKeepingCentre (juce::jmin (190, brand.getWidth()), 32);
        r.removeFromLeft (28);

        listPanel = r.removeFromRight (juce::jlimit (300, 460, getWidth() / 3));
        list = listPanel.reduced (16, 0).withTrimmedTop (48).withTrimmedBottom (12);
        r.removeFromRight (28);

        // the cards, centred in what is left
        const int cardW = juce::jmin (360, r.getWidth()), cardH = 132;
        auto mid = r.withSizeKeepingCentre (cardW, cardH * 2 + 16 + 78);
        newCard = mid.removeFromTop (cardH);
        mid.removeFromTop (38);
        pills = mid.removeFromTop (30);
        mid.removeFromTop (26);
        openCard = mid.removeFromTop (cardH);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        if (e.mods.isPopupMenu()) return;
        if (newCard.contains (p)) { if (onNew) onNew (selectedTemplate()); return; }
        if (openCard.contains (p)) { if (onOpen) onOpen(); return; }
        if (settingsLink.contains (p)) { if (onSettings) onSettings(); return; }
        for (int i = 0; i < numTemplates; ++i)
            if (pillRect (i).contains (p))
            {
                if (chosenTemplate == i && e.getNumberOfClicks() > 1 && onNew) onNew (selectedTemplate());
                chosenTemplate = i;
                repaint();
                return;
            }
        for (int i = 0; i < (int) items.size(); ++i)
            if (rowRect (i).contains (p) && rowRect (i).getBottom() <= list.getBottom() && onRecent)
            {
                onRecent (items[(size_t) i].file);
                return;
            }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        bool hand = newCard.contains (p) || openCard.contains (p) || settingsLink.contains (p);
        for (int i = 0; i < numTemplates && ! hand; ++i) hand = pillRect (i).contains (p);
        for (int i = 0; i < (int) items.size() && ! hand; ++i) hand = rowRect (i).contains (p) && rowRect (i).getBottom() <= list.getBottom();
        setMouseCursor (hand ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

private:
    struct Item
    {
        juce::File file;
        juce::Time when;
        int tracks = 0, buses = 0;
        double bpm = 120.0, length = 0.0;
        std::vector<std::vector<std::pair<float, float>>> lanes; // per track: region start / end as 0..1 of the length
        std::vector<juce::Colour> colours;
    };

    struct Template { const char* id; const char* name; const char* detail; };
    static constexpr int numTemplates = 2;
    static constexpr Template templates[numTemplates] {
        { "", "Boş proje", "Hiç kanal olmadan, sıfırdan başla" },
        { "beat", "Beat", "Davul (step sequencer), bas ve klavye kanallarıyla" } };

    juce::String selectedTemplate() const { return templates[chosenTemplate].id; }
    juce::Rectangle<int> pillRect (int i) const { const int w = (pills.getWidth() - 10) / numTemplates; return pills.withWidth (w).translated (i * (w + 10), 0); }
    juce::Rectangle<int> rowRect (int i) const { return list.withHeight (64).translated (0, i * 70); }

    // a large card: an icon tile on the left, the title and a line below it; the new-project card is blue
    static void paintCard (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title, const juce::String& detail,
                           bool primary, bool over)
    {
        const auto r = area.toFloat();
        juce::DropShadow (juce::Colours::black.withAlpha (0.45f), 18, { 0, 6 }).drawForRectangle (g, area.reduced (4));
        if (primary)
        {
            const auto c = theme::accent.brighter (over ? 0.12f : 0.0f);
            g.setGradientFill (juce::ColourGradient (c.brighter (0.18f), 0.0f, r.getY(), c.darker (0.25f), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.drawHorizontalLine (juce::roundToInt (r.getY() + 1.0f), r.getX() + 12.0f, r.getRight() - 12.0f);
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.0f);
        }
        else
        {
            DeskLook::drawGlass (g, r, 12.0f);
            if (over) { g.setColour (juce::Colours::white.withAlpha (0.05f)); g.fillRoundedRectangle (r.reduced (1.0f), 11.0f); }
        }

        // icon: a plus, or a folder
        auto tile = r.reduced (22.0f).removeFromLeft (56.0f).withSizeKeepingCentre (56.0f, 56.0f);
        g.setColour (juce::Colours::white.withAlpha (primary ? 0.18f : 0.07f));
        g.fillRoundedRectangle (tile, 12.0f);
        g.setColour (juce::Colours::white.withAlpha (0.95f));
        juce::Path icon;
        const auto c = tile.getCentre();
        if (primary)
        {
            icon.startNewSubPath (c.x - 11.0f, c.y); icon.lineTo (c.x + 11.0f, c.y);
            icon.startNewSubPath (c.x, c.y - 11.0f); icon.lineTo (c.x, c.y + 11.0f);
        }
        else
        {
            const juce::Rectangle<float> f (c.x - 14.0f, c.y - 10.0f, 28.0f, 21.0f);
            icon.startNewSubPath (f.getX(), f.getY() + 3.0f);
            icon.lineTo (f.getX(), f.getBottom());
            icon.lineTo (f.getRight(), f.getBottom());
            icon.lineTo (f.getRight(), f.getY() + 6.0f);
            icon.lineTo (f.getX() + 13.0f, f.getY() + 6.0f);
            icon.lineTo (f.getX() + 10.0f, f.getY());
            icon.lineTo (f.getX() + 2.0f, f.getY());
            icon.closeSubPath();
        }
        g.strokePath (icon, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        auto text = r.reduced (22.0f).withTrimmedLeft (74.0f);
        g.setColour (juce::Colours::white);
        g.setFont (Fonts::semibold (19.0f));
        g.drawText (title, text.removeFromTop (text.getHeight() * 0.5f), juce::Justification::bottomLeft);
        g.setColour (juce::Colours::white.withAlpha (primary ? 0.8f : 0.55f));
        g.setFont (Fonts::regular (12.5f));
        g.drawFittedText (detail, text.toNearestInt().withTrimmedTop (4), juce::Justification::topLeft, 2);
    }

    // reads just enough of the project file for the thumbnail: track count, region spans, colours
    static void readPreview (const juce::File& f, Item& it)
    {
        if (f.getSize() > 20 * 1024 * 1024) return;
        const auto v = juce::JSON::parse (f);
        if (! v.isObject()) return;
        it.bpm = (double) v.getProperty ("bpm", 120.0);
        if (auto* b = v.getProperty ("buses", juce::var()).getArray()) it.buses = b->size();
        auto* tracks = v.getProperty ("tracks", juce::var()).getArray();
        if (tracks == nullptr) return;
        it.tracks = tracks->size();
        std::vector<std::vector<std::pair<double, double>>> spans;
        for (auto& t : *tracks)
        {
            spans.emplace_back();
            it.colours.push_back (juce::Colour::fromString (t.getProperty ("colour", "ff3d7fd0").toString()));
            if (auto* clips = t.getProperty ("clips", juce::var()).getArray())
                for (auto& c : *clips)
                {
                    const double s = c.getProperty ("start", 0.0), l = juce::jmax ((double) c.getProperty ("length", 0.0),
                                                                                   (double) c.getProperty ("span", 0.0));
                    spans.back().push_back ({ s, s + l });
                    it.length = juce::jmax (it.length, s + l);
                }
        }
        for (auto& lane : spans)
        {
            it.lanes.emplace_back();
            for (auto& [a, b] : lane)
                it.lanes.back().push_back ({ (float) (a / juce::jmax (1.0, it.length)), (float) (b / juce::jmax (1.0, it.length)) });
        }
    }

    void paintItem (juce::Graphics& g, const Item& it, juce::Rectangle<int> row, bool over) const
    {
        const auto r = row.toFloat();
        g.setColour (over ? juce::Colours::white.withAlpha (0.07f) : juce::Colours::white.withAlpha (0.025f));
        g.fillRoundedRectangle (r, 6.0f);

        // thumbnail: one thin lane per track, regions as bars in the track colour
        auto thumb = r.reduced (8.0f).removeFromLeft (120.0f);
        g.setColour (theme::well);
        g.fillRoundedRectangle (thumb, 4.0f);
        const int n = juce::jmin (12, (int) it.lanes.size());
        if (n > 0)
        {
            const float lh = (thumb.getHeight() - 6.0f) / (float) n;
            for (int i = 0; i < n; ++i)
                for (auto& [a, b] : it.lanes[(size_t) i])
                {
                    g.setColour (it.colours[(size_t) i].withAlpha (0.85f));
                    g.fillRect (thumb.getX() + 3.0f + a * (thumb.getWidth() - 6.0f), thumb.getY() + 3.0f + (float) i * lh,
                                juce::jmax (1.5f, (b - a) * (thumb.getWidth() - 6.0f)), juce::jmax (1.0f, lh - 1.0f));
                }
        }

        auto text = r.reduced (8.0f).withTrimmedLeft (136.0f);
        g.setColour (theme::text);
        g.setFont (Fonts::medium (14.0f));
        g.drawText (it.file.getFileNameWithoutExtension(), text.removeFromTop (22.0f), juce::Justification::bottomLeft, true);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.5f));
        const int mins = (int) (it.length / 60.0), secs = (int) std::fmod (it.length, 60.0);
        g.drawText (juce::String (it.tracks) + tr (" iz, ") + juce::String (it.buses) + tr (" aux/bus  •  ") + juce::String (it.bpm, 0)
                        + tr (" BPM  •  ") + juce::String (mins) + ":" + juce::String (secs).paddedLeft ('0', 2)
                        + tr ("  •  ") + it.when.formatted ("%d.%m.%Y %H:%M"),
                    text.removeFromTop (18.0f), juce::Justification::centredLeft, true);
        g.drawText (it.file.getParentDirectory().getFullPathName(), text.removeFromTop (16.0f), juce::Justification::centredLeft, true);
    }

    juce::RecentlyOpenedFilesList& recent;
    juce::AudioDeviceManager& devices;
    std::vector<Item> items;
    juce::Rectangle<int> brand, logoArea, settingsLink, newCard, openCard, pills, listPanel, list;
    int chosenTemplate = 0;
};
