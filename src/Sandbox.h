#pragma once
// "Plug-in'leri korumalı çalıştır": every VST3 runs in its own process (this same exe, started with --mssandbox:...).
// the program talks to it through a pipe (commands, state, editor) and a shared memory block (audio, MIDI, parameter
// values), woken by two named events. if the plug-in crashes or hangs, only its process dies: the slot goes quiet,
// a notice says "yanıt vermiyor" and the program carries on.
//
// host side: sandbox::Plugin is an AudioPluginInstance, so the engine, automation, presets and projects use it
// exactly like an ordinary plug-in. child side: sandbox::Worker hosts the real plug-in.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <map>
#include "Crash.h"

namespace sandbox
{
    inline constexpr const char* uid = "mssandbox";
    inline constexpr int maxCh = 32, maxBlock = 8192, maxMidi = 2048, maxParams = 8192;

    struct MidiEvent { int32_t pos; uint8_t size; uint8_t data[3]; };

    // lives in shared memory; both processes see the same bytes
    struct Shared
    {
        std::atomic<uint32_t> req, done;       // block numbers: the host asks for `req`, the child answers with `done`
        int32_t n, numCh, midiCount;
        std::atomic<int32_t> latency;
        MidiEvent midi[maxMidi];
        std::atomic<float> inVal[maxParams];   // host → plug-in (automation, generic editor)
        std::atomic<uint32_t> inVer[maxParams];
        std::atomic<float> outVal[maxParams];  // plug-in's own editor → host
        std::atomic<uint32_t> outVer[maxParams];
        std::atomic<int32_t> gesture[maxParams];
        float audio[maxCh * maxBlock];
    };

    inline juce::MemoryBlock pack (const juce::ValueTree& v)
    {
        juce::MemoryOutputStream out;
        v.writeToStream (out);
        return out.getMemoryBlock();
    }

    inline juce::ValueTree unpack (const juce::MemoryBlock& m) { return juce::ValueTree::readFromData (m.getData(), m.getSize()); }

    inline juce::ValueTree msg (const juce::String& cmd) { juce::ValueTree v ("m"); v.setProperty ("cmd", cmd, nullptr); return v; }

    // thread that renders offline (export, freeze): it may wait as long as the plug-in needs
    inline thread_local bool offlineThread = false;
    struct OfflineScope { bool was = offlineThread; OfflineScope() { offlineThread = true; } ~OfflineScope() { offlineThread = was; } };

    // ---------------------------------------------------------------------------------------------------------
    // host side

    // the child process and the request / reply channel to it
    class Process : public juce::ChildProcessCoordinator
    {
    public:
        std::function<void (const juce::ValueTree&)> onNotice; // child → host messages without a request (message thread)
        std::atomic<bool> lost { false };

        ~Process() override
        {
            alive->store (false);
            killWorkerProcess();
        }

        // the host of a sandboxed plug-in is this same exe (MasallahStudio.exe --mssandbox:<pipe>): it is in the build
        // output, the Setup and the portable folder by construction. starts it, then waits for its "hello" (its message
        // loop runs and it can load plug-ins); false with the reason if any of that fails, nothing is left running
        bool start (juce::String& error)
        {
            const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
            crash::step (crash::u8 ("Korumalı işlem: host exe ") + exe.getFullPathName());
            if (! exe.existsAsFile())
            {
                error = juce::String::fromUTF8 ("Korumalı mod için program dosyası bulunamadı: ") + exe.getFullPathName();
                crash::step (error);
                return false;
            }
            if (! launchWorkerProcess (exe, uid, 15000, 0))
            {
                error = juce::String::fromUTF8 ("Korumalı plug-in işlemi başlatılamadı (") + exe.getFileName() + ")";
                crash::step (error);
                return false;
            }
            crash::step (crash::u8 ("Korumalı işlem başlatıldı, yanıt bekleniyor"));
            const auto r = request (msg ("hello"), 10000);
            if (! r.isValid() || ! (bool) r["ok"])
            {
                error = lost ? juce::String::fromUTF8 ("Korumalı plug-in işlemi açılışta kapandı")
                             : juce::String::fromUTF8 ("Korumalı plug-in işlemi yanıt vermedi (10 sn)");
                crash::step (error);
                lost = true;
                killWorkerProcess();
                return false;
            }
            crash::step (crash::u8 ("Korumalı işlem hazır, pid ") + r["pid"].toString());
            return true;
        }

        // sends and waits for the answer (any thread but the child's); an invalid tree on timeout or a lost process
        juce::ValueTree request (juce::ValueTree m, int timeoutMs)
        {
            if (lost) return {};
            auto w = std::make_shared<Wait>();
            int id;
            {
                const juce::ScopedLock sl (lock);
                id = ++nextId;
                waits[id] = w;
            }
            m.setProperty ("id", id, nullptr);
            if (! sendMessageToWorker (pack (m))) { forget (id); return {}; }
            w->done.wait (timeoutMs);
            forget (id);
            const juce::ScopedLock sl (lock);
            return w->reply;
        }

