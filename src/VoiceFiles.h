#pragma once
// where the voice-command files live (Bölüm 9): libvosk and the small Turkish Vosk model, in voice/ next to the exe
// (the installer puts them there) or in the user's app data (Settings > Sesli Komut > "İndir" puts them there)
#include <thread>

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

    // where the library and the model are looked for: voice/ next to the exe (installed), then the user's app data
    inline juce::Array<juce::File> folders()
    {
        return { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory().getChildFile ("voice"),
                 appFile ("voice") };
    }

    inline juce::File findLibrary()
    {
        for (auto& d : folders())
        {
            if (d.getChildFile (libraryName()).existsAsFile()) return d.getChildFile (libraryName());
            for (const auto& e : juce::RangedDirectoryIterator (d, true, libraryName(), juce::File::findFiles)) return e.getFile();
        }
        return {};
    }

    // a model folder has am/ and conf/ (vosk-model-small-tr-0.3/)
    inline juce::File findModel()
    {
        for (auto& d : folders())
        {
            if (d.getChildFile ("model").getChildFile ("conf").isDirectory()) return d.getChildFile ("model");
            for (const auto& e : juce::RangedDirectoryIterator (d, false, "*", juce::File::findDirectories))
                if (e.getFile().getChildFile ("conf").isDirectory() && e.getFile().getChildFile ("am").isDirectory()) return e.getFile();
        }
        return {};
    }

    inline const char* modelUrl() { return "https://alphacephei.com/vosk/models/vosk-model-small-tr-0.3.zip"; }
    inline const char* libraryUrl() { return "https://github.com/alphacep/vosk-api/releases/download/v0.3.45/vosk-win64-0.3.45.zip"; }

    // downloads the model (and on Windows the library) into app data/voice; progress 0..1 on the message thread
    inline void download (std::function<void (double, const juce::String&)> progress, std::function<void (bool, juce::String)> done)
    {
        std::thread ([progress, done]
        {
            auto report = [progress] (double p, juce::String t) { juce::MessageManager::callAsync ([progress, p, t] { if (progress) progress (p, t); }); };
            auto fail = [done] (juce::String why) { juce::MessageManager::callAsync ([done, why] { if (done) done (false, why); }); };
            const auto dir = appFile ("voice");
            dir.createDirectory();
            juce::StringArray urls;
            if (! voice::findModel().isDirectory()) urls.add (voice::modelUrl());
           #if JUCE_WINDOWS
            if (! voice::findLibrary().existsAsFile()) urls.add (voice::libraryUrl());
           #endif
            for (int k = 0; k < urls.size(); ++k)
            {
                const juce::URL url (urls[k]);
                const auto zip = dir.getChildFile (url.getFileName());
                report ((double) k / urls.size(), tr ("İndiriliyor: ") + url.getFileName());
                std::unique_ptr<juce::InputStream> in (url.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                                  .withConnectionTimeoutMs (15000)));
                if (in == nullptr) { fail (tr ("Bağlanılamadı: ") + url.toString (false)); return; }
                const auto total = in->getTotalLength();
                {
                    zip.deleteFile();
                    juce::FileOutputStream out (zip);
                    if (! out.openedOk()) { fail (tr ("Yazılamadı: ") + zip.getFullPathName()); return; }
                    juce::HeapBlock<char> buf (1 << 16);
                    juce::int64 got = 0;
                    for (;;)
                    {
                        const int n = in->read (buf, 1 << 16);
                        if (n <= 0) break;
                        out.write (buf, (size_t) n);
                        got += n;
                        if (total > 0) report (((double) k + 0.9 * (double) got / (double) total) / urls.size(), tr ("İndiriliyor: ") + url.getFileName());
                    }
                }
                report (((double) k + 0.95) / urls.size(), tr ("Açılıyor: ") + url.getFileName());
                juce::ZipFile z (zip);
                const auto r = z.uncompressTo (dir, true);
                zip.deleteFile();
                if (r.failed()) { fail (r.getErrorMessage()); return; }
            }
            juce::MessageManager::callAsync ([done] { if (done) done (voice::findModel().isDirectory(), {}); });
        }).detach();
    }

}
