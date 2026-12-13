#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <map>
#include "Eq.h"
#include "Clips.h"

struct Insert : juce::AudioProcessorParameter::Listener
{
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<juce::Component> window; // declared after plugin: destroyed first
    std::atomic<bool> bypass { false }, crashed { false };
    bool reported = false; // message thread: the crash warning was shown
    std::atomic<bool> edited { false }; // a parameter changed in the plug-in's editor
    std::unique_ptr<std::atomic<bool>[]> touched; // per parameter: held by the plug-in's own editor
    int numTouched = 0;

    void watch() // call once the plug-in exists
    {
        const auto& params = plugin->getParameters();
        numTouched = params.size();
        touched.reset (new std::atomic<bool>[(size_t) numTouched]);
        for (int i = 0; i < numTouched; ++i)
        {
            touched[(size_t) i] = false;
            params[i]->addListener (this);
        }
    }

    ~Insert() override
    {
        if (plugin != nullptr)
            for (auto* p : plugin->getParameters())
                p->removeListener (this);
    }

    void parameterValueChanged (int, float) override { edited = true; }
    void parameterGestureChanged (int i, bool starting) override
    {
        edited = true;
        if (i >= 0 && i < numTouched) touched[(size_t) i] = starting;
    }
};

struct Channel;

// delay line for plug-in delay compensation; allocated on the message thread
struct Delay
{
    static constexpr int size = 1 << 15; // longest compensation, in samples
    juce::AudioBuffer<float> ring;
    int pos = 0;

    void prepare() { ring.setSize (2, size); ring.clear(); pos = 0; }
    void reset() { ring.clear(); pos = 0; } // no allocation: for the audio thread

    void run (const juce::AudioBuffer<float>& in, juce::AudioBuffer<float>& out, int n, int delay)
    {
        delay = juce::jlimit (0, size - 1, delay);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* r = ring.getWritePointer (ch);
            const auto* src = in.getReadPointer (ch);
            auto* dst = out.getWritePointer (ch);
            for (int i = 0; i < n; ++i)
            {
                r[(pos + i) & (size - 1)] = src[i];
                dst[i] = r[(pos + i - delay) & (size - 1)];
            }
        }
        pos = (pos + n) & (size - 1);
    }
};

// the live Event FX chain of one region: VST3 slots that only that region's sound passes through. the region keeps
// the plain data (EventSetup); the audio thread only works with this
struct EventRuntime
{
    static constexpr int numSlots = EventSetup::numSlots;

    int id = 0;                              // the region it belongs to
    std::shared_ptr<const EventSetup> setup; // what was last saved into the region; message thread
    std::unique_ptr<Insert> slots[numSlots];
    bool failed[numSlots] {};                // the setup has a plug-in here that could not be loaded
    std::atomic<bool> post { false };        // false = before the channel strip, true = after it
    std::unique_ptr<juce::Component> window; // the Event FX window; declared after slots: destroyed first
    bool stale = false;                      // a slot was changed: save into the region again; message thread
    juce::AudioBuffer<float> buf;
    Delay trim;                              // post: lines this chain up with the slowest one on the channel
    double rate = 0.0;
    int block = 0;
    juce::int64 expect = -1, quiet = 0;      // audio thread: the next block it expects, silent samples since the end

    int latency() const
    {
        int total = 0;
        for (auto& s : slots)
            if (s != nullptr && s->plugin != nullptr && ! s->bypass && ! s->crashed)
                total += s->plugin->getLatencySamples();
        return total;
    }

    double tailSeconds() const // what the plug-ins say; many say 0, the engine then waits for silence
    {
        double t = 0.0;
        for (auto& s : slots)
            if (s != nullptr && s->plugin != nullptr && ! s->bypass && ! s->crashed)
                t = juce::jmax (t, s->plugin->getTailLengthSeconds());
        return std::isfinite (t) ? juce::jmin (t, 30.0) : 30.0;
    }

    void restart() // a fresh start: no old tail, no old delay line
    {
        for (auto& s : slots)
            if (s != nullptr && s->plugin != nullptr) s->plugin->reset();
        trim.reset();
        quiet = 0;
    }
};

// false if the plug-in crashed or threw. kept free of C++ objects, as __try requires
inline bool processGuarded (juce::AudioProcessor& p, juce::AudioBuffer<float>& b, juce::MidiBuffer& m)
{
   #if JUCE_MSVC
    __try { p.processBlock (b, m); return true; }
    __except (1) { return false; }
   #else
    p.processBlock (b, m);
    return true;
   #endif
}

struct Send
{
    Channel* target = nullptr;
    std::atomic<float> gain { 0.25f };
    std::atomic<bool> pre { false };
    float last = 0.0f;
    Delay delay;
};

struct LaneKey // what an automation lane controls: 0 volume (dB), 1 pan, 2 plug-in parameter (0..1)
{
    int kind = 0, slot = 0, param = 0;
    bool operator== (const LaneKey& o) const { return kind == o.kind && slot == o.slot && param == o.param; }
};

struct AutoPoint { double t; float v; };

struct AutoLane
{
    LaneKey key;
    juce::String name;
    std::vector<AutoPoint> pts; // sorted by time, linear between points
    bool latched = false, writing = false; // audio thread
    double prevT = 0.0, lastPointT = 0.0;
    float lastV = 0.0f;
};

enum AutoMode { autoOff, autoRead, autoTouch, autoLatch, autoWrite };

inline const char* autoName (int mode)
{
    static const char* const names[] { "Off", "Read", "Touch", "Latch", "Write" };
    return names[juce::jlimit (0, 4, mode)];
}

inline void laneRange (const LaneKey& k, float& lo, float& hi)
{
    lo = k.kind == 0 ? -60.0f : k.kind == 1 ? -1.0f : 0.0f;
    hi = k.kind == 0 ? 6.0f : 1.0f;
}

inline bool valueAt (const std::vector<AutoPoint>& p, double t, float& out)
{
    if (p.empty()) return false;
    auto it = std::lower_bound (p.begin(), p.end(), t, [] (const AutoPoint& q, double x) { return q.t < x; });
    if (it == p.begin()) { out = it->v; return true; }
    if (it == p.end())   { out = p.back().v; return true; }
    const auto& a = *(it - 1);
    const double f = (t - a.t) / juce::jmax (1.0e-9, it->t - a.t);
    out = a.v + (float) f * (it->v - a.v);
    return true;
}

struct Channel // a track, a bus (aux) or the master
{
    static constexpr int numInserts = 6, numSends = 4;

    juce::String name;
    juce::Colour colour { 0xff2ec4a6 };
    bool isBus = false;
    Channel* output = nullptr; // nullptr = master
    Send sends[numSends];

    std::unique_ptr<Insert> inserts[numInserts];
    juce::AudioBuffer<float> input; // what is routed into a bus
    std::vector<Clip> clips;
    std::vector<AutoLane> lanes;
    LaneKey active; // the lane that Write mode records

    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> recorder; // set while recording
    juce::File recFile;
    double recStart = 0.0;

