#pragma once
#include "Settings.h"
#include "VoiceFiles.h"
#include "Platform.h"
#include <thread>
#include <atomic>
#include <deque>
#include <cmath>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

// --- Sesli komut (Bölüm 9) -----------------------------------------------------------------------------------------
// offline speech recognition with Vosk (libvosk + the small Turkish model, both in voice/ next to the exe or in
// %APPDATA%/MasallahStudio/voice; the build puts them in the package; Settings > Sesli Komut can point at another
// folder. nothing is downloaded while the program runs).
// the recognizer only knows a fixed word list (the wake word, the command words and the Turkish numbers), so
// singing or talking during a take is not taken for a command: only a short sentence after the wake word counts.
// the microphone is opened in its own AudioDeviceManager (Windows Audio / shared mode), apart from the recording
// device, and only read: recording is never touched.

namespace voice
{
    struct Command
    {
        enum Kind { none, recordStart, recordStop, play, stop, home, deleteLast, back, forward, backAndRecord,
                    rerecord, metroOn, metroOff, volumeDown, volumeUp, mute, undo };
        Kind kind = none;
        double seconds = 0.0;
    };

    // lower case, Turkish letters folded to ASCII (ş→s, ı→i ...), punctuation to spaces
    inline juce::String fold (const juce::String& s)
    {
        juce::String out;
        for (auto p = s.getCharPointer(); ! p.isEmpty(); ++p)
        {
            juce::juce_wchar c = *p;
            switch (c)
            {
                case 0x130: case 0x131: case 'I': c = 'i'; break;   // İ ı I
                case 0x15e: case 0x15f: c = 's'; break;             // Ş ş
                case 0xc7: case 0xe7: c = 'c'; break;               // Ç ç
                case 0x11e: case 0x11f: c = 'g'; break;             // Ğ ğ
                case 0xd6: case 0xf6: c = 'o'; break;               // Ö ö
                case 0xdc: case 0xfc: c = 'u'; break;               // Ü ü
                case 0xc2: case 0xe2: c = 'a'; break;               // Â â
                case 0xce: case 0xee: c = 'i'; break;               // Î î
                case 0xdb: case 0xfb: c = 'u'; break;               // Û û
                default: c = juce::CharacterFunctions::toLowerCase (c); break;
            }
            if (! (juce::CharacterFunctions::isLetterOrDigit (c) || c == '.' || c == ',')) c = ' ';
            out << juce::String::charToString (c);
        }
        return out.replace (",", ".").trim();
    }

    inline juce::StringArray words (const juce::String& s)
    {
        auto w = juce::StringArray::fromTokens (fold (s), " ", "");
        for (auto& x : w)
            if (! x.containsAnyOf ("0123456789")) x = x.removeCharacters (".");
            else x = x.trimCharactersAtEnd (".");
        w.removeEmptyStrings();
        return w;
    }

    // a number at words[i] (digits "15", "2.5" or Turkish words "on beş", "iki buçuk"); i moves past it. -1: none
    inline double number (const juce::StringArray& w, int& i)
    {
        if (i >= w.size()) return -1.0;
        if (w[i].containsOnly ("0123456789.") && w[i].containsAnyOf ("0123456789"))
            return w[i++].getDoubleValue();
        static const std::pair<const char*, int> table[] {
            { "sifir", 0 }, { "bir", 1 }, { "iki", 2 }, { "uc", 3 }, { "dort", 4 }, { "bes", 5 }, { "alti", 6 },
            { "yedi", 7 }, { "sekiz", 8 }, { "dokuz", 9 }, { "on", 10 }, { "yirmi", 20 }, { "otuz", 30 }, { "kirk", 40 },
            { "elli", 50 }, { "altmis", 60 }, { "yetmis", 70 }, { "seksen", 80 }, { "doksan", 90 }, { "yuz", 100 },
            { "zero", 0 }, { "one", 1 }, { "two", 2 }, { "three", 3 }, { "four", 4 }, { "five", 5 }, { "six", 6 },
            { "seven", 7 }, { "eight", 8 }, { "nine", 9 }, { "ten", 10 }, { "twenty", 20 }, { "thirty", 30 },
            { "forty", 40 }, { "fifty", 50 }, { "sixty", 60 }, { "seventy", 70 }, { "eighty", 80 }, { "ninety", 90 },
            { "hundred", 100 } };
        auto value = [] (const juce::String& word) { for (auto& [k, v] : table) if (word == k) return v; return -1; };
        double total = -1.0;
        int lastPlace = 1000;
        while (i < w.size())
        {
            const int v = value (w[i]);
            if (v < 0)
            {
                if ((w[i] == "bucuk" || w[i] == "half") && total >= 0.0) { total += 0.5; ++i; continue; }
                if (w[i] == "and" && total >= 0.0) { ++i; continue; }
                break;
            }
            if (v == 100) { total = (total < 0.0 ? 1.0 : total) * 100.0; lastPlace = 100; ++i; continue; }
            const int place = v >= 10 ? 10 : 1;
            if (total >= 0.0 && place >= lastPlace) break; // "on on" is two numbers
            total = (total < 0.0 ? 0.0 : total) + v;
            lastPlace = place;
            ++i;
        }
        return total;
    }

