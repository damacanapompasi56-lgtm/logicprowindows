#pragma once
// where the voice-command files live (Bölüm 9): libvosk and the small Vosk models (Turkish + English). the build
// downloads them and ships them in voice\ next to the exe (Setup and portable); the program never downloads anything
// itself. a folder chosen in Settings > Sesli Komut ("Klasörden seç...") is looked at first.
// voice\model-tr and voice\model-en are found from the exe's own folder (Debug and Release alike).

namespace voice
{
    inline juce::String libraryName()
    {
       #if JUCE_WINDOWS
        return "libvosk.dll";
       #elif JUCE_MAC
        return "libvosk.dylib";
       #else
        return "libvosk.so";
       #endif
    }

    // the folder chosen in Settings (prefs "voiceFolder"); set by whoever reads the prefs before a lookup
    inline juce::String& customFolder() { static juce::String folder; return folder; }

    // recognition language from Settings (prefs "voiceLanguage"): "tr" (default), "en" or "auto"
    inline juce::String& languagePref() { static juce::String pref = "tr"; return pref; }

    // the language of the model that findModel() picked ("tr" / "en")
    inline juce::String& activeLanguage() { static juce::String lang = "tr"; return lang; }

    // the system's UI language, for "auto" when there is no older bundled model: English or Turkish
    inline juce::String systemLanguage()
    {
        const auto l = juce::SystemStats::getUserLanguage().toLowerCase();
        return l.startsWith ("en") ? juce::String ("en") : juce::String ("tr");
    }

    // the language the pref asks for ("auto" = the system language)
    inline juce::String requestedLanguage()
    {
        const auto p = languagePref();
        return p == "en" ? juce::String ("en") : p == "tr" ? juce::String ("tr") : systemLanguage();
    }

    inline juce::String languageLabel (const juce::String& lang)
    {
        return lang == "en" ? juce::String ("English") : juce::String::fromUTF8 ("Türkçe");
    }

    // where the library and the model are looked for, in this order: the chosen folder, voice/ next to the exe (what the
    // Setup and the portable folder bring), then the user's app data (older versions downloaded there)
    inline juce::Array<juce::File> folders()
    {
        juce::Array<juce::File> list;
        if (customFolder().isNotEmpty() && juce::File::isAbsolutePath (customFolder()))
            list.add (juce::File (customFolder()));
        list.add (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory().getChildFile ("voice"));
        list.add (appDataFolder().getChildFile ("voice"));
        return list;
    }

    inline juce::File findLibrary()
    {
        for (auto& d : folders())
        {
            if (! d.isDirectory()) continue;
            if (d.getChildFile (libraryName()).existsAsFile()) return d.getChildFile (libraryName());
            for (const auto& e : juce::RangedDirectoryIterator (d, true, libraryName(), juce::File::findFiles)) return e.getFile();
        }
        return {};
    }

    // a Vosk model folder: the newer layout (am/ + conf/, e.g. vosk-model-small-en-us-0.15) or the older one
    // (final.mdl + HCLr.fst + Gr.fst at the root, e.g. vosk-model-small-tr-0.3). the chosen folder may be the model itself
    inline bool isModel (const juce::File& f)
    {
        if (f.getChildFile ("conf").isDirectory() && f.getChildFile ("am").isDirectory()) return true;
        return f.getChildFile ("final.mdl").existsAsFile()
            && (f.getChildFile ("HCLr.fst").existsAsFile() || f.getChildFile ("Gr.fst").existsAsFile());
    }

    // the model in this folder: the folder itself, its model/ or one of its sub-folders; none = invalid File
    inline juce::File modelIn (const juce::File& d)
    {
        if (! d.isDirectory()) return {};
        if (isModel (d)) return d;
        if (isModel (d.getChildFile ("model"))) return d.getChildFile ("model");
        for (const auto& e : juce::RangedDirectoryIterator (d, false, "*", juce::File::findDirectories))
            if (isModel (e.getFile())) return e.getFile();
        return {};
    }

    // the model of one language inside a voice folder: model-en for English; model-tr (or the older model/) for Turkish
    inline juce::File modelFor (const juce::File& d, const juce::String& lang)
    {
        if (! d.isDirectory()) return {};
        if (lang == "en")
        {
            const auto m = d.getChildFile ("model-en");
            return isModel (m) ? m : juce::File();
        }
        for (auto* name : { "model-tr", "model" })
            if (const auto m = d.getChildFile (name); isModel (m)) return m;
        return {};
    }

    inline juce::File findModel()
    {
        activeLanguage() = "tr";
        // a folder chosen in Settings is used as it is
        if (customFolder().isNotEmpty() && juce::File::isAbsolutePath (customFolder()))
        {
            if (const auto m = modelIn (juce::File (customFolder())); m.isDirectory())
            {
                activeLanguage() = m.getFileName().containsIgnoreCase ("en") ? "en" : "tr";
                return m;
            }
        }
        juce::Array<juce::File> bases;
        bases.add (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory().getChildFile ("voice"));
        bases.add (appDataFolder().getChildFile ("voice"));

        const auto pref = languagePref();
        if (pref == "auto")
        {
            // the older bundled model/ first (the behaviour before the language setting), then the system language
            for (auto& b : bases)
                if (isModel (b.getChildFile ("model"))) { activeLanguage() = "tr"; return b.getChildFile ("model"); }
            const auto sys = systemLanguage();
            for (auto& b : bases)
                if (const auto m = modelFor (b, sys); m.isDirectory()) { activeLanguage() = sys; return m; }
            const auto other = sys == "en" ? juce::String ("tr") : juce::String ("en");
            for (auto& b : bases)
                if (const auto m = modelFor (b, other); m.isDirectory()) { activeLanguage() = other; return m; }
            return {};
        }
        const auto lang = pref == "en" ? juce::String ("en") : juce::String ("tr");
        for (auto& b : bases)
            if (const auto m = modelFor (b, lang); m.isDirectory()) { activeLanguage() = lang; return m; }
        return {};
    }

    // one line for Settings and debug.log: what was found where
    inline juce::String describe()
    {
        const auto lib = findLibrary(), model = findModel();
        juce::String s;
        s << "libvosk: " << (lib.existsAsFile() ? lib.getFullPathName() : juce::String ("-"))
          << "  |  model (" << languagePref() << " -> " << activeLanguage() << "): "
          << (model.isDirectory() ? model.getFullPathName() : juce::String ("-"));
        return s;
    }

    // detailed diagnostic: every search path and what was found there (for the Settings error display)
    inline juce::String diagnostic()
    {
        juce::String s;
        const auto lib = findLibrary();
        const auto model = findModel();
        s << "Dil ayarı: " << languagePref() << " (istenen: " << requestedLanguage() << ")" << juce::newLine;
        s << "Aranan klasörler:" << juce::newLine;
        for (auto& d : folders())
        {
            s << "  " << d.getFullPathName();
            if (! d.exists()) s << " (yok)";
            else if (! d.isDirectory()) s << " (klasör değil)";
            s << juce::newLine;
        }
        s << juce::newLine;
        s << "Bulunan libvosk: " << (lib.existsAsFile() ? lib.getFullPathName() : juce::String ("BULUNAMADI")) << juce::newLine;
        s << "Bulunan model: " << (model.isDirectory() ? model.getFullPathName() : juce::String ("BULUNAMADI")) << juce::newLine;
        if (! model.isDirectory())
        {
            s << juce::newLine << "Model klasörü am/ + conf/ ya da final.mdl + HCLr.fst içermeli (voice\\model-tr, voice\\model-en).";
        }
        return s;
    }
}
