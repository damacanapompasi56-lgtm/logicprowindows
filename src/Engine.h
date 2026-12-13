#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <map>

struct Insert : juce::AudioProcessorParameter::Listener
{
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<juce::Component> window; // declared after plugin: destroyed first
    std::atomic<bool> bypass { false };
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

    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int i, bool starting) override
    {
        if (i >= 0 && i < numTouched) touched[(size_t) i] = starting;
    }
};

struct Channel;

struct Send
{
    Channel* target = nullptr;
    std::atomic<float> gain { 0.25f };
    std::atomic<bool> pre { false };
    float last = 0.0f;
};

// decoded audio, shared by every region that uses it
struct Source
{
    juce::AudioBuffer<float> audio;
    double rate = 44100.0;
    juce::File file;
    juce::String name;
};

// a region: seconds on the timeline, seconds into the source, duration
struct Clip
{
    int id = 0;
    std::shared_ptr<const Source> src;
    double start = 0.0, offset = 0.0, length = 0.0;
    double end() const { return start + length; }
};

// splits the clip with this id at timeline time t; false if t is not inside it
inline bool splitClip (std::vector<Clip>& clips, int id, double t, int newId)
{
    for (auto& c : clips)
        if (c.id == id)
        {
            if (t <= c.start + 1.0e-4 || t >= c.end() - 1.0e-4) return false;
            Clip right = c;
            right.id = newId;
            right.start = t;
            right.offset = c.offset + (t - c.start);
            right.length = c.end() - t;
            c.length = t - c.start;
            clips.push_back (right); // invalidates c
            return true;
        }
    return false;
}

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
    float last[2] {}, outLast = 0.0f;
    bool carry = false, lead = false; // solo path, audio thread only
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
    std::atomic<int> beats { 4 }, unit { 4 };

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

        const juce::ScopedLock sl (lock);
        prepareChannel (ref);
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

    std::vector<Clip> getClips (Channel& c)
    {
        const juce::ScopedLock sl (lock);
        return c.clips;
    }

    void setClips (Channel& c, std::vector<Clip> clips)
    {
        {
            const juce::ScopedLock sl (lock);
            std::swap (c.clips, clips);
        }
        // the old list (and any source only it used) dies here, outside the audio lock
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
                }
    }

    // --- inserts ---

    // created and prepared, not installed yet (see exchange)
    std::unique_ptr<Insert> makeInsert (juce::AudioPluginFormat& format, const juce::PluginDescription& d,
                                        juce::String& error, const juce::MemoryBlock* state = nullptr)
    {
        auto insert = std::make_unique<Insert>();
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

    // offline bounce: prepare() at the target rate first and keep the device callback detached
    void startOffline()
    {
        const juce::ScopedLock sl (lock);
        recording = false;
        inL = inR = nullptr;
        locate (0.0);
        resetLanes();
        playing = true;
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
                        addRamp (s.target->input, n, s.last,
                                 passes (s.target) && (audible || ! pre) ? s.gain.load() : 0.0f);
            };

            sendAll (true);
            apply (*c, temp, n, audible);
            sendAll (false);
            addRamp (c->output != nullptr ? c->output->input : mix, n, c->outLast, passes (c->output) ? 1.0f : 0.0f);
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
        const juce::ScopedLock sl (lock);
        for (int o = 0; o < numOut; ++o) juce::FloatVectorOperations::clear (out[o], n);

        for (int done = 0; done < n && mix.getNumSamples() > 0;)
        {
            const int k = juce::jmin (n - done, mix.getNumSamples());
            inL = in != nullptr && numIn > 0 && in[0] != nullptr ? in[0] + done : nullptr;
            inR = in != nullptr && numIn > 1 && in[1] != nullptr ? in[1] + done : nullptr;

            const bool was = playing;
            const auto s0 = playSamples;
            render (k);
            if (was && metronome) click (k, s0); // the click is for monitoring only, never bounced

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
        for (auto& i : c.inserts)
            if (i != nullptr) prepareInsert (*i);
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
    void addRamp (juce::AudioBuffer<float>& dest, int n, float& last, float g)
    {
        for (int s = 0; s < 2; ++s)
            dest.addFromWithRamp (s, 0, temp.getReadPointer (s), n, last, g);
        last = g;
    }

    // shortcut: nearest-neighbour-free linear resampling, no edge fades, overlapping regions simply add
    void playClips (const Channel& c, int n, juce::int64 s0)
    {
        float* out[2] { temp.getWritePointer (0), temp.getWritePointer (1) };

        for (auto& clip : c.clips)
        {
            const auto& src = *clip.src;
            const double startS = clip.start * sampleRate, lenS = clip.length * sampleRate;
            const int i0 = (int) juce::jmax<juce::int64> (0, (juce::int64) std::floor (startS) - s0);
            const int i1 = (int) juce::jmin<juce::int64> (n, (juce::int64) std::ceil (startS + lenS) - s0);
            if (i0 >= i1) continue;

            const double ratio = src.rate / sampleRate, base = clip.offset * src.rate;
            const int len = src.audio.getNumSamples();
            const float* in[2] { src.audio.getReadPointer (0), src.audio.getReadPointer (1) };

            for (int i = i0; i < i1; ++i)
            {
                const double rel = (double) (s0 + i) - startS;
                if (rel < 0.0 || rel >= lenS) continue;

                const double sp = base + rel * ratio;
                const int a = (int) sp;
                if (a >= len) break;
                const int b = juce::jmin (a + 1, len - 1);
                const float f = (float) (sp - a);
                for (int ch = 0; ch < 2; ++ch)
                    out[ch][i] += in[ch][a] + f * (in[ch][b] - in[ch][a]);
            }
        }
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

    // shortcut: the written lane grows (and allocates) on the audio thread
    void writePoint (AutoLane& l, double t, float v)
    {
        float lo, hi;
        laneRange (l.key, lo, hi);
        auto& p = l.pts;

        // Write replaces what was there, from where this pass started up to now
        const double from = l.writing ? l.prevT : t - 1.0e-6;
        p.erase (std::remove_if (p.begin(), p.end(), [from, t] (const AutoPoint& q) { return q.t > from && q.t <= t; }), p.end());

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

    // shortcut: no plugin delay compensation; add it before using lookahead plugins on some channels only
    void process (Channel& c, juce::AudioBuffer<float>& b, int n)
    {
        for (auto& i : c.inserts)
        {
            if (i == nullptr || i->plugin == nullptr || i->bypass)
                continue;

            auto& p = *i->plugin;
            const juce::ScopedLock sl (p.getCallbackLock());
            if (p.isSuspended())
                continue;

            fx.setSize (channelsFor (p), n, false, false, true); // no reallocation
            fx.clear();
            for (int s = 0; s < 2; ++s) fx.copyFrom (s, 0, b, s, 0, n);

            p.processBlock (fx, midi);
            midi.clear();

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
    juce::AudioBuffer<float> temp, fx;
    juce::MidiBuffer midi;
    int blockSize = 512, trackCount = 0, busCount = 0, clipCounter = 0;
    juce::CriticalSection lock;
    double sampleRate = 44100.0;
    juce::int64 playSamples = 0;
    const float *inL = nullptr, *inR = nullptr; // device input for the block being rendered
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

    e.clear();
    return ok && e.tracks.empty() && e.buses.empty();
}