    // the wake word in the heard text: what follows it (folded), or nothing when it was not said
    inline bool afterWake (const juce::String& heard, const juce::String& wake, juce::String& rest)
    {
        const auto w = words (heard), k = words (wake);
        if (k.isEmpty()) return false;
        auto same = [] (const juce::String& a, const juce::String& b) // "masalla" / "masallah"
        {
            return a == b || (a.length() >= 5 && (a + "h" == b || b + "h" == a));
        };
        for (int i = 0; i + k.size() <= w.size(); ++i)
        {
            bool ok = true;
            for (int j = 0; j < k.size(); ++j) ok = ok && same (w[i + j], k[j]);
            if (! ok) continue;
            juce::StringArray tail;
            for (int j = i + k.size(); j < w.size(); ++j) tail.add (w[j]);
            rest = tail.joinIntoString (" ");
            return true;
        }
        return false;
    }

    // a command sentence (without the wake word) into a command
    inline Command parse (const juce::String& sentence)
    {
        const auto w = words (sentence);
        auto has = [&w] (std::initializer_list<const char*> stems)
        {
            for (auto& x : w) for (auto* s : stems) if (x.startsWith (s)) return true;
            return false;
        };
        auto exact = [&w] (std::initializer_list<const char*> list)
        {
            for (auto& x : w) for (auto* s : list) if (x == s) return true;
            return false;
        };

        Command c;
        // "15 saniye geri al", "on saniye ileri", "iki dakika geriye al ve kaydı başlat"
        double secs = -1.0;
        for (int i = 0; i < w.size() && secs < 0.0; )
        {
            const int at = i;
            const double n = number (w, i);
            if (n >= 0.0 && i < w.size() && (w[i].startsWith ("saniye") || w[i] == "sn" || w[i].startsWith ("dakika")
                                             || w[i].startsWith ("second") || w[i].startsWith ("minute")))
                secs = (w[i].startsWith ("dakika") || w[i].startsWith ("minute")) ? n * 60.0 : n;
            if (i == at) ++i;
        }
        const bool rec = has ({ "kayd", "kayit", "record" });
        const bool timeUnit = has ({ "saniye", "dakika", "second", "minute" }) || exact ({ "sn" });
        if ((secs >= 0.0 || timeUnit) && has ({ "geri", "ger", "back", "backward" }))
        {
            c.seconds = secs >= 0.0 ? secs : 5.0;
            c.kind = rec && has ({ "basla", "bas", "start" }) && ! has ({ "basa" }) ? Command::backAndRecord : Command::back;
            return c;
        }
        if ((secs >= 0.0 || timeUnit) && has ({ "ileri", "forward" })) { c.seconds = secs >= 0.0 ? secs : 5.0; c.kind = Command::forward; return c; }

        const bool again = has ({ "tekrar", "yeniden", "bastan", "again", "retake", "redo" })
                           || (exact ({ "bir" }) && exact ({ "daha" }));
        if (again && ! has ({ "durdur", "bitir", "stop" }) && (rec || has ({ "al", "kaydet", "cek", "take", "start", "retake", "redo" })))
        {
            c.kind = Command::rerecord;
            return c;
        }

        if (rec && has ({ "sil", "delete", "remove" }))      { c.kind = Command::deleteLast; return c; }
        if (rec && has ({ "durdur", "bitir", "kes", "stop" })) { c.kind = Command::recordStop; return c; }
        if (rec && has ({ "basla", "al", "start" }))          { c.kind = Command::recordStart; return c; }
        if (has ({ "metronom", "metronome" }))                { c.kind = has ({ "kapa", "off" }) ? Command::metroOff : Command::metroOn; return c; }
        if (has ({ "sustur", "mute" }))                       { c.kind = Command::mute; return c; }
        if (exact ({ "ses", "sesi", "volume" }) || has ({ "sesi" }))
        {
            if (has ({ "kis", "azal", "dusur", "down", "lower", "decrease" })) { c.kind = Command::volumeDown; return c; }
            if (has ({ "ac", "yuksel", "artir", "arttir", "up", "raise", "increase" })) { c.kind = Command::volumeUp; return c; }
            if (has ({ "kapa", "off" }))                      { c.kind = Command::mute; return c; }
        }
        if (has ({ "basa", "beginning", "start" }))           { c.kind = Command::home; return c; }
        if (has ({ "geri" }) && exact ({ "al" }))             { c.kind = Command::undo; return c; }
        if (exact ({ "undo" }))                               { c.kind = Command::undo; return c; }
        if (has ({ "oynat", "cal", "play" }) || exact ({ "baslat" })) { c.kind = Command::play; return c; }
        if (exact ({ "dur", "durdur", "stop" }))              { c.kind = Command::stop; return c; }
        return c;
    }