    std::atomic<float> gain { 1.0f }, pan { 0.0f }, peak[2] { 0.0f, 0.0f };
    std::atomic<bool> mute { false }, solo { false }, mono { false }, invert { false }, armed { false },
        touchGain { false }, touchPan { false };
    std::atomic<int> autoMode { 0 }, inputSel { 0 }; // input: 0 = in 1, 1 = in 2, 2 = in 1+2
    int group = 0; // fader group, 0 = none; message thread only
    float last[2] {}, outLast = 0.0f;
    bool carry = false, lead = false; // solo path, audio thread only
    Delay delay; // on the way to the output
    Delay postDelay; // the channel's own signal waits here while a Post-Strip Event FX chain has latency
    int inLat = 0, outLat = 0;
};

struct Take { Channel* channel; juce::File file; double start; };

class Engine : public juce::AudioIODeviceCallback
{
public:
    juce::TimeSliceThread writerThread { "Audio writer" }; // before the channels: their recorders use it
    std::vector<std::unique_ptr<Channel>> tracks, buses;
    Channel master;
    juce::AudioBuffer<float> mix;
    std::atomic<bool> playing { false }, recording { false }, metronome { false }, autoChanged { false };
    std::atomic<double> position { 0.0 }, bpm { 120.0 };
    std::atomic<int> beats { 4 }, unit { 4 }, latency { 0 }; // latency: plug-ins, in samples
    static constexpr size_t maxPoints = 20000; // room reserved per automation lane

    Engine()
    {
        formats.registerBasicFormats();
        writerThread.startThread();
        master.name = "Master";
        master.colour = juce::Colour (0xffe8833a);
        for (int i = 0; i < 8; ++i) add (false);
    }

    double beatSeconds() const { return 60.0 / bpm * 4.0 / unit; }

    Channel& add (bool bus)
    {
        auto c = std::make_unique<Channel>();
        c->isBus = bus;
        c->name = bus ? "Bus " + juce::String (++busCount) : "Kanal " + juce::String (++trackCount);
        if (bus) c->colour = juce::Colour (0xffe6d34a);
        auto& ref = *c;
        prepareChannel (ref); // allocates, so before the lock: the audio thread cannot see it yet

        const juce::ScopedLock sl (lock);
        (bus ? buses : tracks).push_back (std::move (c));
        updateOrder();
        return ref;
    }

    void remove (Channel& c)
    {
        std::unique_ptr<Channel> dead; // destroyed after the lock is released
        {
            const juce::ScopedLock sl (lock);
            for (auto* other : order)
            {
                if (other->output == &c) other->output = nullptr;
                for (auto& s : other->sends)
                    if (s.target == &c) s.target = nullptr;
            }
            auto& list = c.isBus ? buses : tracks;
            for (auto it = list.begin(); it != list.end(); ++it)
                if (it->get() == &c)
                {
                    dead = std::move (*it);
                    list.erase (it);
                    break;
                }
            updateOrder();
        }
    }

    // a bus may only feed buses created after it, so there are no feedback loops
    std::vector<Channel*> targetsFor (const Channel& c) const
    {
        std::vector<Channel*> result;
        bool after = ! c.isBus;
        for (auto& b : buses)
        {
            if (after) result.push_back (b.get());
            after = after || b.get() == &c;
        }
        return result;
    }

    void route (Channel*& slot, Channel* target)
    {
        const juce::ScopedLock sl (lock);
        slot = target;
    }

    // --- regions ---

    int nextId() { return ++clipCounter; }

    // shortcut: decodes the whole file on the message thread; stream from disk if long files freeze the UI
    std::shared_ptr<const Source> readSource (const juce::File& file)
    {
        const auto key = file.getFullPathName();
        const auto it = sources.find (key);
        if (it != sources.end())
            if (auto s = it->second.lock()) return s;

        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
        if (r == nullptr || r->lengthInSamples <= 0 || (double) r->lengthInSamples > r->sampleRate * 3600.0)
            return nullptr;

        auto s = std::make_shared<Source>();
        s->audio.setSize (2, (int) r->lengthInSamples);
        if (! r->read (&s->audio, 0, s->audio.getNumSamples(), 0, true, true)) // mono is copied to both sides
            return nullptr;

        s->rate = r->sampleRate;
        s->file = file;
        s->name = file.getFileNameWithoutExtension();
        sources[key] = s;
        return s;
    }

    Clip makeClip (std::shared_ptr<const Source> src, double at)
    {
        Clip c;
        c.id = nextId();
        c.start = at;
        c.length = src->audio.getNumSamples() / src->rate;
        c.src = std::move (src);
        return c;
    }

    juce::File mediaDir; // where new audio files go; empty = Documents/MixDesk/Audio

    // makes src match the region's reverse, stretch and pitch; the file's own audio stays as it is
    void conform (Clip& c)
    {
        const auto orig = c.original();
        c.orig = orig;
        c.src = orig;
        if (orig->audio.getNumSamples() == 0
            || (! c.reverse && std::abs (c.stretch - 1.0) < 1.0e-6 && std::abs (c.semis) < 1.0e-3f))
            return;

        const auto key = orig->file.getFullPathName() + "|" + juce::String ((int) c.reverse) + "|"
                             + juce::String (c.stretch, 6) + "|" + juce::String (c.semis, 2);
        if (auto cached = sources[key].lock()) { c.src = cached; return; }

        auto s = std::make_shared<Source>();
        s->audio = processAudio (orig->audio, c.reverse, c.stretch, c.semis);
        s->rate = orig->rate;
        s->file = orig->file;
        s->name = orig->name;
        sources[key] = s;
        c.src = s;
    }