        void post (const juce::ValueTree& m) { if (! lost) sendMessageToWorker (pack (m)); }

    private:
        struct Wait { juce::WaitableEvent done; juce::ValueTree reply; };

        void forget (int id) { const juce::ScopedLock sl (lock); waits.erase (id); }

        void handleMessageFromWorker (const juce::MemoryBlock& mb) override
        {
            auto v = unpack (mb);
            if (! v.isValid()) return;
            if (v.hasProperty ("re"))
            {
                const juce::ScopedLock sl (lock);
                if (auto it = waits.find ((int) v["re"]); it != waits.end())
                {
                    it->second->reply = v;
                    it->second->done.signal();
                }
                return;
            }
            std::weak_ptr<std::atomic<bool>> life = alive;
            juce::MessageManager::callAsync ([this, life, v]
            {
                if (auto a = life.lock(); a != nullptr && a->load() && onNotice) onNotice (v);
            });
        }

        void handleConnectionLost() override
        {
            lost = true;
            const juce::ScopedLock sl (lock);
            for (auto& [id, w] : waits) w->done.signal();
        }

        juce::CriticalSection lock;
        std::map<int, std::shared_ptr<Wait>> waits;
        int nextId = 0;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };

    class Plugin;

    // a parameter of the sandboxed plug-in: the value goes over shared memory, the plug-in's own changes come back
    struct Param : juce::HostedAudioProcessorParameter
    {
        Param (Plugin& o, int i, const juce::ValueTree& info)
            : owner (o), index (i), name (info["name"].toString()), label (info["label"].toString()),
              def ((float) info["def"]), steps ((int) info["steps"]), discrete ((bool) info["discrete"]),
              automatable ((bool) info.getProperty ("auto", true))
        {
            value = (float) info["value"];
        }

        float getValue() const override             { return value; }
        void setValue (float v) override;
        float getDefaultValue() const override      { return def; }
        juce::String getName (int max) const override { return name.substring (0, max); }
        juce::String getLabel() const override      { return label; }
        int getNumSteps() const override            { return steps > 1 ? steps : juce::AudioProcessor::getDefaultNumParameterSteps(); }
        bool isDiscrete() const override            { return discrete; }
        bool isAutomatable() const override         { return automatable; }
        juce::String getParameterID() const override { return juce::String (index); }
        juce::String getText (float v, int max) const override { return juce::String (v, 3).substring (0, max); }
        float getValueForText (const juce::String& t) const override { return juce::jlimit (0.0f, 1.0f, t.getFloatValue()); }

        Plugin& owner;
        const int index;
        std::atomic<float> value { 0.0f };
        juce::String name, label;
        float def;
        int steps;
        bool discrete, automatable;
    };

    class Plugin : public juce::AudioPluginInstance, private juce::Timer
    {
    public:
        // starts the process and loads the plug-in there (blocks: call off the message thread when the UI must
        // stay responsive). nullptr with a reason when anything fails
        static std::unique_ptr<Plugin> create (const juce::PluginDescription& d, double rate, int block, juce::String& error)
        {
            crash::step (tr ("Korumalı işlem başlatılıyor: ") + d.name + " (" + d.manufacturerName + ")");
            auto proc = std::make_unique<Process>();
            if (! proc->start (error))
                return nullptr; // the reason is in `error`; the slot stays as it was

            static std::atomic<int> counter { 0 };
            const auto base = "MSSB_" + juce::String::toHexString ((juce::int64) juce::Time::currentTimeMillis()) + "_" + juce::String (++counter)
                            + "_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt());
            auto shm = std::make_unique<ipc::SharedMemory>();
            auto reqEv = std::make_unique<ipc::Event>(), doneEv = std::make_unique<ipc::Event>();
            if (! shm->create (base.toRawUTF8(), sizeof (Shared)) || ! reqEv->create ((base + "_q").toRawUTF8())
                || ! doneEv->create ((base + "_d").toRawUTF8()))
            {
                error = juce::String::fromUTF8 ("Paylaşımlı bellek açılamadı");
                crash::step (error);
                return nullptr;
            }
            new (shm->data()) Shared(); // zeroed atomics

            auto m = msg ("load");
            if (auto xml = d.createXml()) m.setProperty ("desc", xml->toString (juce::XmlElement::TextFormat().singleLine()), nullptr);
            m.setProperty ("rate", rate, nullptr);
            m.setProperty ("block", block, nullptr);
            m.setProperty ("shm", base, nullptr);
            crash::step (crash::u8 ("Korumalı işleme yükleme isteği: ") + d.name);
            const auto r = proc->request (m, 90000);
            if (! r.isValid())
            {
                error = proc->lost ? juce::String::fromUTF8 ("Plug-in yüklenirken korumalı işlem çöktü")
                                   : juce::String::fromUTF8 ("Plug-in yanıt vermiyor (yükleme zaman aşımı)");
                crash::step (error + ": " + d.name);
                return nullptr;
            }
            if (! (bool) r["ok"])
            {
                error = r["error"].toString();
                crash::step (crash::u8 ("Korumalı işlem plug-in'i yükleyemedi: ") + d.name + ": " + error);
                return nullptr;
            }
            crash::step (crash::u8 ("Korumalı işlemde instance hazır: ") + d.name);
            return std::unique_ptr<Plugin> (new Plugin (d, r, std::move (proc), std::move (shm), std::move (reqEv), std::move (doneEv)));
        }