    inline juce::String describe (const Command& c)
    {
        const auto s = juce::String (c.seconds, c.seconds == std::floor (c.seconds) ? 0 : 1);
        switch (c.kind)
        {
            case Command::recordStart:   return tr ("Kayıt başlıyor");
            case Command::recordStop:    return tr ("Kayıt durdu");
            case Command::play:          return tr ("Oynatılıyor");
            case Command::stop:          return tr ("Durduruldu");
            case Command::home:          return tr ("Başa dönüldü");
            case Command::deleteLast:    return tr ("Son kayıt silindi");
            case Command::back:          return s + tr (" saniye geri");
            case Command::forward:       return s + tr (" saniye ileri");
            case Command::backAndRecord: return s + tr (" saniye geri, kayıt başlıyor");
            case Command::rerecord:      return tr ("Son kayıt yeniden alınıyor");
            case Command::metroOn:       return tr ("Metronom açık");
            case Command::metroOff:      return tr ("Metronom kapalı");
            case Command::volumeDown:    return tr ("Ses kısıldı (−3 dB)");
            case Command::volumeUp:      return tr ("Ses açıldı (+3 dB)");
            case Command::mute:          return tr ("Kanal susturuldu");
            case Command::undo:          return tr ("Geri alındı");
            case Command::none:          break;
        }
        return {};
    }

