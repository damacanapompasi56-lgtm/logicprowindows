#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <map>
#include <set>
#include "AudioIo.h"
#include "Eq.h"
#include "Clips.h"
#include "Midi.h"
#include "Sandbox.h"
#include "Melodyne.h"

struct Insert : juce::AudioProcessorParameter::Listener
{
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<juce::Component> window; // declared after plugin: destroyed first
    std::atomic<bool> bypass { false }, crashed { false };
    std::atomic<bool> leaving { false }; // about to be taken out: fades to dry first, then the engine swaps it
    float wet = 0.0f; // audio thread: 0 = dry, 1 = processed; follows bypass in 20 ms ramps, so switching never clicks
    bool reported = false; // message thread: the crash warning was shown
    std::atomic<bool> edited { false }; // a parameter changed in the plug-in's editor
    sandbox::Plugin* sandbox = nullptr; // set when the plug-in runs in its own process (protected mode)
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

// one live Event FX chain: its plug-ins (no limit) and its own playback state
struct EventChain
{
    EventChain() { slots.reserve (32); failed.reserve (32); }

    std::vector<std::unique_ptr<Insert>> slots; // changed only under the engine lock
    std::vector<char> failed;                   // the setup has a plug-in here that could not be loaded (message thread)
    std::atomic<bool> off { false };            // the whole chain bypassed (every plug-in fades to dry)
    juce::AudioBuffer<float> buf;
    Delay trim;                                 // post: lines this chain up with the slowest one on the channel
    juce::int64 expect = -1, quiet = 0;         // audio thread: the next block it expects, silent samples since the end

    // has a plug-in: the region's sound is routed through it (also while off, so switching never jumps)
    bool active() const
    {
        for (auto& s : slots) if (s != nullptr && s->plugin != nullptr) return true;
        return false;
    }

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

// the live Event FX of one region: two chains (0 = before the channel strip, 1 = after it). the region keeps the plain
// data (EventSetup); the audio thread only works with this
struct EventRuntime
{
    int id = 0;                              // the region it belongs to
    std::shared_ptr<const EventSetup> setup; // what was last saved into the region; message thread
    EventChain chain[2];
    std::unique_ptr<juce::Component> window; // the Event FX window; declared after the chains: destroyed first
    bool stale = false;                      // a slot was changed: save into the region again; message thread
    double rate = 0.0;
    int block = 0;

    double tailSeconds() const { return juce::jmax (chain[0].tailSeconds(), chain[1].tailSeconds()); }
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

// the insert at i, or nullptr (the list has no fixed length; gaps are allowed, as in Logic)
template <typename List> inline auto* slotAt (List& list, int i)
{
    return i >= 0 && i < (int) list.size() ? list[(size_t) i].get() : nullptr;
}

// how many slots are in use: the last filled one + 1
template <typename List> inline int slotsUsed (const List& list)
{
    for (int i = (int) list.size(); --i >= 0;)
        if (list[(size_t) i] != nullptr) return i + 1;
    return 0;
}

// what a channel is. audio and instrument channels are tracks (they have regions); aux and bus channels receive
// sends and outputs (an aux usually holds a shared effect, a bus a submix); the master is the engine's own
enum class ChannelKind { audio, instrument, aux, bus, master };

inline const char* kindName (ChannelKind k)
{
    switch (k)
    {
        case ChannelKind::instrument: return "Inst";
        case ChannelKind::aux:        return "Aux";
        case ChannelKind::bus:        return "Bus";
        case ChannelKind::master:     return "Master";
        case ChannelKind::audio:      break;
    }
    return "Audio";
}

inline juce::Colour kindColour (ChannelKind k) // the default colour of a new channel
{
    switch (k)
    {
        case ChannelKind::instrument: return juce::Colour (0xff3fae4a);
        case ChannelKind::aux:        return juce::Colour (0xffd0b32c);
        case ChannelKind::bus:        return juce::Colour (0xffc2408f);
        case ChannelKind::master:     return juce::Colour (0xff8a5cd6);
        case ChannelKind::audio:      break;
    }
    return juce::Colour (0xff3d7fd0);
}

struct Channel // a track, a bus (aux) or the master
{
    Channel() { inserts.reserve (64); sends.reserve (32); } // room to grow without the lists moving

    juce::String name;
    juce::Colour colour { 0xff2ec4a6 };
    bool isBus = false;               // aux and bus: in Engine::buses, receives sends and outputs
    ChannelKind kind = ChannelKind::audio;
    int height = 76;                  // track height in the Tracks area (px); saved with the project
    Channel* output = nullptr; // nullptr = master
    std::vector<std::unique_ptr<Send>> sends; // no limit; a send is never removed (No Send = no target), so undo steps
                                              // can keep pointing at it

    std::vector<std::unique_ptr<Insert>> inserts; // no limit; changed only under the engine lock
    juce::AudioBuffer<float> input; // what is routed into a bus
    std::vector<Clip> clips;
    std::vector<AutoLane> lanes;
    LaneKey active; // the lane that Write mode records

    std::unique_ptr<Insert> instrument; // instrument channels: the VST3 instrument or the Drum Rack
    std::atomic<int> midiChannel { 1 }; // 1..16: the channel its notes go out on
    juce::int64 midiExpect = -1;        // audio thread: where the next block should start; else all notes off first
    bool midiWasPlaying = false;

    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> recorder; // set while recording
    juce::File recFile;
    double recStart = 0.0;

    std::atomic<float> gain { 1.0f }, pan { 0.0f }, peak[2] { 0.0f, 0.0f };
    std::atomic<bool> mute { false }, solo { false }, mono { false }, invert { false }, armed { false }, monitor { false },
        touchGain { false }, touchPan { false };
    std::atomic<bool> fxBypass { false }; // every insert of this channel bypassed at once (each keeps its own switch)
    std::atomic<int> autoMode { 0 }, inputSel { 0 }; // input: 0 = in 1, 1 = in 2, 2 = in 1+2
    int group = 0; // fader group, 0 = none; message thread only
    float last[2] {}, outLast = 0.0f;
    bool carry = false, lead = false; // solo path, audio thread only
    Delay delay; // on the way to the output
    Delay postDelay; // the channel's own signal waits here while a Post-Strip Event FX chain has latency
    int inLat = 0, outLat = 0;
};

struct Take { Channel* channel; juce::File file; double start; };

struct Marker { double t = 0.0; juce::String name; }; // a named spot on the timeline (ruler flag)

class Engine : public juce::AudioIODeviceCallback
{
public:
    juce::TimeSliceThread writerThread { "Audio writer" }; // before the channels: their recorders use it
    std::vector<std::unique_ptr<Channel>> tracks, buses;
    Channel master;
    juce::AudioBuffer<float> mix;
    std::atomic<bool> playing { false }, recording { false }, metronome { false }, autoChanged { false };
    std::atomic<double> position { 0.0 }, bpm { 120.0 };
    // Cycle (Logic): while on, playback from inside [cycleStart, cycleEnd) jumps back to its start (not while recording)
    std::atomic<bool> cycle { false };
    std::atomic<double> cycleStart { 0.0 }, cycleEnd { 0.0 };
    bool cycleValid() const { return cycleEnd.load() - cycleStart.load() > 0.05; }
    std::atomic<int> beats { 4 }, unit { 4 }, latency { 0 }; // latency: plug-ins, in samples
    // "Hepsini bypass" (Studio One's global bypass): every insert and Event FX of the project goes dry, click-free; the
    // inserts' own switches stay as they are, so switching it off brings back exactly what was on
    std::atomic<bool> bypassAll { false };
    static constexpr size_t maxPoints = 20000; // room reserved per automation lane
    std::vector<Marker> markers;               // message thread only, sorted by time

    Engine()
    {
        formats.registerBasicFormats();
        writerThread.startThread();
        liveMidi.reset (44100.0); // the MIDI input may deliver before the device starts
        uiMidi.reset (44100.0);
        master.name = "Master";
        master.kind = ChannelKind::master;
        master.colour = kindColour (ChannelKind::master);
    }