        ~Plugin() override
        {
            stopTimer();
            proc.reset(); // kills the process
        }

        // the process died or stopped answering: the engine treats the insert as crashed
        bool failed() const { return dead.load(); }

        // message thread, once the insert is made: starts watching the plug-in's own parameter changes and the process
        // (the object itself may be built on a loading thread, where no timer may start)
        void attach()
        {
            if (! timerRunning && juce::MessageManager::existsAndIsCurrentThread()) { startTimerHz (15); timerRunning = true; }
        }

        // --- AudioPluginInstance ---
        void fillInPluginDescription (juce::PluginDescription& d) const override { d = desc; }
        const juce::String getName() const override { return desc.name; }
        bool isBusesLayoutSupported (const BusesLayout& l) const override { return l == getBusesLayout(); }
        double getTailLengthSeconds() const override { return tail; }
        bool acceptsMidi() const override { return midiIn; }
        bool producesMidi() const override { return midiOut; }
        bool isMidiEffect() const override { return midiEffect; }
        bool hasEditor() const override { return editorFlag && ! dead; }
        juce::AudioProcessorEditor* createEditor() override;

        void prepareToPlay (double rate, int block) override
        {
            if (! timerRunning && juce::MessageManager::existsAndIsCurrentThread()) { startTimerHz (15); timerRunning = true; }
            if (dead) return;
            auto m = msg ("prepare");
            m.setProperty ("rate", rate, nullptr);
            m.setProperty ("block", juce::jmin (block, maxBlock), nullptr);
            const auto r = proc->request (m, 15000);
            if (! r.isValid()) { markDead(); return; }
            setLatencySamples ((int) r["latency"]);
            sampleRate = rate;
        }

        void releaseResources() override { if (! dead) proc->post (msg ("release")); }

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            const int n = buffer.getNumSamples();
            auto& s = *shared();
            if (dead || n > maxBlock || proc->lost) { if (proc->lost) markDead(); quiet (buffer); midi.clear(); return; }

            if (s.done.load (std::memory_order_acquire) != sent) // the child is still on an older block
            {
                late (buffer, n);
                midi.clear();
                return;
            }

            const int ch = juce::jmin (buffer.getNumChannels(), maxCh);
            for (int c = 0; c < ch; ++c)
                std::memcpy (s.audio + (size_t) c * maxBlock, buffer.getReadPointer (c), sizeof (float) * (size_t) n);
            int count = 0;
            for (const auto meta : midi)
            {
                if (count >= maxMidi || meta.numBytes > 3 || meta.numBytes < 1) continue;
                auto& e = s.midi[count++];
                e.pos = meta.samplePosition;
                e.size = (uint8_t) meta.numBytes;
                std::memcpy (e.data, meta.data, (size_t) meta.numBytes);
            }
            midi.clear();
            s.n = n;
            s.numCh = ch;
            s.midiCount = count;
            s.req.store (++sent, std::memory_order_release);
            reqEv->signal();

            const double blockMs = 1000.0 * n / juce::jmax (8000.0, sampleRate);
            const int budget = offlineThread || isNonRealtime() ? 30000 : juce::jmax (40, (int) (blockMs * 4.0));
            const auto start = juce::Time::getMillisecondCounter();
            while (s.done.load (std::memory_order_acquire) != sent)
            {
                const int left = budget - (int) (juce::Time::getMillisecondCounter() - start);
                if (left <= 0 || proc->lost) break;
                doneEv->wait (left);
            }

            if (s.done.load (std::memory_order_acquire) != sent)
            {
                late (buffer, n);
                return;
            }
            lateSince = 0;
            for (int c = 0; c < ch; ++c)
                std::memcpy (buffer.getWritePointer (c), s.audio + (size_t) c * maxBlock, sizeof (float) * (size_t) n);
        }

        int getNumPrograms() override { return juce::jmax (1, programs.size()); }
        int getCurrentProgram() override { return program; }
        const juce::String getProgramName (int i) override { return programs[i]; }
        void changeProgramName (int, const juce::String&) override {}
        void setCurrentProgram (int i) override
        {
            if (! juce::isPositiveAndBelow (i, programs.size()) || dead) return;
            program = i;
            auto m = msg ("program");
            m.setProperty ("n", i, nullptr);
            proc->post (m);
        }