    // the only words the recognizer may hear (Vosk grammar, JSON); anything else becomes [unk]
    inline juce::String grammar (const juce::String& wake, const juce::String& language = "tr")
    {
        juce::StringArray list { language == "en" ? fold (wake) : wake.toLowerCase().trim() };
        if (language == "en")
        {
            for (auto* w : { "record", "recording", "start", "stop", "play", "go", "to", "the", "beginning", "back",
                             "backward", "forward", "delete", "last", "remove", "undo", "metronome", "on", "off",
                             "volume", "up", "down", "lower", "raise", "increase", "decrease", "mute", "channel",
                             "seconds", "second", "minutes", "minute", "zero", "one", "two", "three", "four", "five",
                             "six", "seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen", "fourteen",
                             "fifteen", "sixteen", "seventeen", "eighteen", "nineteen", "twenty", "thirty", "forty",
                             "fifty", "sixty", "seventy", "eighty", "ninety", "hundred", "half", "and", "again",
                             "retake", "redo", "take", "it", "this", "that", "time", "more", "restart", "[unk]" })
                list.add (w);
        }
        else
        {
            for (auto* w : { "kaydı", "kayıt", "kaydet", "kaydı başlat", "kaydı durdur", "kaydı bitir", "son kaydı sil",
                             "kaydı tekrar al", "kaydı bir daha al", "kaydı yeniden kaydet", "kaydı baştan al",
                             "tekrar kaydet", "yeniden kaydet", "tekrar al", "bir daha", "tekrar", "yeniden", "baştan",
                             "daha", "alalım", "al", "çek", "başlat", "başla", "durdur", "dur", "bitir", "oynat", "çal",
                             "başa dön", "başa", "dön", "son", "sil", "saniye", "dakika", "geri", "geriye", "geriye al",
                             "geri al", "ileri", "ileriye", "ve", "metronom", "metronomu", "metronomu aç", "metronomu kapat",
                             "aç", "kapat", "ses", "sesi", "sesi kıs", "sesi aç", "kıs", "azalt", "yükselt", "kanal", "kanalı",
                             "kanalı sustur", "sustur", "sıfır", "bir", "iki", "üç", "dört", "beş", "altı", "yedi", "sekiz",
                             "dokuz", "on", "yirmi", "otuz", "kırk", "elli", "altmış", "yetmiş", "seksen", "doksan", "yüz",
                             "buçuk", "[unk]" })
                list.add (juce::String::fromUTF8 (w));
        }
        juce::Array<juce::var> arr;
        for (auto& s : list) arr.add (s);
        return juce::JSON::toString (juce::var (arr), true);
    }

    inline bool selfTest()
    {
        bool ok = true;
        auto check = [&ok] (const char* heard, Command::Kind kind, double secs = 0.0)
        {
            juce::String rest;
            const bool woke = afterWake (juce::String::fromUTF8 (heard), juce::String::fromUTF8 ("Maşallah"), rest);
            const auto c = parse (rest);
            const bool good = woke && c.kind == kind && std::abs (c.seconds - secs) < 1.0e-9;
            if (! good) std::printf ("  voice  \"%s\" -> %d %.2f  FAILED\n", heard, (int) c.kind, c.seconds);
            ok = ok && good;
        };
        check ("maşallah kaydı başlat", Command::recordStart);
        check ("Maşallah, kaydı durdur.", Command::recordStop);
        check ("maşallah oynat", Command::play);
        check ("maşallah durdur", Command::stop);
        check ("maşallah başa dön", Command::home);
        check ("maşallah son kaydı sil", Command::deleteLast);
        check ("maşallah 15 saniye geri al", Command::back, 15.0);
        check ("maşallah on beş saniye geri al", Command::back, 15.0);
        check ("maşallah beş saniye geriye al", Command::back, 5.0);
        check ("maşallah beş saniye geri al", Command::back, 5.0);
        check ("maşallah yirmi beş saniye geri al", Command::back, 25.0);
        check ("maşallah saniye geri al", Command::back, 5.0);
        check ("maşallah kaydı bir daha alalım", Command::rerecord);
        check ("maşallah tekrar alalım", Command::rerecord);
        check ("maşallah yeniden kaydet", Command::rerecord);
        check ("maşallah kaydı tekrar al", Command::rerecord);
        check ("maşallah kaydı baştan al", Command::rerecord);
        check ("maşallah yirmi saniye ileri al", Command::forward, 20.0);
        check ("maşallah iki buçuk saniye geri", Command::back, 2.5);
        check ("maşallah bir dakika geri al", Command::back, 60.0);
        check ("maşallah on saniye geriye al ve kaydı başlat", Command::backAndRecord, 10.0);
        check ("maşallah metronomu aç", Command::metroOn);
        check ("maşallah metronomu kapat", Command::metroOff);
        check ("maşallah sesi kıs", Command::volumeDown);
        check ("maşallah sesi aç", Command::volumeUp);
        check ("maşallah kanalı sustur", Command::mute);
        check ("maşallah geri al", Command::undo);
        check ("şey maşalla kaydı başlat", Command::recordStart); // words before it, "h" dropped
        check ("masallah start recording", Command::recordStart);
        check ("masallah stop recording", Command::recordStop);
        check ("masallah play", Command::play);
        check ("masallah stop", Command::stop);
        check ("masallah go to the beginning", Command::home);
        check ("masallah delete last recording", Command::deleteLast);
        check ("masallah ten seconds back", Command::back, 10.0);
        check ("masallah five seconds back", Command::back, 5.0);
        check ("masallah twenty five seconds back", Command::back, 25.0);
        check ("masallah record again", Command::rerecord);
        check ("masallah retake", Command::rerecord);
        check ("masallah take it again", Command::rerecord);
        check ("masallah twenty seconds forward", Command::forward, 20.0);
        check ("masallah ten seconds back and start recording", Command::backAndRecord, 10.0);
        check ("masallah metronome off", Command::metroOff);
        check ("masallah volume up", Command::volumeUp);
        check ("masallah volume down", Command::volumeDown);
        check ("masallah mute", Command::mute);
        check ("masallah undo", Command::undo);
        juce::String rest;
        ok = ok && ! afterWake (juce::String::fromUTF8 ("kaydı başlat"), juce::String::fromUTF8 ("Maşallah"), rest); // no wake word: no command
        int i = 0;
        ok = ok && number (words (juce::String::fromUTF8 ("yüz yirmi beş")), i) == 125.0;
        i = 0;
        ok = ok && number (words (juce::String::fromUTF8 ("kırk iki")), i) == 42.0;
        ok = ok && juce::JSON::parse (grammar ("maşallah")).isArray();
        ok = ok && juce::JSON::parse (grammar ("masallah", "en")).isArray();
        return ok;
    }