    // writes audio to a new 32-bit WAV and reads it back as a source; nullptr if it cannot be written
    std::shared_ptr<const Source> writeNewSource (const juce::AudioBuffer<float>& audio, double rate, const juce::String& name)
    {
        const auto folder = mediaDir != juce::File()
                                ? mediaDir
                                : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("MixDesk/Audio");
        folder.createDirectory();
        const auto file = folder.getNonexistentChildFile (juce::File::createLegalFileName (name), ".wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
            if (stream == nullptr) return nullptr;
            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), rate, 2, 32, {}, 0));
            if (writer == nullptr) return nullptr;
            stream.release(); // the writer owns it now
            if (! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples())) return nullptr;
        }
        return readSource (file);
    }

    std::vector<Clip> getClips (Channel& c)
    {
        const juce::ScopedLock sl (lock);
        return c.clips;
    }

    void setClips (Channel& c, std::vector<Clip> clips)
    {
        resolveFx (clips); // the plug-in chains are built here, outside the audio lock
        setClipsLocked (c, std::move (clips));
    }

    void setClipsLocked (Channel& c, std::vector<Clip> clips)
    {
        {
            const juce::ScopedLock sl (lock);
            std::swap (c.clips, clips);
        }
        // the old list (and any source only it used) dies here, outside the audio lock
    }

    // --- Event FX: VST3 chains that only one region's sound passes through ---

    juce::AudioPluginFormat* vstFormat = nullptr;       // where the chains get their plug-ins; set by the owner
    juce::StringArray fxProblems;                       // plug-ins a chain could not load, to tell the person
    std::map<int, std::shared_ptr<EventRuntime>> fxRuns; // by region id; kept after a delete, so undo gets it back
    std::vector<std::unique_ptr<Insert>> fxDead;        // plug-ins that were taken out, for the same reason

    // the live chain of a region, built from its setup (message thread); nullptr without a plug-in format
    std::shared_ptr<EventRuntime> buildRun (int id, std::shared_ptr<const EventSetup> setup)
    {
        if (vstFormat == nullptr || setup == nullptr) return nullptr;

        auto r = std::make_shared<EventRuntime>();
        r->id = id;
        r->setup = setup;
        r->post = setup->post;
        for (int i = 0; i < EventRuntime::numSlots; ++i)
        {
            const auto& slot = setup->slots[i];
            if (slot.desc.name.isEmpty()) continue;

            juce::String error;
            auto insert = makeInsert (*vstFormat, slot.desc, error, slot.state.getSize() > 0 ? &slot.state : nullptr);
            if (insert == nullptr)
            {
                r->failed[i] = true;
                fxProblems.add ("Event FX: " + slot.desc.name + ": " + error);
                continue;
            }
            insert->bypass = slot.bypass;
            r->slots[i] = std::move (insert);
        }
        prepareRun (*r);
        return r;
    }

    // the chain as plain data, with the plug-ins' states as they are now
    std::shared_ptr<const EventSetup> snapshotFx (const EventRuntime& r) const
    {
        auto s = std::make_shared<EventSetup>();
        s->post = r.post;
        for (int i = 0; i < EventRuntime::numSlots; ++i)
        {
            if (auto& in = r.slots[i]; in != nullptr && in->plugin != nullptr)
            {
                s->slots[i].desc = in->plugin->getPluginDescription();
                in->plugin->getStateInformation (s->slots[i].state);
                s->slots[i].bypass = in->bypass;
            }
            else if (r.failed[i] && r.setup != nullptr) // not loaded now: keep what the project had
                s->slots[i] = r.setup->slots[i];
        }
        return s;
    }

    // puts a plug-in (or nothing) in a slot; the old one is kept alive because undo steps of its window point at it
    void fxExchange (EventRuntime& r, int i, std::unique_ptr<Insert> next)
    {
        {
            const juce::ScopedLock sl (lock);
            std::swap (r.slots[i], next);
            r.failed[i] = false;
            r.stale = true;
        }
        if (next != nullptr)
        {
            if (next->window != nullptr) next->window->setVisible (false);
            fxDead.push_back (std::move (next));
        }
    }

    void fxMove (EventRuntime& r, int from, int to)
    {
        auto moved = std::make_shared<EventSetup> (*r.setup); // slots that failed to load move too
        auto rotate = [from, to] (auto* a)
        {
            if (from < to) std::rotate (a + from, a + from + 1, a + to + 1);
            else           std::rotate (a + to, a + from, a + from + 1);
        };
        rotate (moved->slots);

        const juce::ScopedLock sl (lock);
        rotate (r.slots);
        rotate (r.failed);
        r.setup = moved;
        r.stale = true;
    }

    void fxRoute (EventRuntime& r, bool post)
    {
        const juce::ScopedLock sl (lock);
        r.post = post;
        r.expect = -1;
    }

    // the region's live chain, made empty if it has none yet
    std::shared_ptr<EventRuntime> openFx (Channel& c, int id)
    {
        auto clips = getClips (c);
        for (auto& clip : clips)
            if (clip.id == id && clip.fx == nullptr) clip.fx = std::make_shared<EventSetup>();
        setClips (c, std::move (clips));
        const auto it = fxRuns.find (id);
        return it != fxRuns.end() ? it->second : nullptr;
    }

    // where the last Event FX tail ends, as far as the plug-ins say
    double fxEndSeconds() const
    {
        double end = 0.0;
        for (auto& c : tracks)
            for (auto& clip : c->clips)
                if (clip.run != nullptr && ! clip.mute)
                    end = juce::jmax (end, clip.end() + clip.run->tailSeconds());
        return end;
    }

    // keeps what the regions saved in step with their live chains (parameter edits, bypass in a plug-in window).
    // true if a region changed (message thread)
    bool refreshFx()
    {
        bool any = false;
        for (auto& [id, r] : fxRuns)
        {
            bool dirty = r->stale || r->setup->post != r->post.load();
            for (int i = 0; i < EventRuntime::numSlots; ++i)
                if (auto& s = r->slots[i]; s != nullptr)
                {
                    dirty = s->edited.exchange (false) || dirty;
                    dirty = dirty || s->bypass.load() != r->setup->slots[i].bypass;
                }
            if (! dirty) continue;

            r->stale = false;
            const auto fresh = snapshotFx (*r);
            const juce::ScopedLock sl (lock);
            r->setup = fresh;
            for (auto& c : tracks)
                for (auto& clip : c->clips)
                    if (clip.run == r) clip.fx = fresh;
            any = true;
        }
        return any;
    }

    // --- automation ---

    AutoLane* findLane (Channel& c, const LaneKey& k) // lock held by the caller
    {
        for (auto& l : c.lanes)
            if (l.key == k) return &l;
        return nullptr;
    }

    std::vector<AutoPoint> getPoints (Channel& c, const LaneKey& k)
    {
        const juce::ScopedLock sl (lock);
        auto* l = findLane (c, k);
        return l != nullptr ? l->pts : std::vector<AutoPoint>();
    }

    std::vector<AutoLane> getLanes (Channel& c)
    {
        const juce::ScopedLock sl (lock);
        return c.lanes;
    }

    // creates the lane when it does not exist yet
    void setPoints (Channel& c, const LaneKey& k, std::vector<AutoPoint> pts, const juce::String& name = {})
    {
        pts.reserve (pts.size() + maxPoints);
        const juce::ScopedLock sl (lock);
        auto* l = findLane (c, k);
        if (l == nullptr)
        {
            c.lanes.emplace_back();
            l = &c.lanes.back();
            l->key = k;
        }
        if (name.isNotEmpty()) l->name = name;
        std::swap (l->pts, pts);
        l->writing = false;
    }

    void setActiveLane (Channel& c, const LaneKey& k)
    {
        const juce::ScopedLock sl (lock);
        c.active = k;
    }

    void setAutoMode (Channel& c, int mode)
    {
        const juce::ScopedLock sl (lock);
        c.autoMode = mode;
        if (mode >= autoTouch) // recording needs lanes to record into
            for (auto k : { LaneKey { 0, 0, 0 }, LaneKey { 1, 0, 0 } })
                if (findLane (c, k) == nullptr)
                {
                    c.lanes.emplace_back();
                    c.lanes.back().key = k;
                    c.lanes.back().name = k.kind == 0 ? "Volume" : "Pan";
                    c.lanes.back().pts.reserve (maxPoints);
                }
    }

    // --- inserts ---

    // created and prepared, not installed yet (see exchange)
    std::unique_ptr<Insert> makeInsert (juce::AudioPluginFormat& format, const juce::PluginDescription& d,
                                        juce::String& error, const juce::MemoryBlock* state = nullptr)
    {
        auto insert = std::make_unique<Insert>();
        if (d.pluginFormatName == "MixDesk") // built in
            insert->plugin = std::make_unique<ChannelEq>();
        else
            insert->plugin = format.createInstanceFromDescription (d, sampleRate, blockSize, error);
        if (insert->plugin == nullptr)
            return nullptr;

        prepareInsert (*insert);
        if (channelsFor (*insert->plugin) > maxPluginChannels)
        {
            error = "Too many plugin channels";
            return nullptr;
        }

        if (state != nullptr)
            insert->plugin->setStateInformation (state->getData(), (int) state->getSize());
        insert->watch();
        return insert;
    }

    // puts `other` in the slot and leaves the slot's old insert in `other`
    void swapInsert (Channel& c, int i, std::unique_ptr<Insert>& other)
    {
        {
            const juce::ScopedLock sl (lock);
            std::swap (c.inserts[i], other);
        }
        if (other != nullptr && other->window != nullptr)
            other->window->setVisible (false);
    }

    std::unique_ptr<Insert> exchange (Channel& c, int i, std::unique_ptr<Insert> next)
    {
        swapInsert (c, i, next);
        return next;
    }

    // the old plugin and its window die here, outside the audio lock
    void setInsert (Channel& c, int i, std::unique_ptr<Insert> insert) { swapInsert (c, i, insert); }

    void moveInsert (Channel& c, int from, int to)
    {
        const juce::ScopedLock sl (lock);
        auto* s = c.inserts;
        if (from < to) std::rotate (s + from, s + from + 1, s + to + 1);
        else           std::rotate (s + to, s + from, s + from + 1);
    }

    // removes every channel and resets the master and the tempo; destroy the views first
    void clear()
    {
        std::vector<std::unique_ptr<Channel>> dead;
        std::unique_ptr<Insert> deadInserts[Channel::numInserts];
        auto deadRuns = std::move (fxRuns); // destroyed after the lock is released
        fxRuns.clear();
        auto graveInserts = std::move (fxDead);
        {
            const juce::ScopedLock sl (lock);
            playing = false;
            recording = false;
            position = 0.0;
            playSamples = 0;
            bpm = 120.0;
            beats = 4;
            unit = 4;
            dead = std::move (tracks);
            for (auto& b : buses) dead.push_back (std::move (b));
            tracks.clear();
            buses.clear();
            order.clear();
            trackCount = busCount = 0;
            for (int i = 0; i < Channel::numInserts; ++i) std::swap (master.inserts[i], deadInserts[i]);
            master.gain = 1.0f;
            master.pan = 0.0f;
            master.mute = false;
            master.mono = false;
            master.invert = false;
        }
    }

    // --- transport ---

    void play()
    {
        const juce::ScopedLock sl (lock);
        if (! playing) { resetLanes(); playing = true; }
    }

    void stopOrRewind()
    {
        const juce::ScopedLock sl (lock);
        if (playing) { halt(); return; }
        locate (0.0);
    }

    void locate (double seconds)
    {
        const juce::ScopedLock sl (lock);
        playSamples = juce::jmax<juce::int64> (0, (juce::int64) std::llround (seconds * sampleRate));
        position = (double) playSamples / sampleRate;
    }

    // starts playback and writes every armed track to a new WAV file in `folder`
    bool startRecord (const juce::File& folder)
    {
        juce::WavAudioFormat wav;
        int count = 0;
        for (auto& c : tracks)
        {
            if (! c->armed) continue;

            folder.createDirectory();
            const auto file = folder.getNonexistentChildFile (juce::File::createLegalFileName (c->name), ".wav");
            std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
            if (stream == nullptr) continue;

            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 2, 24, {}, 0));
            if (writer == nullptr) continue;
            stream.release(); // the writer owns it now

            auto recorder = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), writerThread, 32768);
            const juce::ScopedLock sl (lock);
            c->recorder = std::move (recorder);
            c->recFile = file;
            c->recStart = position;
            ++count;
        }

        if (count == 0) return false;
        const juce::ScopedLock sl (lock);
        recording = true;
        play();
        return true;
    }

    // stops, closes the files and says what was recorded where
    std::vector<Take> endRecord()
    {
        std::vector<Take> takes;
        std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> dead;
        {
            const juce::ScopedLock sl (lock);
            recording = false;
            halt();
            for (auto& c : tracks)
                if (c->recorder != nullptr)
                {
                    takes.push_back ({ c.get(), c->recFile, c->recStart });
                    dead.push_back (std::move (c->recorder));
                }
        }
        dead.clear(); // flushes the files, outside the audio lock
        return takes;
    }

    double lengthSeconds() const
    {
        double longest = 0.0;
        for (auto& c : tracks)
            for (auto& clip : c->clips)
                longest = juce::jmax (longest, clip.end());
        return longest;
    }

    // --- preview: one stereo buffer played over the mix, outside the project (Reverse Reverb) ---

    void playPreview (std::shared_ptr<const juce::AudioBuffer<float>> audio, double rate)
    {
        std::shared_ptr<const juce::AudioBuffer<float>> old; // freed after the lock is released
        const juce::ScopedLock sl (lock);
        old = std::move (previewAudio);
        previewAudio = std::move (audio);
        previewRate = rate;
        previewPos = 0.0;
    }

    void stopPreview() { playPreview (nullptr, 44100.0); }

    // offline bounce: prepare() at the target rate first and keep the device callback detached
    void startOffline()
    {
        const juce::ScopedLock sl (lock);
        recording = false;
        inL = inR = nullptr;
        locate (0.0);
        resetLanes();
        for (auto* c : order) prepareDelays (*c);
        playing = true;
        for (int left = updateLatency(); left > 0; left -= blockSize) // drop the plug-ins' lead-in
            render (juce::jmin (left, blockSize));
    }

    // true if a plug-in editor changed something since the last call (message thread)
    bool takeEdited()
    {
        bool any = false;
        auto check = [&any] (Channel& c)
        {
            for (auto& i : c.inserts)
            {
                if (i == nullptr) continue;
                if (i->edited.exchange (false)) any = true;
                if (auto* eq = dynamic_cast<ChannelEq*> (i->plugin.get()); eq != nullptr && eq->changed.exchange (false))
                    any = true; // the built-in EQ has no parameters to listen to
            }
        };
        for (auto* c : order) check (*c);
        check (master);
        return any;
    }

    // name of a plug-in that crashed since the last call, or empty (message thread)
    juce::String takeCrashed()
    {
        auto check = [] (Channel& c) -> juce::String
        {
            for (auto& i : c.inserts)
                if (i != nullptr && i->crashed && ! i->reported)
                {
                    i->reported = true;
                    return c.name + ": " + i->plugin->getName();
                }
            return {};
        };
        for (auto* c : order)
            if (auto s = check (*c); s.isNotEmpty()) return s;
        for (auto& [id, r] : fxRuns)
            for (auto& i : r->slots)
                if (i != nullptr && i->crashed && ! i->reported)
                {
                    i->reported = true;
                    return "Event FX: " + i->plugin->getName();
                }
        return check (master);
    }

    void renderOffline (juce::AudioBuffer<float>& dest, int n)
    {
        const juce::ScopedLock sl (lock);
        render (n);
        for (int s = 0; s < 2; ++s) dest.copyFrom (s, 0, mix, s, 0, n);
    }

    void prepare (double newRate, int block)
    {
        const juce::ScopedLock sl (lock);
        sampleRate = newRate;
        blockSize = block;
        playSamples = (juce::int64) std::llround (position * newRate);
        fx.setSize (maxPluginChannels, block);
        mix.setSize (2, block);
        temp.setSize (2, block);
        delayed.setSize (2, block);
        postRest.setSize (2, block);
        postWet.setSize (2, block);
        midi.ensureSize (4096);
        for (auto* c : order) prepareChannel (*c);
        prepareChannel (master);
    }

    // n must not exceed the prepared block size
    void render (int n)
    {
        mix.clear();
        const auto s0 = playSamples;

        bool anySolo = false;
        for (auto* c : order)
        {
            c->input.clear();
            c->carry = c->solo;
            anySolo = anySolo || c->solo;
        }

        // order is tracks then buses, so signal only ever flows forward
        for (auto* c : order)
            if (c->carry)
            {
                if (c->output != nullptr) c->output->carry = true;
                for (auto& s : c->sends)
                    if (s.target != nullptr) s.target->carry = true;
            }

        for (auto it = order.rbegin(); it != order.rend(); ++it)
        {
            auto& c = **it;
            c.lead = c.solo || (c.output != nullptr && c.output->lead);
            for (auto& s : c.sends)
                c.lead = c.lead || (s.target != nullptr && s.target->lead);
        }

        updateLatency();

        for (auto* c : order)
        {
            automate (*c, s0);

            if (c->isBus)
            {
                for (int s = 0; s < 2; ++s) temp.copyFrom (s, 0, c->input, s, 0, n);
            }
            else
            {
                temp.clear();

                if (c->armed && inL != nullptr) // an armed track plays its input instead of its regions
                {
                    const float* l = c->inputSel == 1 ? inR : inL;
                    const float* r = c->inputSel == 2 ? inR : l;
                    if (l != nullptr) temp.copyFrom (0, 0, l, n);
                    if (r != nullptr) temp.copyFrom (1, 0, r, n);
                    if (recording && playing && c->recorder != nullptr)
                        c->recorder->write (temp.getArrayOfReadPointers(), n); // dry, before the inserts
                }
                else if (playing)
                    playClips (*c, n, s0);
            }

            if (c->mono)
            {
                temp.addFrom (0, 0, temp, 1, 0, n);
                temp.applyGain (0, 0, n, 0.5f);
                temp.copyFrom (1, 0, temp, 0, 0, n);
            }
            if (c->invert) temp.applyGain (0, n, -1.0f);

            process (*c, temp, n); // inserts keep running while stopped, so tails ring out

            const bool audible = anySolo ? c->solo || ((c->carry || c->lead) && ! c->mute) // solo overrides mute
                                         : ! c->mute.load();
            auto passes = [&] (const Channel* t) { return ! anySolo || c->carry || (t != nullptr && t->lead); };

            auto sendAll = [&] (bool pre)
            {
                for (auto& s : c->sends)
                    if (s.target != nullptr && s.pre == pre)
                    {
                        // a pre send is tapped before the Post-Strip wait, so it waits that long here
                        s.delay.run (temp, delayed, n, s.target->inLat - c->outLat + (pre ? postLatency (*c) : 0));
                        addRamp (delayed, s.target->input, n, s.last,
                                 passes (s.target) && (audible || ! pre) ? s.gain.load() : 0.0f);
                    }
            };

            sendAll (true);
            apply (*c, temp, n, audible);
            playPost (*c, n, s0, audible); // Event FX set to Post-Strip
            sendAll (false);
            c->delay.run (temp, delayed, n, (c->output != nullptr ? c->output->inLat : mixLat) - c->outLat);
            addRamp (delayed, c->output != nullptr ? c->output->input : mix, n, c->outLast,
                     passes (c->output) ? 1.0f : 0.0f);
        }

        if (playing)
        {
            playSamples += n;
            position = (double) playSamples / sampleRate;
        }

        process (master, mix, n);
        apply (master, mix, n, ! master.mute);
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* d) override
    {
        prepare (d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples());
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        const juce::ScopedNoDenormals noDenormals;
        for (int o = 0; o < numOut; ++o) juce::FloatVectorOperations::clear (out[o], n);

        // never sleeps on the lock: a short spin, then one silent block
        juce::ScopedTryLock sl (lock);
        for (int t = 0; ! sl.isLocked() && t < 2000; ++t)
        {
            juce::Thread::yield();
            sl.retryLock();
        }
        if (! sl.isLocked()) return;

        for (int done = 0; done < n && mix.getNumSamples() > 0;)
        {
            const int k = juce::jmin (n - done, mix.getNumSamples());
            inL = in != nullptr && numIn > 0 && in[0] != nullptr ? in[0] + done : nullptr;
            inR = in != nullptr && numIn > 1 && in[1] != nullptr ? in[1] + done : nullptr;

            const bool was = playing;
            const auto s0 = playSamples;
            render (k);
            if (was && metronome) click (k, s0 - latency); // the click is for monitoring only, never bounced
            mixPreview (done, k);

            if (numOut == 1)
                for (int s = 0; s < 2; ++s)
                    juce::FloatVectorOperations::addWithMultiply (out[0] + done, mix.getReadPointer (s), 0.5f, k);
            else
                for (int s = 0; s < juce::jmin (2, numOut); ++s)
                    juce::FloatVectorOperations::copy (out[s] + done, mix.getReadPointer (s), k);

            done += k;
        }
        inL = inR = nullptr;
    }