        void getStateInformation (juce::MemoryBlock& dest) override
        {
            if (! dead)
            {
                const auto r = proc->request (msg ("getState"), 10000);
                if (r.isValid() && r["data"].isBinaryData()) state = *r["data"].getBinaryData();
                else if (! r.isValid()) markDead();
            }
            dest = state; // the last state the plug-in gave: a project still saves its settings after a crash
        }

        void setStateInformation (const void* data, int size) override
        {
            state = juce::MemoryBlock (data, (size_t) size);
            if (dead) return;
            auto m = msg ("setState");
            m.setProperty ("data", juce::var (state), nullptr);
            if (! proc->request (m, 15000).isValid()) markDead();
        }

        // --- used by Param and the editor ---
        void sendParam (int i, float v)
        {
            if (! juce::isPositiveAndBelow (i, maxParams)) return;
            auto& s = *shared();
            s.inVal[i].store (v, std::memory_order_relaxed);
            s.inVer[i].fetch_add (1, std::memory_order_release);
        }

        Process& process() { return *proc; }
        std::function<void (int, int)> onEditorSize; // set by the open editor

    private:
        Plugin (const juce::PluginDescription& d, const juce::ValueTree& r, std::unique_ptr<Process> p,
                std::unique_ptr<ipc::SharedMemory> m, std::unique_ptr<ipc::Event> q, std::unique_ptr<ipc::Event> dn)
            : AudioPluginInstance (buses ((int) r["in"], (int) r["out"])),
              desc (d), proc (std::move (p)), shm (std::move (m)), reqEv (std::move (q)), doneEv (std::move (dn))
        {
            desc.name = r.getProperty ("name", d.name).toString();
            tail = (double) r["tail"];
            midiIn = (bool) r["midiIn"];
            midiOut = (bool) r["midiOut"];
            midiEffect = (bool) r["midiEffect"];
            editorFlag = (bool) r["editor"];
            pid = (int) r["pid"];
            program = (int) r["program"];
            for (auto p2 : r.getChildWithName ("programs")) programs.add (p2["name"].toString());
            setLatencySamples ((int) r["latency"]);

            int i = 0;
            for (auto info : r.getChildWithName ("params"))
            {
                if (i >= maxParams) break;
                addHostedParameter (std::make_unique<Param> (*this, i++, info));
            }
            seenOut.assign ((size_t) i, 0u);
            seenGesture.assign ((size_t) i, 0);

            proc->onNotice = [this] (const juce::ValueTree& v)
            {
                if (v["cmd"] == "editorSize" && onEditorSize) onEditorSize ((int) v["w"], (int) v["h"]);
            };
        }

        static BusesProperties buses (int in, int out)
        {
            auto set = [] (int n) { return n <= 2 ? juce::AudioChannelSet::canonicalChannelSet (n) : juce::AudioChannelSet::discreteChannels (n); };
            BusesProperties b;
            if (in > 0) b = b.withInput ("Input", set (in), true);
            if (out > 0) b = b.withOutput ("Output", set (out), true);
            return b;
        }

        Shared* shared() const { return static_cast<Shared*> (shm->data()); }

        // without an answer: an effect lets the dry signal through, an instrument is silent
        void quiet (juce::AudioBuffer<float>& b) { if (getTotalNumInputChannels() == 0) b.clear(); }

        void late (juce::AudioBuffer<float>& b, int)
        {
            quiet (b);
            const auto now = juce::Time::getMillisecondCounter();
            if (lateSince == 0) lateSince = now;
            else if (now - lateSince > 4000) markDead(); // four seconds without an answer: hung
            else if (now - lastAliveCheck > 100) // a crashed process: found within a tenth of a second
            {
                lastAliveCheck = now;
                if (pid > 0 && ! ipc::processAlive (pid)) markDead();
            }
        }

        void markDead()
        {
            if (dead.exchange (true)) return;
            if (juce::MessageManager::existsAndIsCurrentThread()) // the audio thread never writes a file
                crash::note (tr ("Korumalı plug-in yanıt vermiyor: ") + desc.name);
            else
                deadNotePending.store (true);
        }

        void timerCallback() override
        {
            if (deadNotePending.exchange (false))
                crash::note (tr ("Korumalı plug-in yanıt vermiyor: ") + desc.name);
            if (dead) { stopTimer(); return; }
            if (proc->lost || (pid > 0 && ! ipc::processAlive (pid))) markDead();
            if (dead) return;
            auto& s = *shared();
            auto& params = getParameters();
            for (int i = 0; i < (int) seenOut.size() && i < params.size(); ++i)
            {
                const auto ver = s.outVer[i].load (std::memory_order_acquire);
                if (ver != seenOut[(size_t) i])
                {
                    seenOut[(size_t) i] = ver;
                    auto* p = static_cast<Param*> (params[i]);
                    const float v = s.outVal[i].load (std::memory_order_relaxed);
                    p->value = v;
                    p->sendValueChangedMessageToListeners (v);
                }
                const int g = s.gesture[i].load (std::memory_order_relaxed);
                if (g != seenGesture[(size_t) i])
                {
                    seenGesture[(size_t) i] = g;
                    if (g != 0) params[i]->beginChangeGesture();
                    else        params[i]->endChangeGesture();
                }
            }
            const int lat = s.latency.load();
            if (lat != getLatencySamples()) setLatencySamples (lat);
        }