    // --- Vosk, loaded at run time (no link dependency; a missing library only turns the feature off) ---------------
    struct Vosk
    {
        void* lib = nullptr;
        void* (*modelNew) (const char*) = nullptr;
        void (*modelFree) (void*) = nullptr;
        void* (*recNewGrm) (void*, float, const char*) = nullptr;
        int (*acceptF) (void*, const float*, int) = nullptr;
        const char* (*result) (void*) = nullptr;
        const char* (*partial) (void*) = nullptr;
        const char* (*finalResult) (void*) = nullptr;
        void (*reset) (void*) = nullptr;
        void (*recFree) (void*) = nullptr;
        void (*logLevel) (int) = nullptr;

        bool load (const juce::File& file)
        {
            lib = dll::load (file.getFullPathName().toRawUTF8());
            if (lib == nullptr) return false;
            auto get = [this] (auto& fn, const char* name) { fn = reinterpret_cast<std::remove_reference_t<decltype (fn)>> (dll::symbol (lib, name)); return fn != nullptr; };
            return get (modelNew, "vosk_model_new") && get (modelFree, "vosk_model_free") && get (recNewGrm, "vosk_recognizer_new_grm")
                && get (acceptF, "vosk_recognizer_accept_waveform_f") && get (result, "vosk_recognizer_result")
                && get (partial, "vosk_recognizer_partial_result") && get (finalResult, "vosk_recognizer_final_result")
                && get (reset, "vosk_recognizer_reset") && get (recFree, "vosk_recognizer_free") && get (logLevel, "vosk_set_log_level");
        }
    };

}

// the listener: its own input device, 16 kHz mono into the recognizer on a background thread, commands back on the
// message thread. push-to-talk: audio is used only while talk (true) is held; no wake word is needed then
class VoiceControl : private juce::AudioIODeviceCallback
{
public:
    enum class State { off, noLibrary, noModel, noDevice, loading, listening };

    std::function<void (const voice::Command&, const juce::String& heard)> onCommand;
    std::function<void()> onWake;          // the wake word was heard (sound cue, "dinliyorum")
    std::function<void()> onStateChange;

    explicit VoiceControl (Prefs& p) : prefs (p) {}
    ~VoiceControl() override
    {
        stop();
        if (cachedModel != nullptr && vosk.modelFree != nullptr) vosk.modelFree (cachedModel);
        cachedModel = nullptr;
    }

    State state() const { return current; }
    juce::String lastHeard() const { const juce::ScopedLock sl (textLock); return heardText; }
    juce::String error() const { return problem; }
    bool running() const { return current == State::listening || current == State::loading; }