    double beatSeconds() const { return 60.0 / bpm * 4.0 / unit; }

    Channel& add (bool bus) { return add (bus ? ChannelKind::bus : ChannelKind::audio); }

    // a new channel named after its kind ("Audio 3", "Aux 1" ...); after: put it right behind that channel
    Channel& add (ChannelKind kind, const Channel* after = nullptr)
    {
        auto c = std::make_unique<Channel>();
        c->kind = kind;
        c->isBus = kind == ChannelKind::aux || kind == ChannelKind::bus;
        c->name = juce::String (kindName (kind)) + " " + juce::String (nextNumber (kind));
        c->colour = kindColour (kind);
        auto& ref = *c;
        prepareChannel (ref); // allocates, so before the lock: the audio thread cannot see it yet

        const juce::ScopedLock sl (lock);
        auto& list = c->isBus ? buses : tracks;
        auto at = list.end();
        for (auto it = list.begin(); it != list.end(); ++it)
            if (it->get() == after) { at = std::next (it); break; }
        list.insert (at, std::move (c));
        updateOrder();
        return ref;
    }

    // the lowest number not used by a channel of this kind named "<Kind> <n>"
    int nextNumber (ChannelKind kind) const
    {
        std::set<int> used;
        const auto prefix = juce::String (kindName (kind)) + " ";
        for (auto* list : { &tracks, &buses })
            for (auto& c : *list)
                if (c->kind == kind && c->name.startsWith (prefix))
                    used.insert (c->name.fromFirstOccurrenceOf (prefix, false, false).getIntValue());
        int n = 1;
        while (used.count (n) > 0) ++n;
        return n;
    }