        juce::PluginDescription desc;
        std::unique_ptr<Process> proc;
        std::unique_ptr<ipc::SharedMemory> shm;
        std::unique_ptr<ipc::Event> reqEv, doneEv;
        juce::MemoryBlock state;
        juce::StringArray programs;
        int program = 0;
        double tail = 0.0, sampleRate = 44100.0;
        bool midiIn = false, midiOut = false, midiEffect = false, editorFlag = false, timerRunning = false;
        uint32_t sent = 0;
        juce::uint32 lateSince = 0, lastAliveCheck = 0;
        int pid = 0;
        std::atomic<bool> dead { false };
        std::atomic<bool> deadNotePending { false };
        std::vector<uint32_t> seenOut;
        std::vector<int> seenGesture;
    };

    inline void Param::setValue (float v)
    {
        value = v;
        owner.sendParam (index, v);
    }

    // the plug-in's own window, shown inside our plug-in frame. on Windows the child's window is put into ours
    // (it stays a window of the other process: a crash there cannot take this one down)
    class Editor : public juce::AudioProcessorEditor
    {
    public:
        explicit Editor (Plugin& p) : AudioProcessorEditor (p), owner (p)
        {
            setOpaque (true);
            crash::step (crash::u8 ("Korumalı editör isteniyor: ") + owner.getName());
            const auto r = owner.process().request (msg ("openEditor"), 8000);
            int w = (int) r.getProperty ("w", 420), h = (int) r.getProperty ("h", 140);
           #if JUCE_WINDOWS
            const auto handle = (juce::int64) r.getProperty ("hwnd", 0);
            void* hwnd = (void*) (juce::pointer_sized_int) handle;
            if (handle != 0 && ipc::windowExists (hwnd))
            {
                crash::step (crash::u8 ("Korumalı editör penceresi gömülüyor: ") + owner.getName());
                host.setHWND (hwnd);
                addAndMakeVisible (host);
            }
            else
           #endif
                message = r.isValid() ? juce::String::fromUTF8 ("Plug-in arayüzü ayrı pencerede açıldı")
                                      : juce::String::fromUTF8 ("Plug-in arayüzü açılamadı (yanıt yok)");
            setSize (juce::jlimit (120, 4000, w), juce::jlimit (60, 3000, h));
            juce::Component::SafePointer<Editor> safe (this);
            owner.onEditorSize = [safe] (int nw, int nh) { if (safe != nullptr) safe->setSize (juce::jlimit (120, 4000, nw), juce::jlimit (60, 3000, nh)); };
        }

        ~Editor() override
        {
            owner.onEditorSize = nullptr;
           #if JUCE_WINDOWS
            host.setHWND (nullptr); // hands the window back before the child destroys it
           #endif
            owner.process().post (msg ("closeEditor"));
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff1d2127));
            if (message.isNotEmpty())
            {
                g.setColour (juce::Colour (0xffaab2bd));
                g.setFont (Fonts::regular (13.0f));
                g.drawFittedText (message, getLocalBounds().reduced (12), juce::Justification::centred, 3);
            }
        }

        void resized() override
        {
           #if JUCE_WINDOWS
            host.setBounds (getLocalBounds());
           #endif
        }

    private:
        Plugin& owner;
        juce::String message;
       #if JUCE_WINDOWS
        juce::HWNDComponent host;
       #endif
    };

    inline juce::AudioProcessorEditor* Plugin::createEditor() { return dead ? nullptr : new Editor (*this); }

    // ---------------------------------------------------------------------------------------------------------
    // child side: the process that holds one real plug-in

    class Worker : public juce::ChildProcessWorker, private juce::AudioProcessorParameter::Listener, private juce::Thread,
                   private juce::ComponentListener
    {
    public:
        Worker() : juce::Thread ("sandbox audio") {}

        ~Worker() override { stopThread (2000); }

    private:
        void handleMessageFromCoordinator (const juce::MemoryBlock& mb) override
        {
            auto v = unpack (mb);
            if (! v.isValid()) return;
            juce::MessageManager::callAsync ([this, v] { handle (v); });
        }

        // the main program went away (or asked us to stop): leave at once, without running the plug-in's teardown
        void handleConnectionLost() override { std::_Exit (0); }

        void reply (const juce::ValueTree& request, juce::ValueTree r)
        {
            r.setProperty ("re", request["id"], nullptr);
            sendMessageToCoordinator (pack (r));
        }

        void handle (const juce::ValueTree& m)
        {
            const auto cmd = m["cmd"].toString();
            juce::ValueTree r ("r");
            if (cmd == "hello")            { r.setProperty ("ok", true, nullptr); r.setProperty ("pid", ipc::currentProcessId(), nullptr); }
            else if (cmd == "load")        load (m, r);
            else if (cmd == "prepare")     prepare (m, r);
            else if (cmd == "release")     { if (plugin != nullptr) { const juce::ScopedLock sl (plugin->getCallbackLock()); plugin->releaseResources(); } return; }
            else if (cmd == "getState")    { juce::MemoryBlock mb; if (plugin != nullptr) plugin->getStateInformation (mb); r.setProperty ("data", juce::var (mb), nullptr); }
            else if (cmd == "setState")
            {
                if (plugin != nullptr && m["data"].isBinaryData())
                    if (auto* b = m["data"].getBinaryData()) plugin->setStateInformation (b->getData(), (int) b->getSize());
            }
            else if (cmd == "program")     { if (plugin != nullptr) plugin->setCurrentProgram ((int) m["n"]); return; }
            else if (cmd == "openEditor")  openEditor (r);
            else if (cmd == "closeEditor") { closeEditor(); return; }
            else return;
            reply (m, r);
        }

        void load (const juce::ValueTree& m, juce::ValueTree& r)
        {
            juce::PluginDescription d;
            if (auto xml = juce::parseXML (m["desc"].toString())) d.loadFromXml (*xml);
            crash::start (tr ("korumalı plug-in: ") + d.name + " (" + d.manufacturerName + ")");
            crash::setThreadRole ("arayüz (korumalı)");
            crash::step (crash::u8 ("Korumalı işlem: plug-in yükleniyor ") + d.fileOrIdentifier);

            const auto base = m["shm"].toString();
            if (! shm.open (base.toRawUTF8(), sizeof (Shared)) || ! reqEv.open ((base + "_q").toRawUTF8())
                || ! doneEv.open ((base + "_d").toRawUTF8()))
            {
                r.setProperty ("ok", false, nullptr);
                r.setProperty ("error", juce::String::fromUTF8 ("Paylaşımlı bellek açılamadı"), nullptr);
                return;
            }

            juce::String error;
            juce::VST3PluginFormat format;
            const double rate = m["rate"];
            const int block = juce::jmin ((int) m["block"], maxBlock);
            crash::guarded (tr ("Plug-in oluşturuluyor: ") + d.name, [&] { plugin = format.createInstanceFromDescription (d, rate, block, error); }, &error);
            if (plugin == nullptr)
            {
                r.setProperty ("ok", false, nullptr);
                r.setProperty ("error", error.isEmpty() ? juce::String::fromUTF8 ("Plug-in oluşturulamadı") : error, nullptr);
                return;
            }
            crash::reinstall();

            plugin->disableNonMainBuses(); // multi-output instruments: only the main pair (else 16-64 channels and a refusal)
            auto layout = plugin->getBusesLayout(); // stereo main buses, as in the main program
            if (! layout.inputBuses.isEmpty())  layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
            if (! layout.outputBuses.isEmpty()) layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
            plugin->setBusesLayout (layout);

            const int in = plugin->getTotalNumInputChannels(), out = plugin->getTotalNumOutputChannels();
            if (juce::jmax (in, out) > maxCh)
            {
                r.setProperty ("ok", false, nullptr);
                r.setProperty ("error", juce::String::fromUTF8 ("Plug-in'in kanal sayısı çok fazla"), nullptr);
                return;
            }

            r.setProperty ("ok", true, nullptr);
            r.setProperty ("pid", ipc::currentProcessId(), nullptr);
            r.setProperty ("name", plugin->getName(), nullptr);
            r.setProperty ("in", in, nullptr);
            r.setProperty ("out", out, nullptr);
            r.setProperty ("latency", plugin->getLatencySamples(), nullptr);
            r.setProperty ("tail", plugin->getTailLengthSeconds(), nullptr);
            r.setProperty ("midiIn", plugin->acceptsMidi(), nullptr);
            r.setProperty ("midiOut", plugin->producesMidi(), nullptr);
            r.setProperty ("midiEffect", plugin->isMidiEffect(), nullptr);
            r.setProperty ("editor", plugin->hasEditor(), nullptr);
            r.setProperty ("program", plugin->getCurrentProgram(), nullptr);

            juce::ValueTree programs ("programs");
            for (int i = 0; i < juce::jmin (plugin->getNumPrograms(), 1024); ++i)
                programs.appendChild (juce::ValueTree ("p", { { "name", plugin->getProgramName (i) } }), nullptr);
            r.appendChild (programs, nullptr);

            juce::ValueTree params ("params");
            const auto& list = plugin->getParameters();
            for (int i = 0; i < list.size() && i < maxParams; ++i)
            {
                auto* p = list[i];
                juce::ValueTree t ("p");
                t.setProperty ("name", p->getName (128), nullptr);
                t.setProperty ("label", p->getLabel(), nullptr);
                t.setProperty ("def", p->getDefaultValue(), nullptr);
                t.setProperty ("value", p->getValue(), nullptr);
                t.setProperty ("steps", p->getNumSteps(), nullptr);
                t.setProperty ("discrete", p->isDiscrete(), nullptr);
                t.setProperty ("auto", p->isAutomatable(), nullptr);
                params.appendChild (t, nullptr);
                shared()->inVal[i].store (p->getValue());
                p->addListener (this);
            }
            numParams = juce::jmin (list.size(), maxParams);
            seenIn.assign ((size_t) numParams, 0u);
            r.appendChild (params, nullptr);
        }

        void prepare (const juce::ValueTree& m, juce::ValueTree& r)
        {
            if (plugin == nullptr) return;
            const double rate = m["rate"];
            const int block = juce::jlimit (16, maxBlock, (int) m["block"]);
            stopThread (2000);
            {
                const juce::ScopedLock sl (plugin->getCallbackLock());
                plugin->releaseResources();
                plugin->setRateAndBufferSizeDetails (rate, block);
                plugin->prepareToPlay (rate, block);
            }
            buffer.setSize (juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()), maxBlock);
            midi.ensureSize (maxMidi * 8);
            shared()->latency = plugin->getLatencySamples();
            r.setProperty ("latency", plugin->getLatencySamples(), nullptr);
            startThread (juce::Thread::Priority::highest);
        }

        void run() override
        {
            crash::setThreadRole ("ses (korumalı)");
            ipc::boostAudioThread();
            auto& s = *shared();
            uint32_t last = s.done.load();
            while (! threadShouldExit())
            {
                if (! reqEv.wait (100)) continue;
                const uint32_t seq = s.req.load (std::memory_order_acquire);
                if (seq == last) continue;
                last = seq;

                const int n = juce::jlimit (0, maxBlock, s.n), ch = juce::jlimit (0, maxCh, s.numCh);
                for (int i = 0; i < numParams; ++i) // the host's parameter changes
                {
                    const auto ver = s.inVer[i].load (std::memory_order_acquire);
                    if (ver == seenIn[(size_t) i]) continue;
                    seenIn[(size_t) i] = ver;
                    applying = true;
                    plugin->getParameters()[i]->setValue (s.inVal[i].load (std::memory_order_relaxed));
                    applying = false;
                }

                midi.clear();
                for (int i = 0; i < juce::jlimit (0, maxMidi, s.midiCount); ++i)
                {
                    const auto& e = s.midi[i];
                    midi.addEvent (e.data, juce::jlimit (1, 3, (int) e.size), juce::jlimit (0, juce::jmax (0, n - 1), e.pos));
                }

                buffer.clear();
                const int use = juce::jmin (ch, buffer.getNumChannels());
                for (int c = 0; c < use; ++c)
                    std::memcpy (buffer.getWritePointer (c), s.audio + (size_t) c * maxBlock, sizeof (float) * (size_t) n);

                {
                    const juce::ScopedLock sl (plugin->getCallbackLock());
                    juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), n);
                    plugin->processBlock (view, midi);
                }

                for (int c = 0; c < use; ++c)
                    std::memcpy (s.audio + (size_t) c * maxBlock, buffer.getReadPointer (c), sizeof (float) * (size_t) n);
                s.latency.store (plugin->getLatencySamples(), std::memory_order_relaxed);
                s.done.store (seq, std::memory_order_release);
                doneEv.signal();
            }
        }

        // the plug-in's own editor changed a parameter: tell the host (not when we set it ourselves)
        void parameterValueChanged (int i, float v) override
        {
            if (applying || ! juce::isPositiveAndBelow (i, numParams)) return;
            shared()->outVal[i].store (v, std::memory_order_relaxed);
            shared()->outVer[i].fetch_add (1, std::memory_order_release);
        }

        void parameterGestureChanged (int i, bool starting) override
        {
            if (juce::isPositiveAndBelow (i, numParams)) shared()->gesture[i].store (starting ? 1 : 0);
        }

        void openEditor (juce::ValueTree& r)
        {
            if (plugin == nullptr) return;
            if (holder == nullptr)
            {
                juce::AudioProcessorEditor* e = nullptr;
                juce::String error;
                crash::guarded (tr ("Plug-in arayüzü açılıyor (korumalı)"), [&] { e = plugin->createEditorIfNeeded(); }, &error);
                if (e == nullptr) e = new juce::GenericAudioProcessorEditor (*plugin);
                editor.reset (e);
                holder = std::make_unique<juce::Component>();
                holder->setOpaque (true);
                holder->addAndMakeVisible (*editor);
                holder->setSize (editor->getWidth(), editor->getHeight());
                editor->addComponentListener (this);
               #if JUCE_WINDOWS
                holder->addToDesktop (0); // no frame, not on the taskbar: the main program puts it into its own window
               #else
                holder->addToDesktop (juce::ComponentPeer::windowHasTitleBar | juce::ComponentPeer::windowHasCloseButton
                                      | juce::ComponentPeer::windowAppearsOnTaskbar);
                holder->setName (plugin->getName());
               #endif
                holder->setVisible (true);
            }
            r.setProperty ("w", holder->getWidth(), nullptr);
            r.setProperty ("h", holder->getHeight(), nullptr);
           #if JUCE_WINDOWS
            r.setProperty ("hwnd", (juce::int64) (juce::pointer_sized_int) holder->getWindowHandle(), nullptr);
           #endif
        }

        void closeEditor()
        {
            if (editor != nullptr) editor->removeComponentListener (this);
            if (holder != nullptr) holder->removeFromDesktop();
            editor.reset();
            holder.reset();
        }

        void componentMovedOrResized (juce::Component& c, bool, bool wasResized) override
        {
            if (! wasResized || holder == nullptr || &c != editor.get()) return;
            holder->setSize (c.getWidth(), c.getHeight());
            auto n = msg ("editorSize");
            n.setProperty ("w", c.getWidth(), nullptr);
            n.setProperty ("h", c.getHeight(), nullptr);
            sendMessageToCoordinator (pack (n));
        }

        Shared* shared() const { return static_cast<Shared*> (shm.data()); }

        std::unique_ptr<juce::AudioPluginInstance> plugin;
        std::unique_ptr<juce::AudioProcessorEditor> editor; // before holder: the holder goes first
        std::unique_ptr<juce::Component> holder;
        ipc::SharedMemory shm;
        ipc::Event reqEv, doneEv;
        juce::AudioBuffer<float> buffer;
        juce::MidiBuffer midi;
        std::vector<uint32_t> seenIn;
        int numParams = 0;
        static inline thread_local bool applying = false;
    };

    // the command-line switch of a sandbox process
    inline bool isWorkerCommandLine (const juce::String& commandLine) { return commandLine.contains (juce::String ("--") + uid + ":"); }

    // --sandboxtest (build workflow, and anyone checking an install): the sandbox host starts from this exe's folder and
    // answers. no plug-in needed
    inline bool hostTest (juce::String& result)
    {
        Process p;
        juce::String error;
        const bool ok = p.start (error);
        result = ok ? juce::String ("sandbox host ok: ") + juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName()
                    : error;
        return ok;
    }

    // end-to-end check of protected mode with a test plug-in (env MS_TEST_VST3 = path of a VST3 with the parameters
    // gain, crash, hang): sound through the other process, parameters, state, latency, then a crash and a hang
    inline bool selfTest (const juce::String& path)
    {
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> types;
        format.findAllTypesForFile (types, path);
        if (types.isEmpty()) { std::printf ("  sandbox: no plug-in in %s\n", path.toRawUTF8()); return false; }

        auto check = [] (bool ok, const char* what) { std::printf ("  sandbox %-28s %s\n", what, ok ? "ok" : "FAILED"); return ok; };
        auto block = [] (Plugin& p, float in) { juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
                                                for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::fill (b.getWritePointer (c), in, 512);
                                                p.processBlock (b, m); return b.getSample (1, 100); };
        bool all = true;
        juce::String error;
        auto p = Plugin::create (*types[0], 48000.0, 512, error);
        if (! check (p != nullptr, "load")) { std::printf ("  %s\n", error.toRawUTF8()); return false; }
        p->prepareToPlay (48000.0, 512);
        all &= check (p->getLatencySamples() == 7, "latency");
        all &= check (std::abs (block (*p, 1.0f) - 0.5f) < 1.0e-4f, "audio through the process");
        p->getParameters()[0]->setValue (0.25f);
        all &= check (std::abs (block (*p, 1.0f) - 0.25f) < 1.0e-4f, "parameter to the plug-in");
        juce::MemoryBlock st;
        p->getStateInformation (st);
        p->getParameters()[0]->setValue (0.9f);
        block (*p, 1.0f);
        p->setStateInformation (st.getData(), (int) st.getSize());
        all &= check (std::abs (block (*p, 1.0f) - 0.25f) < 1.0e-4f, "state save / restore");

        p->getParameters()[1]->setValue (1.0f); // crash
        for (int i = 0; i < 200 && ! p->failed(); ++i) { block (*p, 1.0f); juce::Thread::sleep (10); }
        all &= check (p->failed(), "crash detected, host alive");
        all &= check (block (*p, 1.0f) == 1.0f, "dry signal after crash");

        auto q = Plugin::create (*types[0], 48000.0, 512, error);
        if (q != nullptr)
        {
            q->prepareToPlay (48000.0, 512);
            q->getParameters()[2]->setValue (1.0f); // hang
            const auto t0 = juce::Time::getMillisecondCounter();
            while (! q->failed() && juce::Time::getMillisecondCounter() - t0 < 8000) { block (*q, 1.0f); juce::Thread::sleep (10); }
            all &= check (q->failed(), "hang detected (4 s)");
        }
        else all &= check (false, "second load");
        return all;
    }
}