    juce::String stateText() const
    {
        switch (current)
        {
            case State::off:       return tr ("Kapalı");
            case State::noLibrary: return tr ("Tanıma kütüphanesi (libvosk) bulunamadı") + crash::u8 (" — Ayarlar > Sesli Komut > Klasörden seç");
            case State::noModel:   return tr ("Ses modeli bulunamadı") + crash::u8 (" (") + voice::languageLabel (voice::requestedLanguage()) + crash::u8 (") — Ayarlar > Sesli Komut > Klasörden seç");
            case State::noDevice:  return tr ("Mikrofon açılamadı: ") + problem;
            case State::loading:   return tr ("Model yükleniyor…");
            case State::listening: return prefs.voicePushToTalk() ? tr ("Hazır (bas-konuş)") : tr ("Dinliyor: \"") + prefs.voiceWake() + "\"";
        }
        return {};
    }

    // full diagnostic: paths searched, what was found, the last error (shown in Ayarlar > Sesli Komut)
    juce::String diagnostic() const
    {
        juce::String s = voice::diagnostic();
        if (problem.isNotEmpty()) s << juce::newLine << juce::newLine << "Son hata: " << problem;
        return s;
    }

    // Duyarlılık (0..100): the input gain, −18..+18 dB
    void setSensitivity (int percent) { sensitivity = percent; }

    // push-to-talk: the key / the mic button held
    void talk (bool down)
    {
        if (talking.exchange (down) && ! down) flushWanted = true;
    }

    void start()
    {
        voice::customFolder() = prefs.voiceFolder();
        voice::languagePref() = prefs.voiceLanguage();
        if (! vosk.lib && ! loadLibrary()) { setState (State::noLibrary); return; }
        const auto model = voice::findModel();
        if (! model.isDirectory()) { problem = tr ("Ses modeli bulunamadı"); setState (State::noModel); return; }
        const auto language = voice::activeLanguage();
        const auto key = model.getFullPathName() + "|" + language + "|" + prefs.voiceWake() + "|" + prefs.voiceMic()
                       + "|" + juce::String ((int) prefs.voicePushToTalk());
        if (running() && key == startedKey) return;
        stop();
        startedKey = key;
        crash::step (crash::u8 ("Sesli komut başlatılıyor: ") + voice::describe());

        devices = std::make_unique<juce::AudioDeviceManager>();
       #if JUCE_WINDOWS
        devices->setCurrentAudioDeviceType ("Windows Audio", false); // shared mode: never takes the device from the DAW
       #endif
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        devices->initialise (1, 0, nullptr, false);
        setup = devices->getAudioDeviceSetup();
        setup.outputDeviceName = {};
        if (prefs.voiceMic().isNotEmpty()) setup.inputDeviceName = prefs.voiceMic();
        setup.useDefaultInputChannels = true;
        problem = devices->setAudioDeviceSetup (setup, true);
        if (devices->getCurrentAudioDevice() == nullptr)
        {
            if (problem.isEmpty()) problem = tr ("giriş aygıtı yok");
            devices.reset();
            setState (State::noDevice);
            return;
        }

        // copies for the audio and recognizer threads (prefs are not read there)
        pttMode = prefs.voicePushToTalk();
        wakeWord = prefs.voiceWake();
        sensitivity = prefs.voiceSensitivity();
        setState (State::loading);
        quit = false;
        worker = std::thread ([this, model, language] { run (model, language); });
        devices->addAudioCallback (this);
    }

    void stop()
    {
        if (devices != nullptr) devices->removeAudioCallback (this);
        quit = true;
        if (worker.joinable()) worker.join();
        devices.reset();
        startedKey.clear();
        if (current != State::off) setState (State::off);
    }

private:
    bool loadLibrary()
    {
        const auto f = voice::findLibrary();
        if (! f.existsAsFile()) { problem = tr ("libvosk dosyası bulunamadı"); return false; }
        if (! vosk.load (f)) { problem = tr ("libvosk yüklenemedi") + crash::u8 (" (") + f.getFullPathName() + ")"; return false; }
        problem.clear();
        return true;
    }

    void setState (State s)
    {
        current = s;
        if (juce::MessageManager::getInstance()->isThisTheMessageThread()) { if (onStateChange) onStateChange(); }
        else
        {
            std::weak_ptr<int> alive = life;
            juce::MessageManager::callAsync ([this, alive] { if (! alive.expired() && onStateChange) onStateChange(); });
        }
    }