    void remove (Channel& c)
    {
        flushSwaps (&c);
        if (liveTarget == &c) liveTarget = nullptr;
        std::unique_ptr<Channel> dead; // destroyed after the lock is released
        {
            const juce::ScopedLock sl (lock);
            for (auto* other : order)
            {
                if (other->output == &c) other->output = nullptr;
                for (auto& s : other->sends)
                    if (s->target == &c) s->target = nullptr;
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

    // the send at i, made (with its delay line, outside the lock) if the channel has fewer
    Send& ensureSend (Channel& c, int i)
    {
        while ((int) c.sends.size() <= i)
        {
            auto s = std::make_unique<Send>();
            s->delay.prepare();
            const juce::ScopedLock sl (lock);
            c.sends.push_back (std::move (s));
        }
        return *c.sends[(size_t) i];
    }

    // sends in use: the last one with a target + 1
    static int sendsUsed (const Channel& c)
    {
        for (int i = (int) c.sends.size(); --i >= 0;)
            if (c.sends[(size_t) i]->target != nullptr) return i + 1;
        return 0;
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
                                : documentsFolder().getChildFile ("Audio");
        folder.createDirectory();
        const auto file = folder.getNonexistentChildFile (juce::File::createLegalFileName (name), ".wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
            if (stream == nullptr) return nullptr;
            std::unique_ptr<juce::AudioFormatWriter> writer (writerFor (wav, stream.get(), rate, 2, 32, 0));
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

    // Melodyne ARA sessions kept alive for real-time playback; by region id
    std::map<int, std::shared_ptr<melodyne::Session>> melodyneSessions;
    // Melodyne plug-in states saved with the project; by region id
    std::map<int, juce::MemoryBlock> melodyneSavedStates;

    // the live chains of a region, built from its setup (message thread); nullptr without a plug-in format
    std::shared_ptr<EventRuntime> buildRun (int id, std::shared_ptr<const EventSetup> setup)
    {
        if (vstFormat == nullptr || setup == nullptr) return nullptr;

        auto r = std::make_shared<EventRuntime>();
        r->id = id;
        r->setup = setup;
        for (int k = 0; k < 2; ++k)
        {
            auto& ch = r->chain[k];
            ch.off = setup->off[k];
            for (auto& slot : setup->chain[k])
            {
                std::unique_ptr<Insert> insert;
                bool failed = false;
                if (slot.desc.name.isNotEmpty())
                {
                    juce::String error;
                    insert = makeInsert (*vstFormat, slot.desc, error, slot.state.getSize() > 0 ? &slot.state : nullptr);
                    if (insert == nullptr)
                    {
                        failed = true;
                        fxProblems.add ("Event FX: " + slot.desc.name + ": " + error);
                    }
                    else insert->bypass = slot.bypass;
                }
                ch.slots.push_back (std::move (insert));
                ch.failed.push_back (failed ? 1 : 0);
            }
        }
        prepareRun (*r);
        return r;
    }

    // the chains as plain data, with the plug-ins' states as they are now
    std::shared_ptr<const EventSetup> snapshotFx (const EventRuntime& r) const
    {
        auto s = std::make_shared<EventSetup>();
        for (int k = 0; k < 2; ++k)
        {
            const auto& ch = r.chain[k];
            s->off[k] = ch.off;
            for (size_t i = 0; i < ch.slots.size(); ++i)
            {
                EventSetup::Slot slot;
                if (auto& in = ch.slots[i]; in != nullptr && in->plugin != nullptr)
                {
                    slot.desc = in->plugin->getPluginDescription();
                    in->plugin->getStateInformation (slot.state);
                    slot.bypass = in->bypass;
                }
                else if (i < ch.failed.size() && ch.failed[i] != 0 && r.setup != nullptr && i < r.setup->chain[k].size())
                    slot = r.setup->chain[k][i]; // not loaded now: keep what the project had
                s->chain[k].push_back (slot);
            }
            while (! s->chain[k].empty() && s->chain[k].back().desc.name.isEmpty()) s->chain[k].pop_back();
        }
        return s;
    }

    // puts a plug-in (or nothing) in slot i of chain k (the chain grows when needed); the old one is kept alive because
    // undo steps of its window point at it
    void fxExchange (EventRuntime& r, int k, int i, std::unique_ptr<Insert> next)
    {
        auto& ch = r.chain[k];
        {
            const juce::ScopedLock sl (lock);
            if (i >= (int) ch.slots.size()) { ch.slots.resize ((size_t) i + 1); ch.failed.resize ((size_t) i + 1, 0); }
            std::swap (ch.slots[(size_t) i], next);
            ch.failed[(size_t) i] = 0;
            r.stale = true;
        }
        if (next != nullptr)
        {
            if (next->window != nullptr) next->window->setVisible (false);
            fxDead.push_back (std::move (next));
        }
    }

    void fxMove (EventRuntime& r, int k, int from, int to)
    {
        auto& ch = r.chain[k];
        if (from == to || from < 0 || to < 0) return;
        auto rotate = [from, to] (auto& v)
        {
            const auto b = v.begin();
            if (from < to) std::rotate (b + from, b + from + 1, b + to + 1);
            else           std::rotate (b + to, b + from, b + from + 1);
        };
        auto moved = std::make_shared<EventSetup> (*r.setup); // slots that failed to load move too
        const int n = juce::jmax (from, to) + 1;
        if ((int) moved->chain[k].size() < n) moved->chain[k].resize ((size_t) n);

        const juce::ScopedLock sl (lock);
        if ((int) ch.slots.size() < n) { ch.slots.resize ((size_t) n); ch.failed.resize ((size_t) n, 0); }
        rotate (moved->chain[k]);
        rotate (ch.slots);
        rotate (ch.failed);
        r.setup = moved;
        r.stale = true;
    }

    void fxSetOff (EventRuntime& r, int k, bool off)
    {
        r.chain[k].off = off;
        r.stale = true;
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
            bool dirty = r->stale;
            for (int k = 0; k < 2; ++k)
            {
                dirty = dirty || r->setup->off[k] != r->chain[k].off.load();
                for (size_t i = 0; i < r->chain[k].slots.size(); ++i)
                    if (auto& s = r->chain[k].slots[i]; s != nullptr)
                    {
                        dirty = s->edited.exchange (false) || dirty;
                        dirty = dirty || i >= r->setup->chain[k].size() || s->bypass.load() != r->setup->chain[k][i].bypass;
                    }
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

    // keep a Melodyne session alive for real-time playback; called from the message thread when the region is opened in Melodyne
    void registerMelodyne (int clipId, std::shared_ptr<melodyne::Session> session)
    {
        const juce::ScopedLock sl (lock);
        melodyneSessions[clipId] = std::move (session);
    }

    // stop using a Melodyne session for playback; the session is destroyed when the last shared_ptr goes away
    void unregisterMelodyne (int clipId)
    {
        const juce::ScopedLock sl (lock);
        melodyneSessions.erase (clipId);
        melodyneSavedStates.erase (clipId);
    }

    // save the Melodyne plug-in state (ARA edits) so it persists with the project; called from the message thread
    void saveMelodyneState (int clipId)
    {
        auto it = melodyneSessions.find (clipId);
        if (it == melodyneSessions.end() || ! it->second->isReady()) return;
        const auto state = it->second->getState();
        const auto archive = it->second->getArchive();
        const juce::ScopedLock sl (lock);
        melodyneSavedStates[clipId] = state;
        for (auto& c : tracks)
            for (auto& clip : c->clips)
                if (clip.id == clipId) { clip.melodyneState = state; clip.melodyneArchive = archive; break; }
    }

    // persist the ARA archive on the clip so it is saved with the project; called from the message thread
    void setClipMelodyneArchive (int clipId, const juce::MemoryBlock& archive)
    {
        const juce::ScopedLock sl (lock);
        for (auto& c : tracks)
            for (auto& clip : c->clips)
                if (clip.id == clipId) { clip.melodyneArchive = archive; break; }
    }

    // restore a previously saved Melodyne state into a session; called from the message thread
    void restoreMelodyneState (int clipId, std::shared_ptr<melodyne::Session> session)
    {
        const juce::ScopedLock sl (lock);
        auto stateIt = melodyneSavedStates.find (clipId);
        if (stateIt != melodyneSavedStates.end() && stateIt->second.getSize() > 0)
            session->setState (stateIt->second);
    }

    // persist the Melodyne plug-in state on the clip object so it is saved with the project; called from the message thread
    void setClipMelodyneState (int clipId, const juce::MemoryBlock& state)
    {
        const juce::ScopedLock sl (lock);
        for (auto& c : tracks)
            for (auto& clip : c->clips)
                if (clip.id == clipId) { clip.melodyneState = state; break; }
        melodyneSavedStates[clipId] = state;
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

    // the built-in processors (Channel EQ, Drum Rack); nullptr if d is not one of them
    static std::unique_ptr<juce::AudioPluginInstance> makeBuiltin (const juce::PluginDescription& d)
    {
        if (d.pluginFormatName != BUILTIN_FORMAT) return nullptr;
        if (d.fileOrIdentifier.endsWith ("/DrumRack")) return std::make_unique<DrumRack>();
        return std::make_unique<ChannelEq>();
    }

    // Ayarlar > Plug-in'ler > "Plug-in'leri korumalı çalıştır": each VST3 in its own process (see Sandbox.h)
    std::atomic<bool> sandboxed { true };

    // creates the plug-in object: in its own process when sandboxed, else here inside a crash guard (a plug-in that
    // crashes while it is being made is left alone, the slot stays empty and the reason comes back in `error`)
    std::unique_ptr<juce::AudioPluginInstance> createPlugin (juce::AudioPluginFormat& format, const juce::PluginDescription& d,
                                                             juce::String& error, bool inSandbox)
    {
        if (d.pluginFormatName == BUILTIN_FORMAT) return makeBuiltin (d);
        if (inSandbox) return sandbox::Plugin::create (d, sampleRate, blockSize, error);
        std::unique_ptr<juce::AudioPluginInstance> p;
        if (! crash::guarded (tr ("Plug-in oluşturuluyor: ") + d.name + " (" + d.manufacturerName + ")",
                              [&] { p = format.createInstanceFromDescription (d, sampleRate, blockSize, error); }, &error))
        {
            crash::abandon (p);
            return nullptr;
        }
        crash::reinstall(); // some plug-ins replace the crash handler when they load
        return p;
    }

    // created and prepared, not installed yet (see exchange). synchronous: for project and preset loading
    std::unique_ptr<Insert> makeInsert (juce::AudioPluginFormat& format, const juce::PluginDescription& d,
                                        juce::String& error, const juce::MemoryBlock* state = nullptr)
    {
        crash::step (tr ("Plug-in yükleniyor: ") + d.name + crash::u8 (" (eşzamanlı, ") + (sandboxed.load() ? "korumali" : "program icinde") + ")");
        auto plugin = createPlugin (format, d, error, sandboxed.load());
        return wrapInsert (std::move (plugin), error, state);
    }

    std::unique_ptr<Insert> wrapInsert (std::unique_ptr<juce::AudioPluginInstance> plugin, juce::String& error,
                                        const juce::MemoryBlock* state = nullptr)
    {
        if (plugin == nullptr)
        {
            if (error.isEmpty()) error = juce::String::fromUTF8 ("Plug-in oluşturulamadı");
            crash::step (crash::u8 ("Plug-in oluşturulamadı: ") + error);
            return nullptr;
        }
        jassert (juce::MessageManager::existsAndIsCurrentThread()); // preparing and the parameter listeners: message thread

        auto insert = std::make_unique<Insert>();
        insert->plugin = std::move (plugin);
        insert->sandbox = dynamic_cast<sandbox::Plugin*> (insert->plugin.get());
        if (auto* rack = dynamic_cast<DrumRack*> (insert->plugin.get())) // its pads load their sample files
            rack->reader = [this] (const juce::File& f) { return readSource (f); };

        // preparing and restoring the state run the plug-in's own code: guarded, so a crash there only loses the slot
        const auto name = insert->plugin->getName();
        const bool ok = crash::guarded (tr ("Plug-in hazırlanıyor: ") + name, [&]
        {
            prepareInsert (*insert);
            if (state != nullptr && channelsFor (*insert->plugin) <= maxPluginChannels)
                insert->plugin->setStateInformation (state->getData(), (int) state->getSize());
        }, &error);
        if (! ok)
        {
            if (insert->sandbox != nullptr) insert->plugin.reset(); // only the other process is broken: end it
            else crash::abandon (insert->plugin);
            return nullptr;
        }
        // kanal sayısı, parametre izleme ve sandbox bağlantısı eklenti kodu çalıştırıyor: bir çökme yalnız bu slotu kaybetmeli
        bool postOk = false;
        crash::guarded (tr ("Plug-in kanallar\u0131 ve izleme denetleniyor: ") + name, [&]
        {
            if (channelsFor (*insert->plugin) > maxPluginChannels)
            {
                error = juce::String::fromUTF8 ("Plug-in'in kanal sayısı çok fazla (en çok 32)");
                return;
            }
            if (insert->sandbox != nullptr && insert->sandbox->failed())
            {
                error = juce::String::fromUTF8 ("Plug-in yanıt vermiyor");
                return;
            }
            insert->watch(); // getParameters() + addListener: eklenti kodu, koruma dışında kalmıştı
            if (insert->sandbox != nullptr) insert->sandbox->attach();
            postOk = true;
        }, &error);
        if (! postOk)
        {
            if (insert->sandbox != nullptr) insert->plugin.reset();
            else crash::abandon (insert->plugin);
            return nullptr;
        }
        crash::step (tr ("Plug-in hazır: ") + name);
        return insert;
    }

    using Loaded = std::function<void (std::unique_ptr<Insert>, const juce::String&)>;

    // loads a plug-in without holding up the UI or the audio: the format creates it asynchronously, the callback
    // gets it prepared (message thread). the audio thread only ever sees the finished insert, swapped in under the lock
    void loadInsertAsync (juce::AudioPluginFormat& format, const juce::PluginDescription& d, Loaded done)
    {
        std::weak_ptr<bool> life = alive;
        crash::step (tr ("Plug-in yükleniyor: ") + d.name + " (" + d.manufacturerName + ", " + d.pluginFormatName + ", "
                     + d.fileOrIdentifier + ")" + (sandboxed.load() ? " [korumali]" : " [program icinde]"));

        if (sandboxed.load() && d.pluginFormatName != BUILTIN_FORMAT)
        {
            // the slow part (starting the process, loading the plug-in there) runs on a background thread;
            // only the finished, prepared insert reaches the message thread
            const double rate = sampleRate;
            const int block = blockSize;
            const bool launched = juce::Thread::launch ([this, life, d, done, rate, block]
            {
                crash::setThreadRole ("plug-in yükleme");
                juce::String error;
                auto held = std::make_shared<std::unique_ptr<juce::AudioPluginInstance>> (sandbox::Plugin::create (d, rate, block, error));
                // everything after this (prepare, state, listeners, the graph) happens on the message thread
                const bool posted = juce::MessageManager::callAsync ([this, life, done, held, error, name = d.name]
                {
                    try
                    {
                        if (life.expired()) return; // the app is closing: `held` takes the process down with it
                        juce::String e (error);
                        auto made = wrapInsert (std::move (*held), e);
                        crash::step (tr ("Plug-in hazır (sandbox): ") + name + (made != nullptr ? " (ok)" : " (hata: " + e + ")"));
                        done (std::move (made), e);
                    }
                    catch (const std::exception& ex)
                    {
                        crash::step (crash::u8 ("Plug-in hazırlama (sandbox) hatası: ") + name + " -> " + juce::String::fromUTF8 (ex.what()));
                        done (nullptr, juce::String::fromUTF8 (ex.what()));
                    }
                    catch (...)
                    {
                        crash::step (crash::u8 ("Plug-in hazırlama (sandbox) bilinmeyen bir hatayla karşılaştı: ") + name);
                        done (nullptr, juce::String::fromUTF8 ("bilinmeyen hata"));
                    }
                });
                if (! posted) crash::step (crash::u8 ("Plug-in yüklendi ama program kapanıyor: ") + d.name);
            });
            if (! launched)
            {
                crash::step (crash::u8 ("Yükleme iş parçacığı başlatılamadı: ") + d.name);
                done (nullptr, juce::String::fromUTF8 ("Yükleme iş parçacığı başlatılamadı"));
            }
            return;
        }

        // in this process: on the message thread (VST3 requires it), after the current event, inside a crash guard
        juce::MessageManager::callAsync ([this, life, d, done, fmt = &format, name = d.name]
        {
            try
            {
                if (life.expired()) return; // the engine is gone (the app is closing)
                juce::String error;
                auto made = wrapInsert (createPlugin (*fmt, d, error, false), error);
                crash::step (tr ("Plug-in hazır (program icinde): ") + name + (made != nullptr ? " (ok)" : " (hata: " + error + ")"));
                done (std::move (made), error);
            }
            catch (const std::exception& ex)
            {
                crash::step (crash::u8 ("Plug-in hazırlama (program icinde) hatası: ") + name + " -> " + juce::String::fromUTF8 (ex.what()));
                done (nullptr, juce::String::fromUTF8 (ex.what()));
            }
            catch (...)
            {
                crash::step (crash::u8 ("Plug-in hazırlama (program icinde) bilinmeyen bir hatayla karşılaştı: ") + name);
                done (nullptr, juce::String::fromUTF8 ("bilinmeyen hata"));
            }
        });
    }

    // true while c is one of this engine's channels (async callbacks check before they touch it)
    bool owns (const Channel* c) const
    {
        if (c == &master) return true;
        for (auto* list : { &tracks, &buses })
            for (auto& x : *list)
                if (x.get() == c) return true;
        return false;
    }

    // puts `other` in the slot (the list grows when needed) and leaves the slot's old insert in `other`
    void swapInsert (Channel& c, int i, std::unique_ptr<Insert>& other)
    {
        if (i < 0) return;
        jassert (juce::MessageManager::existsAndIsCurrentThread() || ! running); // the graph changes on the message thread only
        if (other != nullptr) other->leaving = false;
        crash::step ("Graph: " + c.name + " slot " + juce::String (i + 1) + " <- "
                     + (other != nullptr && other->plugin != nullptr ? other->plugin->getName() : juce::String ("(bos)")));
        {
            const juce::ScopedLock sl (lock);
            if (i >= (int) c.inserts.size()) c.inserts.resize ((size_t) i + 1); // within the reserved room: no allocation
            std::swap (c.inserts[(size_t) i], other);
        }
        crash::step ("Graph: " + c.name + " slot " + juce::String (i + 1) + " tamam");
        if (other != nullptr && other->window != nullptr)
            other->window->setVisible (false);
    }

    // like swapInsert, but an insert that is playing first fades to dry (20 ms), so taking it out never clicks.
    // the swap then happens in service(); swaps run in the order they were asked for
    void swapSmooth (Channel& c, int i, std::shared_ptr<std::unique_ptr<Insert>> held)
    {
        auto* now = slotAt (c.inserts, i);
        const bool audible = now != nullptr && now->wet > 0.001f && ! now->crashed && running;
        if (! audible && pendingSwaps.empty())
        {
            swapInsert (c, i, *held);
            return;
        }
        pendingSwaps.push_back ({ &c, i, std::move (held) }); // its fade starts when it is first in line (service)
        service();
    }

    // message thread, about 30 times a second: finishes the swaps whose insert has faded out (or waited 150 ms).
    // the insert that fades is looked up in the slot when its turn comes, never kept as a pointer: an earlier swap of
    // the same slot may have moved it into the undo history, which can free it
    void service()
    {
        while (! pendingSwaps.empty())
        {
            auto& p = pendingSwaps.front();
            auto* current = slotAt (p.channel->inserts, p.index);
            const auto now = juce::Time::getMillisecondCounter();
            if (! p.started)
            {
                p.started = true;
                p.since = now;
                if (current != nullptr) current->leaving = true;
            }
            const bool faded = current == nullptr || current->wet <= 0.001f || current->crashed || ! running || now - p.since > 150;
            if (! faded) break;
            auto job = std::move (p);
            pendingSwaps.erase (pendingSwaps.begin());
            swapInsert (*job.channel, job.index, *job.held);
        }
    }

    // runs every pending swap now (for one channel, or all): before a channel goes, a project closes or a bounce
    void flushSwaps (const Channel* only = nullptr)
    {
        for (size_t k = 0; k < pendingSwaps.size();)
        {
            if (only != nullptr && pendingSwaps[k].channel != only) { ++k; continue; }
            auto job = std::move (pendingSwaps[k]);
            pendingSwaps.erase (pendingSwaps.begin() + (std::ptrdiff_t) k);
            swapInsert (*job.channel, job.index, *job.held);
        }
    }

    std::unique_ptr<Insert> exchange (Channel& c, int i, std::unique_ptr<Insert> next)
    {
        swapInsert (c, i, next);
        return next;
    }

    // puts an instrument on a channel; the old one comes back (its window hidden)
    std::unique_ptr<Insert> setInstrument (Channel& c, std::unique_ptr<Insert> next)
    {
        jassert (juce::MessageManager::existsAndIsCurrentThread() || ! running);
        if (next != nullptr) next->wet = 1.0f;
        crash::step ("Graph: " + c.name + " instrument <- "
                     + (next != nullptr && next->plugin != nullptr ? next->plugin->getName() : juce::String ("(bos)")));
        {
            const juce::ScopedLock sl (lock);
            std::swap (c.instrument, next);
            c.midiExpect = -1;
        }
        crash::step ("Graph: " + c.name + " instrument tamam");
        if (next != nullptr && next->window != nullptr) next->window->setVisible (false);
        return next;
    }

    // live MIDI: from the MIDI inputs (to armed instrument tracks and the selected one) and from the UI (piano roll keys,
    // sample previews of the drum rack); the audio thread takes them block by block
    juce::MidiMessageCollector liveMidi, uiMidi;
    std::atomic<Channel*> liveTarget { nullptr }; // the instrument track the keyboard plays (the selected one)

    // the old plugin and its window die here, outside the audio lock
    void setInsert (Channel& c, int i, std::unique_ptr<Insert> insert) { swapInsert (c, i, insert); }

    // swaps slot i of channel a with slot j of channel b (one of them may be empty): a plug-in moved to another
    // channel. calling it again undoes it. message thread
    void swapAcross (Channel& a, int i, Channel& b, int j)
    {
        if (i < 0 || j < 0 || (&a == &b && i == j)) return;
        flushSwaps (&a);
        flushSwaps (&b);
        crash::step ("Graph: " + a.name + " slot " + juce::String (i + 1) + " <-> " + b.name + " slot " + juce::String (j + 1));
        {
            const juce::ScopedLock sl (lock);
            if (i >= (int) a.inserts.size()) a.inserts.resize ((size_t) i + 1);
            if (j >= (int) b.inserts.size()) b.inserts.resize ((size_t) j + 1);
            std::swap (a.inserts[(size_t) i], b.inserts[(size_t) j]);
        }
        for (auto* in : { slotAt (a.inserts, i), slotAt (b.inserts, j) })
            if (in != nullptr && in->window != nullptr) in->window.reset(); // its window belongs to the old channel
    }

    // plays a note on a channel's instrument now (piano roll keys, step sequencer pads). a Drum Rack is triggered
    // directly (no MIDI queue, no timing), anything else gets the note through the UI MIDI input
    void audition (Channel& c, int pitch, float velocity, bool on)
    {
        liveTarget = &c;
        if (c.instrument != nullptr)
            if (auto* rack = dynamic_cast<DrumRack*> (c.instrument->plugin.get()))
            {
                if (on) rack->queueTrigger (pitch - DrumRack::firstNote, velocity);
                return;
            }
        const auto now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        uiMidi.addMessageToQueue ((on ? juce::MidiMessage::noteOn (1, pitch, juce::jlimit (0.01f, 1.0f, velocity))
                                      : juce::MidiMessage::noteOff (1, pitch)).withTimeStamp (now));
    }

    void moveInsert (Channel& c, int from, int to)
    {
        if (from < 0 || to < 0 || from == to) return;
        flushSwaps (&c);
        const juce::ScopedLock sl (lock);
        if (juce::jmax (from, to) >= (int) c.inserts.size()) c.inserts.resize ((size_t) juce::jmax (from, to) + 1);
        auto s = c.inserts.begin();
        if (from < to) std::rotate (s + from, s + from + 1, s + to + 1);
        else           std::rotate (s + to, s + from, s + from + 1);
    }

    // every insert jumps to where its bypass says (no fade): offline renders start clean
    void settleInserts()
    {
        const bool all = bypassAll;
        auto settle = [all] (auto& list, bool off)
        {
            for (auto& i : list) if (i != nullptr) i->wet = i->bypass || i->leaving || off || all ? 0.0f : 1.0f;
        };
        for (auto* c : order) settle (c->inserts, c->fxBypass);
        settle (master.inserts, master.fxBypass);
        for (auto& [id, r] : fxRuns) { settle (r->chain[0].slots, r->chain[0].off); settle (r->chain[1].slots, r->chain[1].off); }
    }

    // removes every channel and resets the master and the tempo; destroy the views first
    void clear()
    {
        flushSwaps();
        liveTarget = nullptr;
        std::vector<std::unique_ptr<Channel>> dead;
        std::vector<std::unique_ptr<Insert>> deadInserts;
        auto deadRuns = std::move (fxRuns); // destroyed after the lock is released
        fxRuns.clear();
        auto graveInserts = std::move (fxDead);
        {
            const juce::ScopedLock sl (lock);
            playing = false;
            recording = false;
            markers.clear();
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
            melodyneSessions.clear();
            melodyneSavedStates.clear();
            std::swap (master.inserts, deadInserts);
            master.inserts.reserve (64);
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
        playSamples = std::max<juce::int64> (0, (juce::int64) std::llround (seconds * sampleRate));
        position = (double) playSamples / sampleRate;
    }

    // starts playback and writes every armed track to a new WAV file in `folder`
    bool startRecord (const juce::File& folder)
    {
        juce::WavAudioFormat wav;
        int count = 0;
        for (auto& c : tracks)
        {
            if (! c->armed || c->kind != ChannelKind::audio) continue; // armed instrument tracks only monitor MIDI

            folder.createDirectory();
            const auto file = folder.getNonexistentChildFile (juce::File::createLegalFileName (c->name), ".wav");
            std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
            if (stream == nullptr) continue;

            std::unique_ptr<juce::AudioFormatWriter> writer (writerFor (wav, stream.get(), sampleRate, 2, 24, 0));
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

    // offline render (Export): prepare() at the target rate first and keep the device callback detached
    void startOffline (double from = 0.0)
    {
        const sandbox::OfflineScope offline;
        const juce::ScopedLock sl (lock);
        recording = false;
        inL = inR = nullptr;
        locate (from);
        resetLanes();
        for (auto* c : order) prepareDelays (*c);
        playing = true;
        settleInserts();
        for (int left = updateLatency(); left > 0; left -= blockSize) // drop the plug-ins' lead-in
            render (juce::jmin (left, blockSize));
    }

    // true if a plug-in editor changed something since the last call (message thread)
    bool takeEdited()
    {
        bool any = false;
        auto check = [&any] (Channel& c)
        {
            if (c.instrument != nullptr && c.instrument->edited.exchange (false)) any = true;
            if (c.instrument != nullptr)
                if (auto* rack = dynamic_cast<DrumRack*> (c.instrument->plugin.get()); rack != nullptr && rack->changed.exchange (false))
                    any = true;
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
            if (auto& i = c.instrument; i != nullptr && i->crashed && ! i->reported)
            {
                i->reported = true;
                return c.name + ": " + i->plugin->getName();
            }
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
            for (auto& ch : r->chain)
            for (auto& i : ch.slots)
                if (i != nullptr && i->crashed && ! i->reported)
                {
                    i->reported = true;
                    return "Event FX: " + i->plugin->getName();
                }
        return check (master);
    }

    void renderOffline (juce::AudioBuffer<float>& dest, int n)
    {
        const sandbox::OfflineScope offline; // sandboxed plug-ins may take as long as they need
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
        dryBuf.setSize (2, block);
        mix.setSize (2, block);
        temp.setSize (2, block);
        delayed.setSize (2, block);
        postRest.setSize (2, block);
        postWet.setSize (2, block);
        midi.ensureSize (4096);
        instMidi.ensureSize (32768);
        liveBlock.ensureSize (8192);
        uiBlock.ensureSize (8192);
        liveMidi.reset (newRate);
        uiMidi.reset (newRate);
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
                    if (s->target != nullptr) s->target->carry = true;
            }

        for (auto it = order.rbegin(); it != order.rend(); ++it)
        {
            auto& c = **it;
            c.lead = c.solo || (c.output != nullptr && c.output->lead);
            for (auto& s : c.sends)
                c.lead = c.lead || (s->target != nullptr && s->target->lead);
        }

        updateLatency();

        if (! playing)
        {
            const juce::ScopedTryLock sl (lock);
            if (sl.isLocked())
                for (auto& [id, s] : melodyneSessions)
                    if (s != nullptr) s->setTransport (playSamples, false);
        }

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

                if (c->kind == ChannelKind::instrument)
                    playInstrument (*c, n, s0);
                else if ((c->armed || c->monitor) && inL != nullptr) // armed or monitoring (I): the input instead of the regions
                {
                    const float* l = c->inputSel == 1 ? inR : inL;
                    const float* r = c->inputSel == 2 ? inR : l;
                    if (l != nullptr) temp.copyFrom (0, 0, l, n);
                    if (r != nullptr) temp.copyFrom (1, 0, r, n);
                    if (c->armed && recording && playing && c->recorder != nullptr)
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
                for (auto& sp : c->sends)
                    if (auto& s = *sp; s.target != nullptr && s.pre == pre)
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
        running = true;
    }

    void audioDeviceStopped() override { running = false; }

    std::atomic<bool> running { false }; // the device callback is live (fades only happen then)
    std::atomic<double> renderLoad { 0.0 }; // share of the block time the last callback needed, for the Performance panel
    double getSampleRate() const { return sampleRate; }
    int getBlockSize() const { return blockSize; }

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        const juce::ScopedNoDenormals noDenormals;
        static thread_local bool named = false; // crash.log says when a crash happened on the audio thread
        if (! named) { crash::setThreadRole ("ses"); named = true; }
        const auto startTicks = juce::Time::getHighResolutionTicks();
        for (int o = 0; o < numOut; ++o) juce::FloatVectorOperations::clear (out[o], n);
        struct Measure // the time this callback took, as a share of the time the block lasts
        {
            Engine& e; juce::int64 t0; int n;
            ~Measure()
            {
                const double used = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
                const double load = used * e.sampleRate / juce::jmax (1, n);
                e.renderLoad = e.renderLoad.load() * 0.9 + load * 0.1;
            }
        } measure { *this, startTicks, n };

        // never sleeps on the lock: a short spin, then one silent block
        juce::ScopedTryLock sl (lock);
        for (int t = 0; ! sl.isLocked() && t < 8; ++t)
        {
            juce::Thread::yield();
            sl.retryLock();
        }
        if (! sl.isLocked()) return;

        for (int done = 0; done < n && mix.getNumSamples() > 0;)
        {
            int k = juce::jmin (n - done, mix.getNumSamples());
            // the block is cut at the cycle end, so the jump back is sample-exact
            const bool cycling = playing && ! recording && cycle && cycleValid();
            const auto cEnd = (juce::int64) std::llround (cycleEnd.load() * sampleRate);
            if (cycling && playSamples < cEnd && playSamples + k > cEnd) k = (int) (cEnd - playSamples);
            inL = in != nullptr && numIn > 0 && in[0] != nullptr ? in[0] + done : nullptr;
            inR = in != nullptr && numIn > 1 && in[1] != nullptr ? in[1] + done : nullptr;

            const bool was = playing;
            const auto s0 = playSamples;
            liveMidi.removeNextBlockOfMessages (liveBlock, k);
            uiMidi.removeNextBlockOfMessages (uiBlock, k);
            render (k);
            liveBlock.clear();
            uiBlock.clear();
            if (was && metronome) click (k, s0 - latency); // the click is for monitoring only, never bounced
            mixPreview (done, k);
            if (cycling && playSamples >= cEnd && playSamples - k < cEnd)
            {
                playSamples = (juce::int64) std::llround (cycleStart.load() * sampleRate);
                position = (double) playSamples / sampleRate;
            }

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
        if (c.instrument != nullptr) prepareInsert (*c.instrument);
        c.midiExpect = -1;
        prepareDelays (c);
    }

    static void prepareDelays (Channel& c)
    {
        c.delay.prepare();
        c.postDelay.prepare();
        for (auto& s : c.sends) s->delay.prepare();
    }

    int insertLatency (const Channel& c) const
    {
        int total = 0;
        if (auto& i = c.instrument; i != nullptr && i->plugin != nullptr && ! i->crashed)
            total += i->plugin->getLatencySamples();
        const bool off = c.fxBypass || bypassAll; // bypassed inserts let the dry signal through: no delay to make up
        for (auto& i : c.inserts)
            if (i != nullptr && i->plugin != nullptr && ! i->bypass && ! i->crashed && ! off)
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
                if (s->target != nullptr) s->target->inLat = juce::jmax (s->target->inLat, c->outLat);
        }
        latency = mixLat + insertLatency (master);
        return latency;
    }

    void prepareInsert (Insert& i)
    {
        auto& p = *i.plugin;
        p.releaseResources();

        // multi-output instruments (Kontakt, Omnisphere ...) start with all their outputs on: only the main pair is used
        p.disableNonMainBuses();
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

    // an instrument track: its MIDI regions (and live notes) go through the instrument into temp. a jump, a stop or a
    // new instrument first sends all notes off, so nothing hangs
    void playInstrument (Channel& c, int n, juce::int64 s0)
    {
        instMidi.clear();
        const int ch = juce::jlimit (1, 16, c.midiChannel.load());
        if ((playing && c.midiExpect != s0) || (! playing && c.midiWasPlaying))
            for (int k = 1; k <= 16; ++k)
            {
                instMidi.addEvent (juce::MidiMessage::allNotesOff (k), 0);
                instMidi.addEvent (juce::MidiMessage::allSoundOff (k), 0);
            }
        if (playing)
        {
            const double spb = 60.0 / bpm;
            for (auto& clip : c.clips)
                if (clip.midi != nullptr) scheduleMidi (clip, *clip.midi, spb, s0, n, sampleRate, ch, instMidi);
        }
        auto addLive = [&] (const juce::MidiBuffer& from)
        {
            for (const auto meta : from)
            {
                auto m = meta.getMessage();
                if (m.getChannel() > 0) m.setChannel (ch);
                instMidi.addEvent (m, juce::jlimit (0, n - 1, meta.samplePosition));
            }
        };
        if (&c == liveTarget.load() || c.armed) addLive (liveBlock);
        if (&c == liveTarget.load()) addLive (uiBlock);
        c.midiExpect = playing ? s0 + n : -1;
        c.midiWasPlaying = playing;

        auto& i = c.instrument;
        if (i == nullptr || i->plugin == nullptr || i->crashed) return;
        auto& p = *i->plugin;
        const juce::ScopedTryLock sl (p.getCallbackLock());
        if (! sl.isLocked() || p.isSuspended()) return;
        fx.setSize (channelsFor (p), n, false, false, true);
        fx.clear();
        if (! processGuarded (p, fx, instMidi) || (i->sandbox != nullptr && i->sandbox->failed()))
        {
            i->crashed = true;
            return;
        }
        if (! std::isfinite (fx.getRMSLevel (0, 0, n))) return; // a bad block (NaN): silent, the instrument stays
        temp.copyFrom (0, 0, fx, 0, 0, n);
        temp.copyFrom (1, 0, fx, p.getTotalNumOutputChannels() > 1 ? 1 : 0, 0, n);
    }

    // the Melodyne session of a region, if one is open (audio thread: never blocks)
    std::shared_ptr<melodyne::Session> melodyneSession (int clipId)
    {
        const juce::ScopedTryLock sl (lock);
        if (! sl.isLocked()) return nullptr;
        const auto it = melodyneSessions.find (clipId);
        return it != melodyneSessions.end() ? it->second : nullptr;
    }

    // overlapping regions add; fades and crossfades are applied by mixClip
    void playClips (const Channel& c, int n, juce::int64 s0)
    {
        for (auto& clip : c.clips)
        {
            const bool pre = clip.run != nullptr && clip.run->chain[0].active();
            const bool mel = melodyneSession (clip.id) != nullptr;
            if (! pre && ! mel) mixClip (clip, temp.getArrayOfWritePointers(), n, s0, sampleRate);
            else playPre (clip, n, s0); // through Melodyne and/or its own Pre-Strip chain first, then into the channel
        }
    }

    // --- Event FX, audio side ---

    static bool hasPost (const Clip& clip) { return clip.run != nullptr && clip.run->chain[1].active(); }

    // the slowest Post-Strip chain on a channel: the rest of the channel waits that long, so everything stays in time
    static int postLatency (const Channel& c)
    {
        int lat = 0;
        for (auto& clip : c.clips)
            if (hasPost (clip)) lat = juce::jmax (lat, clip.run->chain[1].latency());
        return lat;
    }

    void prepareRun (EventRuntime& r)
    {
        for (auto& ch : r.chain)
        {
            ch.buf.setSize (2, blockSize);
            ch.trim.prepare();
            for (auto& s : ch.slots)
                if (s != nullptr) prepareInsert (*s);
            ch.expect = -1;
        }
        r.rate = sampleRate;
        r.block = blockSize;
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
    bool eventStep (EventChain& r, juce::int64 s0, int n, juce::int64 inStart, juce::int64 inEnd)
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

    static void eventDone (EventChain& r, const juce::AudioBuffer<float>& out, juce::int64 s0, int n, juce::int64 inEnd)
    {
        r.expect = s0 + n;
        if (s0 >= inEnd)
            r.quiet = juce::jmax (out.getMagnitude (0, 0, n), out.getMagnitude (1, 0, n)) < 1.0e-4f ? r.quiet + n : 0;
    }

    // Pre-Strip: the region alone goes through chain 0 and is added to the channel before the inserts. the audio is read
    // `lat` samples ahead, so what comes out of the chain lands exactly where the region is. a region with a Melodyne
    // ARA session also goes through Melodyne here, even without an Event FX chain, so edits are heard in playback/export
    void playPre (const Clip& clip, int n, juce::int64 s0)
    {
        if (clip.mute) return;
        auto* chain = clip.run != nullptr && clip.run->chain[0].active() ? &clip.run->chain[0] : nullptr;
        const bool off = chain != nullptr && chain->off;
        const int lat = chain != nullptr ? chain->latency() : 0;
        const auto startS = (juce::int64) std::floor (clip.start * sampleRate) - lat,
                   endS = (juce::int64) std::ceil (clip.end() * sampleRate) - lat;

        auto melSession = melodyneSession (clip.id);
        const bool useMel = melSession != nullptr && melSession->isActiveForPlayback();
        if (chain == nullptr && ! useMel) { mixClip (clip, temp.getArrayOfWritePointers(), n, s0, sampleRate); return; }

        juce::AudioBuffer<float>* buf = nullptr;
        if (chain != nullptr)
        {
            const bool fresh = chain->expect != s0;
            if (! eventStep (*chain, s0, n, startS, endS) || chain->buf.getNumSamples() < n) return;

            if (fresh) // fill the plug-ins' latency first, or a region at the playhead would lose its start
                for (int done = 0; done < lat; done += n)
                {
                    const int k = juce::jmin (n, lat - done);
                    chain->buf.clear();
                    mixClip (clip, chain->buf.getArrayOfWritePointers(), k, s0 + done, sampleRate);
                    processChain (chain->slots, chain->buf, k, off || bypassAll);
                }
            buf = &chain->buf;
        }
        else
        {
            if (s0 + n <= startS || s0 >= endS) return; // Melodyne only: nothing to render outside the region
            buf = &dryBuf;
            if (buf->getNumSamples() < n) return;
        }

        buf->clear();
        mixClip (clip, buf->getArrayOfWritePointers(), n, s0 + lat, sampleRate);

        // Melodyne ARA: the region's dry audio goes through Melodyne in real time,
        // so edits (pitch, timing, vibrato...) are heard immediately during playback.
        // no separate "aktar" or "uygula" step is needed.
        if (useMel)
        {
            melSession->setPlayheadPosition (s0 + lat, true);
            juce::MidiBuffer emptyMidi;
            melSession->processBlock (*buf, emptyMidi);
        }

        if (chain != nullptr)
        {
            processChain (chain->slots, *buf, n, off || bypassAll);
            eventDone (*chain, *buf, s0, n, endS);
        }
        for (int ch = 0; ch < 2; ++ch) temp.addFrom (ch, 0, *buf, ch, 0, n);
    }

    // Post-Strip: while the region lasts, the channel's signal after inserts and fader goes through chain 1; outside it
    // nothing is touched. the tail is added on top. regions that overlap each other are all processed from the same signal
    void playPost (Channel& c, int n, juce::int64 s0, bool audible)
    {
        bool has = false;
        for (auto& clip : c.clips) has = has || hasPost (clip);
        if (! has) return;

        const int lat = postLatency (c);
        for (int ch = 0; ch < 2; ++ch) postRest.copyFrom (ch, 0, temp, ch, 0, n);
        postWet.clear (0, n);

        bool any = false;
        if (playing)
            for (auto& clip : c.clips)
            {
                if (! hasPost (clip) || clip.mute) continue;
                auto& r = clip.run->chain[1];
                const auto startS = (juce::int64) std::floor (clip.start * sampleRate),
                           endS = (juce::int64) std::ceil (clip.end() * sampleRate);
                if (! eventStep (r, s0, n, startS, endS) || r.buf.getNumSamples() < n) continue;

                r.buf.clear();
                const int from = (int) std::max<juce::int64> (0, startS - s0), to = (int) std::min<juce::int64> (n, endS - s0);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = from; i < to; ++i)
                    {
                        r.buf.setSample (ch, i, temp.getSample (ch, i));
                        postRest.setSample (ch, i, 0.0f);
                    }

                processChain (r.slots, r.buf, n, r.off || bypassAll);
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
        auto* slot = slotAt (c.inserts, k.slot);
        if (slot == nullptr || slot->plugin == nullptr) return nullptr;
        auto& params = slot->plugin->getParameters();
        return k.param >= 0 && k.param < params.size() ? params[k.param] : nullptr;
    }

    bool isTouched (Channel& c, const LaneKey& k)
    {
        if (k.kind == 0) return c.touchGain;
        if (k.kind == 1) return c.touchPan;
        auto* slot = slotAt (c.inserts, k.slot);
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

    void process (Channel& c, juce::AudioBuffer<float>& b, int n) { processChain (c.inserts, b, n, c.fxBypass || bypassAll); }

    // inserts in order; the dry signal goes on past one that crashed or is busy. bypass (and taking a plug-in out)
    // crossfades between dry and processed over 20 ms, so it never clicks; a fully bypassed insert costs nothing
    template <typename Slots>
    void processChain (Slots& slots, juce::AudioBuffer<float>& b, int n, bool allOff = false)
    {
        for (auto& i : slots)
        {
            if (i == nullptr || i->plugin == nullptr || i->crashed)
                continue;

            const float target = i->bypass || i->leaving || allOff ? 0.0f : 1.0f;
            if (target <= 0.0f && i->wet <= 0.0f)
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
            if (! ran || ! std::isfinite (fx.getRMSLevel (0, 0, n)) || (i->sandbox != nullptr && i->sandbox->failed()))
            {
                i->crashed = true;
                i->bypass = true;
                i->wet = 0.0f;
                continue; // the dry signal goes on
            }

            const int right = p.getTotalNumOutputChannels() > 1 ? 1 : 0;
            if (target >= 1.0f && i->wet >= 1.0f)
            {
                b.copyFrom (0, 0, fx, 0, 0, n);
                b.copyFrom (1, 0, fx, right, 0, n);
                continue;
            }

            const float step = (float) n / (float) juce::jmax (1.0, 0.02 * sampleRate);
            const float from = i->wet, to = target > from ? juce::jmin (1.0f, from + step) : juce::jmax (0.0f, from - step);
            for (int s = 0; s < 2; ++s)
            {
                auto* d = b.getWritePointer (s);
                const auto* w = fx.getReadPointer (s == 0 ? 0 : right);
                for (int k = 0; k < n; ++k)
                {
                    const float a = from + (to - from) * (float) k / (float) n;
                    d[k] += (w[k] - d[k]) * a;
                }
            }
            i->wet = to;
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
    juce::AudioBuffer<float> temp, fx, delayed, postRest, postWet, dryBuf;
    juce::MidiBuffer instMidi, liveBlock, uiBlock; // instrument notes of the block being rendered; live input
    struct PendingSwap
    {
        Channel* channel = nullptr;
        int index = 0;
        std::shared_ptr<std::unique_ptr<Insert>> held;
        juce::uint32 since = 0;
        bool started = false; // its insert has been told to fade
    };
    std::vector<PendingSwap> pendingSwaps; // message thread
    std::shared_ptr<bool> alive = std::make_shared<bool> (true); // async plug-in loads check it
    int mixLat = 0;
    juce::MidiBuffer midi;
    int blockSize = 512, clipCounter = 0;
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
    bool ok = e.tracks.empty(); // a new project is empty
    e.add (ChannelKind::audio);
    e.add (ChannelKind::audio);
    ok = ok && e.tracks[0]->name == "Audio 1" && e.tracks[1]->name == "Audio 2";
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

    ok = ok && is (level (0), 0.75f);
    b.mute = true;  ok = ok && is (level (0), 0.5f);
    b.solo = true;  ok = ok && is (level (0), 0.25f);
    b.pan = 1.0f;   ok = ok && is (level (0), 0.0f) && is (level (1), 0.25f);
    b.mute = false; b.solo = false; b.pan = 0.0f;

    auto& bus = e.add (ChannelKind::aux);
    ok = ok && bus.name == "Aux 1" && bus.isBus;
    e.route (a.output, &bus);
    bus.gain = 0.5f;                                ok = ok && is (level (0), 0.5f);
    e.route (e.ensureSend (b, 0).target, &bus);
    b.sends[0]->gain = 1.0f;                        ok = ok && is (level (0), 0.625f);
    bus.solo = true;                                ok = ok && is (level (0), 0.375f);
    bus.solo = false; b.invert = true;              ok = ok && is (level (0), -0.125f);
    b.invert = false; b.gain = 0.0f;
    b.sends[0]->pre = true;                         ok = ok && is (level (0), 0.375f);
    e.remove (bus);                                 ok = ok && is (level (0), 0.5f);

    for (int k = 0; k < 3; ++k) { auto in = std::make_unique<Insert>(); e.swapInsert (a, k, in); }
    ok = ok && a.inserts.size() == 3 && slotsUsed (a.inserts) == 3;
    auto* first = a.inserts[0].get();
    e.moveInsert (a, 0, 2);
    ok = ok && a.inserts[2].get() == first;
    e.moveInsert (a, 2, 0);
    ok = ok && a.inserts[0].get() == first;

    auto out = e.exchange (a, 0, nullptr);
    ok = ok && out.get() == first && a.inserts[0] == nullptr;
    e.swapInsert (a, 0, out);
    ok = ok && a.inserts[0].get() == first && out == nullptr;
    { auto far = std::make_unique<Insert>(); e.swapInsert (a, 9, far); } // a gap is allowed; the list grows
    ok = ok && a.inserts.size() == 10 && slotsUsed (a.inserts) == 10 && slotAt (a.inserts, 5) == nullptr;
    { std::unique_ptr<Insert> none; e.swapInsert (a, 9, none); }
    ok = ok && slotsUsed (a.inserts) == 3;
    a.inserts.clear();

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

    // Event FX: a Channel EQ (low shelf -12 dB) in the Pre-Strip chain turns a DC region down by 12 dB; switching the
    // chain off brings it back (after the crossfade)
    {
        a.autoMode = autoOff;
        e.setPoints (a, LaneKey(), {});
        a.gain = 1.0f;
        juce::VST3PluginFormat vst3;
        e.vstFormat = &vst3;
        const int id = e.getClips (a)[0].id;
        auto run = e.openFx (a, id);
        juce::String error;
        auto eq = e.makeInsert (vst3, ChannelEq::describe(), error);
        ok = ok && run != nullptr && eq != nullptr;
        if (run != nullptr && eq != nullptr)
        {
            auto& bands = static_cast<ChannelEq*> (eq->plugin.get())->band;
            for (auto& band : bands) band.on = false;
            bands[1].on = true;
            bands[1].gain = -12.0f;
            static_cast<ChannelEq*> (eq->plugin.get())->changed = true;
            e.fxExchange (*run, 0, 0, std::move (eq));
            e.settleInserts();
            b.mute = true;
            e.locate (0.0);
            for (int i = 0; i < 20; ++i) e.render (512);
            ok = ok && std::abs (e.mix.getSample (0, 256) - 0.5f * 0.2512f) < 0.01f && hasFx (e.getClips (a)[0]) == false; // setup not saved yet
            ok = ok && e.refreshFx() && hasFx (e.getClips (a)[0]);
            e.fxSetOff (*run, 0, true);
            e.locate (0.0);
            for (int i = 0; i < 20; ++i) e.render (512);
            ok = ok && std::abs (e.mix.getSample (0, 256) - 0.5f) < 0.01f;
            e.refreshFx();
            const auto setup = e.getClips (a)[0].fx;
            ok = ok && setup != nullptr && setup->off[0] && setup->chain[0].size() == 1 && setup->chain[1].empty();
        }
        e.vstFormat = nullptr;
        b.mute = false;
    }

    // an instrument track: a Drum Rack pad (a short DC sample) hit by a note at beat 1 of a MIDI region
    {
        a.mute = true;
        b.mute = true;
        auto& drums = e.add (ChannelKind::instrument);
        juce::VST3PluginFormat vst3;
        juce::String error;
        auto rack = e.makeInsert (vst3, DrumRack::describe(), error);
        ok = ok && rack != nullptr;
        if (rack != nullptr)
        {
            auto pad = std::make_shared<Source>();
            pad->audio.setSize (2, 2000);
            for (int ch = 0; ch < 2; ++ch) juce::FloatVectorOperations::fill (pad->audio.getWritePointer (ch), 0.5f, 2000);
            static_cast<DrumRack*> (rack->plugin.get())->setSample (0, pad, juce::File());
            e.setInstrument (drums, std::move (rack));
            auto clip = e.makeClip (silentSource ("MIDI"), 0.0);
            clip.length = 2.0;
            auto notes = std::make_shared<MidiData>();
            notes->notes.push_back ({ 1.0, 0.25, DrumRack::firstNote, 1.0f }); // beat 1 = 0.5 s at 120 BPM
            clip.midi = notes;
            e.setClips (drums, { clip });
            e.playing = false;
            for (int i = 0; i < 4; ++i) e.render (512); // the muted tracks fade out first
            e.locate (0.0);
            e.playing = true;
            float before = 0.0f, at = 0.0f;
            for (int i = 0; i < 50; ++i)
            {
                e.render (512);
                const double t = e.position.load();
                if (t < 0.49) before = juce::jmax (before, e.mix.getMagnitude (0, 0, 512));
                else if (t > 0.5 && t < 0.53) at = juce::jmax (at, e.mix.getMagnitude (0, 0, 512));
            }
            ok = ok && before < 1.0e-6f && at > 0.4f;
        }
        a.mute = false;
        b.mute = false;
    }

    e.clear();
    return ok && e.tracks.empty() && e.buses.empty();
}

// protected mode inside the engine (env MS_TEST_VST3, see sandbox::selfTest): a sandboxed insert on a track, the
// sound through it, then the plug-in crashes while playing; the engine must keep running, report it once, and the
// track must go on with the dry signal
inline bool engineSandboxTest (const juce::String& path)
{
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile (types, path);
    if (types.isEmpty()) return false;

    Engine e;
    e.prepare (48000.0, 512);
    e.sandboxed = true;
    auto& t = e.add (ChannelKind::audio);
    auto src = std::make_shared<Source>();
    src->audio.setSize (2, 48000 * 4);
    for (int s = 0; s < 2; ++s) juce::FloatVectorOperations::fill (src->audio.getWritePointer (s), 0.5f, 48000 * 4);
    e.setClips (t, { e.makeClip (src, 0.0) });

    juce::String error;
    auto insert = e.makeInsert (format, *types[0], error);
    if (insert == nullptr || insert->sandbox == nullptr) { std::printf ("  engine-sandbox: %s\n", error.toRawUTF8()); return false; }
    insert->wet = 1.0f;
    auto* plugin = insert->plugin.get();
    e.setInsert (t, 0, std::move (insert));
    e.playing = true;

    auto level = [&e] { for (int i = 0; i < 3; ++i) e.render (512); return e.mix.getSample (0, 256); };
    bool ok = std::abs (level() - 0.25f) < 0.01f; // gain 0.5 in the other process
    plugin->getParameters()[1]->setValue (1.0f);  // make it crash
    juce::String crashed;
    for (int i = 0; i < 100 && crashed.isEmpty(); ++i) { level(); juce::Thread::sleep (20); crashed = e.takeCrashed(); }
    ok = ok && crashed.isNotEmpty() && e.takeCrashed().isEmpty(); // reported once
    ok = ok && std::abs (level() - 0.5f) < 0.01f;                 // dry signal goes on
    return ok;
}
