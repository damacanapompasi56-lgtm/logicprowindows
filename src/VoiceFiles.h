#pragma once
// where the voice-command files live (Bölüm 9): libvosk and the small Turkish Vosk model. the build downloads both
// and ships them in voice/ next to the exe (Setup and portable); the program never downloads anything itself.
// a folder chosen in Settings > Sesli Komut ("Klasörden seç…") is looked at first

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

    // a model folder has am/ and conf/ (vosk-model-small-tr-0.3/). the chosen folder may be the model itself
    inline bool isModel (const juce::File& f) { return f.getChildFile ("conf").isDirectory() && f.getChildFile ("am").isDirectory(); }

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

    inline juce::File findModel()
    {
        for (auto& d : folders())
            if (const auto m = modelIn (d); m.isDirectory()) return m;
        return {};
    }

    // one line for Settings and debug.log: what was found where
    inline juce::String describe()
    {
        const auto lib = findLibrary(), model = findModel();
        juce::String s;
        s << "libvosk: " << (lib.existsAsFile() ? lib.getFullPathName() : juce::String ("-"))
          << "  |  model: " << (model.isDirectory() ? model.getFullPathName() : juce::String ("-"));
        return s;
    }

    // detailed diagnostic: every search path and what was found there (for the Settings error display)
    inline juce::String diagnostic()
    {
        juce::String s;
        const auto lib = findLibrary();
        const auto model = findModel();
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
            s << juce::newLine << "Model klasörü içinde 'am/' ve 'conf/' alt klasörleri olmalı (örn. vosk-model-small-tr-0.3/).";
        }
        return s;
    }
}