    // --- audio thread: mono, gain (Duyarlılık), resampled to 16 kHz, into the ring ---
    void audioDeviceAboutToStart (juce::AudioIODevice* d) override
    {
        inRate = d->getCurrentSampleRate();
        mono.assign ((size_t) juce::jmax (4096, d->getCurrentBufferSizeSamples() * 2), 0.0f);
        out16.assign (mono.size(), 0.0f);
        resampler.reset();
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* outs, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        for (int c = 0; c < numOut; ++c) if (outs[c] != nullptr) juce::FloatVectorOperations::clear (outs[c], n);
        if (numIn <= 0 || n <= 0 || (size_t) n > mono.size()) return;
        if (pttMode && ! talking) return; // dropped: not listening
        const float gain = juce::Decibels::decibelsToGain ((float) (sensitivity.load() - 50) * 0.36f); // 0..100 % = −18..+18 dB
        juce::FloatVectorOperations::clear (mono.data(), n);
        int used = 0;
        for (int c = 0; c < numIn; ++c)
            if (in[c] != nullptr) { juce::FloatVectorOperations::add (mono.data(), in[c], n); ++used; }
        if (used == 0) return;
        juce::FloatVectorOperations::multiply (mono.data(), gain / (float) used, n);

        const double ratio = inRate / 16000.0;
        const int want = juce::jmin ((int) out16.size(), (int) ((double) n / ratio));
        if (want <= 0) return;
        if (fifo.getFreeSpace() < want) return;
        resampler.process (ratio, mono.data(), out16.data(), want, n, 0);
        int s1, n1, s2, n2;
        fifo.prepareToWrite (want, s1, n1, s2, n2);
        if (n1 > 0) std::copy (out16.data(), out16.data() + n1, ring.data() + s1);
        if (n2 > 0) std::copy (out16.data() + n1, out16.data() + n1 + n2, ring.data() + s2);
        fifo.finishedWrite (n1 + n2);
    }