private:
    static constexpr int maxPluginChannels = 32;

    static int channelsFor (const juce::AudioProcessor& p)
    {
        return juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
    }

    void updateOrder()
    {
        order.clear();
        for (auto& c : tracks) order.push_back (c.get());
        for (auto& c : buses)  order.push_back (c.get());
    }

    void halt()
    {
        playing = false;
        resetLanes();
    }

    void resetLanes()
    {
        for (auto* c : order)
            for (auto& l : c->lanes)
                l.latched = l.writing = false;
    }

    void prepareChannel (Channel& c)
    {
        c.input.setSize (2, blockSize);
        for (auto& clip : c.clips)
            if (clip.run != nullptr) prepareRun (*clip.run);
        for (auto& i : c.inserts)
            if (i != nullptr) prepareInsert (*i);
        prepareDelays (c);
    }

    static void prepareDelays (Channel& c)
    {
        c.delay.prepare();
        c.postDelay.prepare();
        for (auto& s : c.sends) s.delay.prepare();
    }

    static int insertLatency (const Channel& c)
    {
        int total = 0;
        for (auto& i : c.inserts)
            if (i != nullptr && i->plugin != nullptr && ! i->bypass && ! i->crashed)
                total += i->plugin->getLatencySamples();
        return total + postLatency (c);
    }

    // signal only flows forward, so one pass gives every channel's arrival time; returns the total
    int updateLatency()
    {
        mixLat = 0;
        for (auto* c : order) c->inLat = 0;
        for (auto* c : order)
        {
            c->outLat = c->inLat + insertLatency (*c);
            auto& to = c->output != nullptr ? c->output->inLat : mixLat;
            to = juce::jmax (to, c->outLat);
            for (auto& s : c->sends)
                if (s.target != nullptr) s.target->inLat = juce::jmax (s.target->inLat, c->outLat);
        }
        latency = mixLat + insertLatency (master);
        return latency;
    }

    void prepareInsert (Insert& i)
    {
        auto& p = *i.plugin;
        p.releaseResources();

        auto layout = p.getBusesLayout(); // ask for stereo main buses; keep the plugin's own if refused
        if (! layout.inputBuses.isEmpty())  layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        if (! layout.outputBuses.isEmpty()) layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        p.setBusesLayout (layout);

        p.setRateAndBufferSizeDetails (sampleRate, blockSize);
        p.prepareToPlay (sampleRate, blockSize);
    }

    // adds temp to dest with a click-free gain change
    static void addRamp (const juce::AudioBuffer<float>& src, juce::AudioBuffer<float>& dest, int n, float& last, float g)
    {
        for (int s = 0; s < 2; ++s)
            dest.addFromWithRamp (s, 0, src.getReadPointer (s), n, last, g);
        last = g;
    }

    // overlapping regions add; fades and crossfades are applied by mixClip
    void playClips (const Channel& c, int n, juce::int64 s0)
    {
        for (auto& clip : c.clips)
        {
            if (clip.run == nullptr || clip.run->post) mixClip (clip, temp.getArrayOfWritePointers(), n, s0, sampleRate);
            else playPre (clip, n, s0); // Pre-Strip: through its own chain first, then into the channel
        }
    }

    // --- Event FX, audio side ---

    // the slowest Post-Strip chain on a channel: the rest of the channel waits that long, so everything stays in time
    static int postLatency (const Channel& c)
    {
        int lat = 0;
        for (auto& clip : c.clips)
            if (clip.run != nullptr && clip.run->post) lat = juce::jmax (lat, clip.run->latency());
        return lat;
    }

    void prepareRun (EventRuntime& r)
    {
        r.buf.setSize (2, blockSize);
        r.trim.prepare();
        for (auto& s : r.slots)
            if (s != nullptr) prepareInsert (*s);
        r.rate = sampleRate;
        r.block = blockSize;
        r.expect = -1;
    }

    // every region with a chain gets its own live chain: kept when it is its own and current, otherwise built from the setup
    void resolveFx (std::vector<Clip>& clips)
    {
        for (auto& c : clips)
        {
            const auto it = fxRuns.find (c.id);
            if (it == fxRuns.end())
            {
                if (c.run != nullptr) c.fx = snapshotFx (*c.run); // a copy or a split: starts as its source is now
                c.run = buildRun (c.id, c.fx);
                if (c.run != nullptr) fxRuns[c.id] = c.run;
                continue;
            }
            c.run = it->second; // FX changes have no undo, so an old region list must not bring back old settings
            c.fx = c.run->setup;
            if (c.run->rate != sampleRate || c.run->block != blockSize) prepareRun (*c.run);
        }
    }

    // whether a chain has to run in this block: while its input lasts, then for its tail (the plug-ins' own tail time,
    // and after that until the output has been quiet for half a second; 30 s at most)
    bool eventStep (EventRuntime& r, juce::int64 s0, int n, juce::int64 inStart, juce::int64 inEnd)
    {
        const bool contiguous = r.expect == s0;
        if (s0 + n > inStart && s0 < inEnd)
        {
            if (! contiguous) r.restart(); // entered from outside: no old tail
            r.quiet = 0;
            return true;
        }
        if (! contiguous || s0 < inEnd) return false; // before the region, or the playhead jumped

        const auto since = s0 - inEnd;
        const auto tail = (juce::int64) (r.tailSeconds() * sampleRate);
        return since < (juce::int64) (30.0 * sampleRate) && (since < tail || r.quiet < (juce::int64) (0.5 * sampleRate));
    }

    static void eventDone (EventRuntime& r, const juce::AudioBuffer<float>& out, juce::int64 s0, int n, juce::int64 inEnd)
    {
        r.expect = s0 + n;
        if (s0 >= inEnd)
            r.quiet = juce::jmax (out.getMagnitude (0, 0, n), out.getMagnitude (1, 0, n)) < 1.0e-4f ? r.quiet + n : 0;
    }

    // Pre-Strip: the region alone goes through its chain and is added to the channel before the inserts. the audio is read
    // `lat` samples ahead, so what comes out of the chain lands exactly where the region is
    void playPre (const Clip& clip, int n, juce::int64 s0)
    {
        if (clip.mute) return;
        auto& r = *clip.run;
        const int lat = r.latency();
        const auto startS = (juce::int64) std::floor (clip.start * sampleRate) - lat,
                   endS = (juce::int64) std::ceil (clip.end() * sampleRate) - lat;
        const bool fresh = r.expect != s0;
        if (! eventStep (r, s0, n, startS, endS) || r.buf.getNumSamples() < n) return;

        if (fresh) // fill the plug-ins' latency first, or a region at the playhead would lose its start
            for (int done = 0; done < lat; done += n)
            {
                const int k = juce::jmin (n, lat - done);
                r.buf.clear();
                mixClip (clip, r.buf.getArrayOfWritePointers(), k, s0 + done, sampleRate);
                processChain (r.slots, EventRuntime::numSlots, r.buf, k);
            }

        r.buf.clear();
        mixClip (clip, r.buf.getArrayOfWritePointers(), n, s0 + lat, sampleRate);
        processChain (r.slots, EventRuntime::numSlots, r.buf, n);
        for (int ch = 0; ch < 2; ++ch) temp.addFrom (ch, 0, r.buf, ch, 0, n);
        eventDone (r, r.buf, s0, n, endS);
    }

    // Post-Strip: while the region lasts, the channel's signal after inserts and fader goes through the chain; outside it
    // nothing is touched. the tail is added on top. regions that overlap each other are all processed from the same signal
    void playPost (Channel& c, int n, juce::int64 s0, bool audible)
    {
        bool has = false;
        for (auto& clip : c.clips) has = has || (clip.run != nullptr && clip.run->post);
        if (! has) return;

        const int lat = postLatency (c);
        for (int ch = 0; ch < 2; ++ch) postRest.copyFrom (ch, 0, temp, ch, 0, n);
        postWet.clear (0, n);

        bool any = false;
        if (playing)
            for (auto& clip : c.clips)
            {
                if (clip.run == nullptr || ! clip.run->post || clip.mute) continue;
                auto& r = *clip.run;
                const auto startS = (juce::int64) std::floor (clip.start * sampleRate),
                           endS = (juce::int64) std::ceil (clip.end() * sampleRate);
                if (! eventStep (r, s0, n, startS, endS) || r.buf.getNumSamples() < n) continue;

                r.buf.clear();
                const int from = (int) juce::jmax<juce::int64> (0, startS - s0), to = (int) juce::jmin<juce::int64> (n, endS - s0);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = from; i < to; ++i)
                    {
                        r.buf.setSample (ch, i, temp.getSample (ch, i));
                        postRest.setSample (ch, i, 0.0f);
                    }

                processChain (r.slots, EventRuntime::numSlots, r.buf, n);
                r.trim.run (r.buf, delayed, n, juce::jmax (0, lat - r.latency()));
                eventDone (r, r.buf, s0, n, endS);
                if (audible)
                    for (int ch = 0; ch < 2; ++ch) postWet.addFrom (ch, 0, delayed, ch, 0, n);
                any = true;
            }

        if (lat > 0) c.postDelay.run (postRest, temp, n, lat);
        else for (int ch = 0; ch < 2; ++ch) temp.copyFrom (ch, 0, postRest, ch, 0, n);
        if (any)
            for (int ch = 0; ch < 2; ++ch) temp.addFrom (ch, 0, postWet, ch, 0, n);
    }

    void click (int n, juce::int64 s0)
    {
        const double beatLen = beatSeconds() * sampleRate;
        const int length = (int) (0.04 * sampleRate);
        for (int i = 0; i < n; ++i)
        {
            const double s = (double) (s0 + i);
            const auto now = (juce::int64) std::floor (s / beatLen);
            if (now != (juce::int64) std::floor ((s - 1.0) / beatLen))
            {
                clickAge = 0;
                clickFreq = now % beats == 0 ? 1600.0 : 1000.0; // accent on the first beat of the bar
            }

            if (clickAge < length)
            {
                const float v = 0.35f * (float) (std::sin (juce::MathConstants<double>::twoPi * clickFreq * clickAge / sampleRate)
                                                 * std::exp (-clickAge / (0.008 * sampleRate)));
                mix.addSample (0, i, v);
                mix.addSample (1, i, v);
                ++clickAge;
            }
        }
    }

    // --- automation, audio thread ---

    juce::AudioProcessorParameter* pluginParam (Channel& c, const LaneKey& k)
    {
        if (k.slot < 0 || k.slot >= Channel::numInserts) return nullptr;
        auto& slot = c.inserts[k.slot];
        if (slot == nullptr || slot->plugin == nullptr) return nullptr;
        auto& params = slot->plugin->getParameters();
        return k.param >= 0 && k.param < params.size() ? params[k.param] : nullptr;
    }

    bool isTouched (Channel& c, const LaneKey& k)
    {
        if (k.kind == 0) return c.touchGain;
        if (k.kind == 1) return c.touchPan;
        auto& slot = c.inserts[k.slot];
        return slot != nullptr && k.param < slot->numTouched && slot->touched[(size_t) k.param];
    }

    // writes only into reserved room, so the audio thread never allocates
    void writePoint (AutoLane& l, double t, float v)
    {
        float lo, hi;
        laneRange (l.key, lo, hi);
        auto& p = l.pts;

        // Write replaces what was there, from where this pass started up to now
        const double from = l.writing ? l.prevT : t - 1.0e-6;
        p.erase (std::remove_if (p.begin(), p.end(), [from, t] (const AutoPoint& q) { return q.t > from && q.t <= t; }), p.end());
        if (p.capacity() - p.size() < 2) return; // lane full

        auto put = [&p] (double at, float value)
        {
            auto it = std::lower_bound (p.begin(), p.end(), at, [] (const AutoPoint& q, double x) { return q.t < x; });
            p.insert (it, AutoPoint { at, value });
        };

        if (! l.writing)
        {
            put (t, v);
            l.lastV = v;
            l.lastPointT = t;
        }
        else if (std::abs (v - l.lastV) > (hi - lo) * 0.002f) // only changes make points
        {
            if (l.lastPointT < l.prevT - 1.0e-9) put (l.prevT, l.lastV); // hold the old value until the change
            put (t, v);
            l.lastV = v;
            l.lastPointT = t;
        }

        l.writing = true;
        l.prevT = t;
        autoChanged = true;
    }

    void automate (Channel& c, juce::int64 s0)
    {
        const int mode = c.autoMode;
        if (mode == autoOff || ! playing || c.lanes.empty()) return;
        const double t = (double) s0 / sampleRate;

        for (auto& lane : c.lanes)
        {
            auto* param = lane.key.kind == 2 ? pluginParam (c, lane.key) : nullptr;
            if (lane.key.kind == 2 && param == nullptr) continue;

            const bool touched = isTouched (c, lane.key);
            if (touched && mode == autoLatch) lane.latched = true;
            const bool write = (mode == autoWrite && lane.key == c.active)
                            || (mode == autoTouch && touched) || (mode == autoLatch && lane.latched);

            if (write)
            {
                const float live = lane.key.kind == 0 ? juce::Decibels::gainToDecibels (c.gain.load(), -60.0f)
                                 : lane.key.kind == 1 ? c.pan.load() : param->getValue();
                writePoint (lane, t, live);
            }
            else
            {
                lane.writing = false;
                float v;
                if (! valueAt (lane.pts, t, v)) continue;
                if (lane.key.kind == 0) c.gain = juce::Decibels::decibelsToGain (v, -60.0f);
                else if (lane.key.kind == 1) c.pan = v;
                else param->setValue (v);
            }
        }
    }

    void process (Channel& c, juce::AudioBuffer<float>& b, int n) { processChain (c.inserts, Channel::numInserts, b, n); }

    // inserts in order; the dry signal goes on past one that crashed or is busy
    void processChain (std::unique_ptr<Insert>* slots, int count, juce::AudioBuffer<float>& b, int n)
    {
        for (int k = 0; k < count; ++k)
        {
            auto& i = slots[k];
            if (i == nullptr || i->plugin == nullptr || i->bypass || i->crashed)
                continue;

            auto& p = *i->plugin;
            const juce::ScopedTryLock sl (p.getCallbackLock());
            if (! sl.isLocked() || p.isSuspended())
                continue;

            fx.setSize (channelsFor (p), n, false, false, true); // no reallocation
            fx.clear();
            for (int s = 0; s < 2; ++s) fx.copyFrom (s, 0, b, s, 0, n);

            const bool ran = processGuarded (p, fx, midi);
            midi.clear();
            if (! ran || ! std::isfinite (fx.getRMSLevel (0, 0, n)))
            {
                i->crashed = true;
                i->bypass = true;
                continue; // the dry signal goes on
            }

            b.copyFrom (0, 0, fx, 0, 0, n);
            b.copyFrom (1, 0, fx, p.getTotalNumOutputChannels() > 1 ? 1 : 0, 0, n);
        }
    }

    static void apply (Channel& c, juce::AudioBuffer<float>& b, int n, bool audible)
    {
        const float pan = c.pan;
        for (int s = 0; s < 2; ++s)
        {
            const float g = audible ? c.gain * juce::jmin (1.0f, s == 0 ? 1.0f - pan : 1.0f + pan) : 0.0f;
            b.applyGainRamp (s, 0, n, c.last[s], g);
            c.last[s] = g;
            c.peak[s] = juce::jmax (c.peak[s].load(), b.getMagnitude (s, 0, n));
        }
    }

    juce::AudioFormatManager formats;
    std::map<juce::String, std::weak_ptr<const Source>> sources;
    std::vector<Channel*> order;
    juce::AudioBuffer<float> temp, fx, delayed, postRest, postWet;
    int mixLat = 0;
    juce::MidiBuffer midi;
    int blockSize = 512, trackCount = 0, busCount = 0, clipCounter = 0;
    juce::CriticalSection lock;
    double sampleRate = 44100.0;
    juce::int64 playSamples = 0;
    const float *inL = nullptr, *inR = nullptr; // device input for the block being rendered
    // adds the preview buffer into mix[0..n); the lock is held by the caller
    void mixPreview (int, int n)
    {
        if (previewAudio == nullptr) return;
        const auto& b = *previewAudio;
        const int len = b.getNumSamples();
        const double step = previewRate / sampleRate;
        for (int i = 0; i < n && previewPos < (double) (len - 1); ++i, previewPos += step)
        {
            const int a = (int) previewPos;
            const float f = (float) (previewPos - a);
            for (int ch = 0; ch < 2; ++ch)
                mix.addSample (ch, i, b.getSample (ch, a) + f * (b.getSample (ch, a + 1) - b.getSample (ch, a)));
        }
    }

    std::shared_ptr<const juce::AudioBuffer<float>> previewAudio;
    double previewRate = 44100.0, previewPos = 0.0;
    int clickAge = 1 << 30;
    double clickFreq = 1000.0;
};