    // --- worker: the recognizer ---
    void run (juce::File modelDir, juce::String language)
    {
        crash::setThreadRole ("sesli komut");
       #if JUCE_WINDOWS
        SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
       #endif
        vosk.logLevel (-1);
        if (cachedModel == nullptr || cachedModelPath != modelDir.getFullPathName())
        {
            if (cachedModel != nullptr && vosk.modelFree != nullptr) vosk.modelFree (cachedModel);
            cachedModel = nullptr;
            cachedModelPath = modelDir.getFullPathName();
            cachedModel = vosk.modelNew (cachedModelPath.toRawUTF8());
        }
        void* model = cachedModel;
        if (model == nullptr) { problem = tr ("model açılamadı") + crash::u8 (" (") + modelDir.getFullPathName() + ")"; setState (State::noModel); return; }
        void* rec = vosk.recNewGrm (model, 16000.0f, voice::grammar (wakeWord, language).toRawUTF8());
        if (rec == nullptr) { setState (State::noModel); return; }
        setState (State::listening);

        std::vector<float> chunk (3200);
        bool woke = false;
        juce::String lastPartial;
        auto armedUntil = juce::Time::getMillisecondCounter();
        auto handle = [&] (const char* json, bool final)
        {
            const auto text = juce::JSON::parse (juce::String::fromUTF8 (json)).getProperty (final ? "text" : "partial", {}).toString().trim();
            if (! final)
            {
                if (text == lastPartial) return;
                lastPartial = text;
            }
            else
                lastPartial.clear();
            if (text.isEmpty()) return;
            {
                const juce::ScopedLock sl (textLock);
                if (heardText != text) heardText = text;
            }
            juce::String rest;
            const bool wake = voice::afterWake (text, wakeWord, rest);
            if (wake && ! woke && ! pttMode)
            {
                woke = true;
                post ([this] { if (onWake) onWake(); });
            }
            if (! final) return;
            woke = false;
            const auto now = juce::Time::getMillisecondCounter();
            juce::String sentence;
            if (pttMode) sentence = text;
            else if (wake) sentence = rest;
            else if (now < armedUntil) sentence = text; // the wake word alone, then the command
            else return;
            const auto cmd = voice::parse (sentence);
            if (cmd.kind == voice::Command::none)
            {
                if (wake && voice::words (rest).isEmpty()) armedUntil = now + 4000; // "Maşallah" ... (pause) ... "oynat"
                return;
            }
            armedUntil = now;
            post ([this, cmd, text] { if (onCommand) onCommand (cmd, text); });
        };

        double noiseFloor = 60.0;
        bool gateOpen = false;
        int hangover = 0;
        const int hangoverChunks = 8;
        std::deque<std::vector<float>> preBuffer;
        auto feed = [&] (const float* data, int n)
        {
            if (n <= 0) return;
            if (vosk.acceptF (rec, data, n) != 0) handle (vosk.result (rec), true);
            else handle (vosk.partial (rec), false);
        };

        while (! quit)
        {
            int s1, n1, s2, n2;
            const int ready = juce::jmin ((int) chunk.size(), fifo.getNumReady());
            if (ready < 1600 && ! flushWanted) { std::this_thread::sleep_for (std::chrono::milliseconds (20)); continue; }
            fifo.prepareToRead (ready, s1, n1, s2, n2);
            for (int i = 0; i < n1; ++i) chunk[(size_t) i] = ring[(size_t) (s1 + i)] * 32767.0f;
            for (int i = 0; i < n2; ++i) chunk[(size_t) (n1 + i)] = ring[(size_t) (s2 + i)] * 32767.0f;
            fifo.finishedRead (n1 + n2);
            const int got = n1 + n2;
            if (got > 0)
            {
                double sum = 0.0;
                for (int i = 0; i < got; ++i) sum += (double) chunk[(size_t) i] * (double) chunk[(size_t) i];
                const double rms = std::sqrt (sum / (double) got);
                const double threshold = juce::jlimit (80.0, 600.0, noiseFloor * 2.0 + 30.0);
                const bool loud = rms >= threshold || (pttMode && talking.load());
                if (! loud) noiseFloor = juce::jmax (10.0, noiseFloor * 0.98 + rms * 0.02);
                if (! gateOpen)
                {
                    if (loud)
                    {
                        gateOpen = true;
                        hangover = hangoverChunks;
                        for (auto& p : preBuffer) feed (p.data(), (int) p.size());
                        preBuffer.clear();
                        feed (chunk.data(), got);
                    }
                    else
                    {
                        preBuffer.emplace_back (chunk.begin(), chunk.begin() + got);
                        if (preBuffer.size() > 5) preBuffer.pop_front();
                    }
                }
                else
                {
                    feed (chunk.data(), got);
                    if (loud) hangover = hangoverChunks;
                    else if (--hangover <= 0)
                    {
                        gateOpen = false;
                        preBuffer.clear();
                        handle (vosk.finalResult (rec), true);
                        vosk.reset (rec);
                    }
                }
            }
            if (flushWanted.exchange (false)) { handle (vosk.finalResult (rec), true); vosk.reset (rec); gateOpen = false; hangover = 0; preBuffer.clear(); }
        }
        vosk.recFree (rec);
    }

    void post (std::function<void()> f)
    {
        std::weak_ptr<int> alive = life;
        juce::MessageManager::callAsync ([alive, f] { if (! alive.expired()) f(); });
    }

    Prefs& prefs;
    voice::Vosk vosk;
    void* cachedModel = nullptr;
    juce::String cachedModelPath;
    juce::String startedKey;
    std::unique_ptr<juce::AudioDeviceManager> devices;
    std::thread worker;
    std::atomic<bool> quit { false }, talking { false }, flushWanted { false }, pttMode { false };
    juce::String wakeWord;
    std::atomic<int> sensitivity { 60 };
    std::atomic<State> current { State::off };
    juce::String problem;
    juce::CriticalSection textLock;
    juce::String heardText;
    double inRate = 48000.0;
    std::vector<float> mono, out16;
    std::vector<float> ring = std::vector<float> (16000 * 8);
    juce::AbstractFifo fifo { 16000 * 8 };
    juce::LagrangeInterpolator resampler;
    std::shared_ptr<int> life = std::make_shared<int> (0);
};