inline bool engineSelfTest()
{
    Engine e;
    e.prepare (44100.0, 512);
    auto& a = *e.tracks[0];
    auto& b = *e.tracks[1];

    for (int i = 0; i < 2; ++i)
    {
        auto src = std::make_shared<Source>();
        src->audio.setSize (2, 44100);
        for (int s = 0; s < 2; ++s)
            juce::FloatVectorOperations::fill (src->audio.getWritePointer (s), i == 0 ? 0.5f : 0.25f, 44100);
        e.setClips (*e.tracks[(size_t) i], { e.makeClip (src, 0.0) });
    }
    e.playing = true;

    auto level = [&e] (int side) { e.render (512); e.render (512); return e.mix.getSample (side, 256); };
    auto is = [] (float x, float y) { return std::abs (x - y) < 0.001f; };

    bool ok = is (level (0), 0.75f);
    b.mute = true;  ok = ok && is (level (0), 0.5f);
    b.solo = true;  ok = ok && is (level (0), 0.25f);
    b.pan = 1.0f;   ok = ok && is (level (0), 0.0f) && is (level (1), 0.25f);
    b.mute = false; b.solo = false; b.pan = 0.0f;

    auto& bus = e.add (true);
    e.route (a.output, &bus);
    bus.gain = 0.5f;                                ok = ok && is (level (0), 0.5f);
    e.route (b.sends[0].target, &bus);
    b.sends[0].gain = 1.0f;                         ok = ok && is (level (0), 0.625f);
    bus.solo = true;                                ok = ok && is (level (0), 0.375f);
    bus.solo = false; b.invert = true;              ok = ok && is (level (0), -0.125f);
    b.invert = false; b.gain = 0.0f;
    b.sends[0].pre = true;                          ok = ok && is (level (0), 0.375f);
    e.remove (bus);                                 ok = ok && is (level (0), 0.5f);

    for (auto& slot : a.inserts) slot = std::make_unique<Insert>();
    auto* first = a.inserts[0].get();
    e.moveInsert (a, 0, 2);
    ok = ok && a.inserts[2].get() == first;
    e.moveInsert (a, 2, 0);
    ok = ok && a.inserts[0].get() == first;

    auto out = e.exchange (a, 0, nullptr);
    ok = ok && out.get() == first && a.inserts[0] == nullptr;
    e.swapInsert (a, 0, out);
    ok = ok && a.inserts[0].get() == first && out == nullptr;

    juce::AudioBuffer<float> off (2, 512);
    e.startOffline();
    e.renderOffline (off, 512);
    ok = ok && is (off.getSample (0, 256), 0.5f) && std::abs (e.lengthSeconds() - 1.0) < 0.001;

    auto clips = e.getClips (a);
    const bool split = splitClip (clips, clips[0].id, 0.25, 99);
    ok = ok && split && clips.size() == 2 && std::abs (clips[0].length - 0.25) < 1.0e-9
            && std::abs (clips[1].offset - 0.25) < 1.0e-9 && std::abs (clips[1].length - 0.75) < 1.0e-9
            && clips[1].id == 99;

    e.setPoints (a, LaneKey(), { { 0.0, -6.0f }, { 100.0, -6.0f } }); // volume lane
    a.autoMode = autoRead;
    ok = ok && is (level (0), 0.5f * 0.50119f);

    Delay d;
    d.prepare();
    juce::AudioBuffer<float> impulse (2, 8), late (2, 8);
    impulse.clear();
    impulse.setSample (0, 0, 1.0f);
    d.run (impulse, late, 8, 3);
    ok = ok && late.getSample (0, 3) == 1.0f && late.getSample (0, 0) == 0.0f;

    e.clear();
    return ok && e.tracks.empty() && e.buses.empty();
}
