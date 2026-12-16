#pragma once
#include "Engine.h"
#include "Fonts.h"

// Reverse Reverb: the region is reversed, run through a reverb, reversed again; the swell that builds up and ends
// just before the region becomes a new region. an optional rhythmic gate (tremolo / trance gate, not a threshold gate)
// is applied to that swell, locked to the project grid. nothing here touches the original audio.

inline const juce::StringArray revNotes { "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars" };
inline const juce::StringArray revRates { "1/4", "1/8", "1/8 T", "1/16", "1/16 T", "1/32", "1/32 T" };
inline const juce::StringArray revShapes { "Square", "Sine", "Ramp up", "Ramp down" };
inline const double revRateQuarters[] { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125, 1.0 / 12.0 };

struct RevParams
{
    // length of the swell
    bool useBeats = false;
    double seconds = 1.5;
    int note = 2;                // index into revNotes
    double bpm = 120.0;          // tempo for notes and the gate; the project tempo unless typed
    double barQuarters = 4.0;    // quarter notes in one bar of the project

    // reverb
    bool useVst = false;
    float room = 0.7f, damping = 0.5f, wet = 0.8f; // 0..1
    float preDelay = 0.0f;                         // ms: gap between the end of the swell and the region
    juce::PluginDescription vstDesc;
    juce::MemoryBlock vstState;

    // rhythmic gate: its speed goes from gateFrom at the start of the swell to gateTo at its end (accelerating or
    // slowing). the same value at both ends = a steady gate locked to the project grid
    bool gate = false;
    int gateFrom = 1, gateTo = 5; // notes: indexes into revRates (1/8 ... 1/32)
    double hzFrom = 2.0, hzTo = 12.0;
    int rate = 3;                // index into revRates (steady gate of older projects)
    bool useHz = false;
    double hz = 4.0;
    float depth = 1.0f;          // 0..1: how far it drops while closed
    float duty = 0.5f;           // 0..1: share of every cycle that is open
    int shape = 0;               // index into revShapes
    float attack = 2.0f, release = 20.0f; // ms
    float phase = 0.0f;          // 0..1 of a cycle
    bool steps = false;          // 16 steps, one per cycle
    bool pattern[16] { true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true };
};

// how a Reverse Reverb region was made: kept on the region so a double-click can open the settings again
struct RevSetup
{
    RevParams p;
    Clip origin;          // the region the swell was made from, as it was
    juce::File resultFile; // the audio file of the swell
};

struct RevOut
{
    juce::AudioBuffer<float> wet, dry; // the swell, and the origin region as heard
    double start = 0.0, rate = 44100.0, originOffset = 0.0; // swell start on the timeline; origin start after it
};

inline double revQuarters (const RevParams& p)
{
    static const double q[] { 0.25, 0.5, 1.0, 2.0 };
    if (p.note < 4) return q[juce::jlimit (0, 3, p.note)];
    return p.barQuarters * (p.note == 4 ? 1.0 : p.note == 5 ? 2.0 : 4.0);
}

inline double revSeconds (const RevParams& p)
{
    return juce::jmax (0.02, p.useBeats ? revQuarters (p) * 60.0 / juce::jmax (1.0, p.bpm) : p.seconds);
}

inline std::pair<double, double> revGateHz (const RevParams& p);

inline double revPeriod (const RevParams& p) // the steady gate's cycle (start speed)
{
    return 1.0 / juce::jmax (0.05, revGateHz (p).first);
}

inline double revNoteHz (const RevParams& p, int note)
{
    return 1.0 / juce::jmax (1.0e-3, revRateQuarters[juce::jlimit (0, 6, note)] * 60.0 / juce::jmax (1.0, p.bpm));
}

// gate speed (Hz) at the start and the end of the swell
inline std::pair<double, double> revGateHz (const RevParams& p)
{
    if (p.useHz) return { juce::jlimit (0.1, 40.0, p.hzFrom), juce::jlimit (0.1, 40.0, p.hzTo) };
    return { revNoteHz (p, p.gateFrom), revNoteHz (p, p.gateTo) };
}

// the ramping gate over a whole swell of n samples: the speed glides exponentially from the start value to the end value,
// and the cycles are counted back from the end, so the last cycle closes exactly where the region starts
inline void gateRampEnvelope (const RevParams& p, double rate, int n, float* out)
{
    const auto [f0, f1] = revGateHz (p);
    const float floorGain = 1.0f - juce::jlimit (0.0f, 1.0f, p.depth), duty = juce::jlimit (0.02f, 1.0f, p.duty);
    auto coef = [rate] (float ms) { return ms <= 0.01f ? 1.0f : 1.0f - (float) std::exp (-1.0 / ((double) ms * 0.001 * rate)); };
    const float up = coef (p.attack), down = coef (p.release);

    std::vector<double> phase ((size_t) juce::jmax (1, n)); // cycles left until the end, counted backwards
    double acc = 0.0;
    for (int i = n; --i >= 0;)
    {
        const double u = n > 1 ? (double) i / (double) (n - 1) : 1.0;
        acc += f0 * std::pow (f1 / f0, u) / rate;
        phase[(size_t) i] = acc;
    }

    float g = -1.0f;
    for (int i = 0; i < n; ++i)
    {
        const double cycle = -phase[(size_t) i] + (double) p.phase;
        const double whole = std::floor (cycle);
        const float frac = (float) (cycle - whole);
        const int step = (int) (((long long) whole % 16 + 16) % 16);
        float w = 0.0f;
        if ((! p.steps || p.pattern[step]) && frac < duty)
        {
            const float x = frac / duty;
            w = p.shape == 1 ? std::sin (juce::MathConstants<float>::pi * x) : p.shape == 2 ? x : p.shape == 3 ? 1.0f - x : 1.0f;
        }
        const float target = floorGain + (1.0f - floorGain) * w;
        if (g < 0.0f) g = target;
        g += (target - g) * (target > g ? up : down);
        out[i] = g;
    }
}

inline bool revGateRamps (const RevParams& p)
{
    return p.useHz ? std::abs (p.hzFrom - p.hzTo) > 1.0e-6 : p.gateFrom != p.gateTo;
}

// gain of the rhythmic gate for n samples that start t0 seconds on the timeline (so it stays on the grid)
inline void gateEnvelope (const RevParams& p, double t0, double rate, int n, float* out)
{
    const double period = revPeriod (p);
    const float floorGain = 1.0f - juce::jlimit (0.0f, 1.0f, p.depth), duty = juce::jlimit (0.02f, 1.0f, p.duty);
    auto coef = [rate] (float ms) { return ms <= 0.01f ? 1.0f : 1.0f - (float) std::exp (-1.0 / ((double) ms * 0.001 * rate)); };
    const float up = coef (p.attack), down = coef (p.release);

    float g = -1.0f;
    for (int i = 0; i < n; ++i)
    {
        const double cycle = (t0 + (double) i / rate) / period + (double) p.phase;
        const double whole = std::floor (cycle);
        const float frac = (float) (cycle - whole);
        const int step = (int) (((long long) whole % 16 + 16) % 16);

        float w = 0.0f;
        if ((! p.steps || p.pattern[step]) && frac < duty)
        {
            const float x = frac / duty;
            w = p.shape == 1 ? std::sin (juce::MathConstants<float>::pi * x) : p.shape == 2 ? x : p.shape == 3 ? 1.0f - x : 1.0f;
        }

        const float target = floorGain + (1.0f - floorGain) * w;
        if (g < 0.0f) g = target;
        g += (target - g) * (target > g ? up : down);
        out[i] = g;
    }
}

// the reverb on a stereo buffer, in place: the built-in one, or a VST3 effect (offline, in blocks)
// live: the plug-in instance whose window is open (its settings are used exactly as they are now); otherwise a fresh
// instance is made from the saved description and state
inline bool revProcess (const RevParams& p, juce::AudioBuffer<float>& b, double rate, juce::AudioPluginFormat* format,
                        juce::String& error, juce::AudioPluginInstance* live = nullptr)
{
    if (! p.useVst)
    {
        juce::Reverb reverb;
        reverb.setSampleRate (rate);
        juce::Reverb::Parameters rp;
        rp.roomSize = p.room;
        rp.damping = p.damping;
        rp.wetLevel = p.wet;
        rp.dryLevel = 0.0f;
        rp.width = 1.0f;
        rp.freezeMode = 0.0f;
        reverb.setParameters (rp);
        reverb.processStereo (b.getWritePointer (0), b.getWritePointer (1), b.getNumSamples());
        return true;
    }

    if (live == nullptr && (format == nullptr || p.vstDesc.name.isEmpty()))
    {
        error = tr ("Önce bir VST3 reverb seçin.");
        return false;
    }

    constexpr int block = 512;
    std::unique_ptr<juce::AudioPluginInstance> owned;
    if (live == nullptr)
    {
        if (! crash::guarded (tr ("Reverse Reverb plug-in'i oluşturuluyor: ") + p.vstDesc.name,
                              [&] { owned = format->createInstanceFromDescription (p.vstDesc, rate, block, error); }, &error))
            crash::abandon (owned);
        if (owned == nullptr) return false;
    }
    auto* plugin = live != nullptr ? live : owned.get();
    const juce::ScopedLock pluginLock (plugin->getCallbackLock());

    auto layout = plugin->getBusesLayout();
    if (! layout.inputBuses.isEmpty())  layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    if (! layout.outputBuses.isEmpty()) layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    plugin->setBusesLayout (layout);
    plugin->setRateAndBufferSizeDetails (rate, block);
    plugin->setNonRealtime (true);
    if (live == nullptr && p.vstState.getSize() > 0) plugin->setStateInformation (p.vstState.getData(), (int) p.vstState.getSize());
    plugin->prepareToPlay (rate, block);
    plugin->reset();
    struct Done { juce::AudioPluginInstance* p; ~Done() { p->setNonRealtime (false); p->reset(); } } done { plugin };

    const int n = b.getNumSamples(), lat = juce::jmax (0, plugin->getLatencySamples());
    const int blocks = (n + lat + block - 1) / block;
    const int channels = juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
    juce::AudioBuffer<float> work (channels, block), out (2, blocks * block);
    juce::MidiBuffer midi;

    for (int i = 0; i < blocks; ++i)
    {
        work.clear();
        const int from = i * block, count = juce::jmin (block, n - from);
        if (count > 0)
            for (int ch = 0; ch < 2; ++ch) work.copyFrom (ch, 0, b, ch, from, count);

        if (! processGuarded (*plugin, work, midi) || ! std::isfinite (work.getRMSLevel (0, 0, block)))
        {
            error = plugin->getName() + " failed while rendering.";
            return false;
        }
        midi.clear();
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, from, work, plugin->getTotalNumOutputChannels() > 1 ? ch : 0, 0, block);
    }

    for (int ch = 0; ch < 2; ++ch) b.copyFrom (ch, 0, out, ch, lat, n);
    return true;
}

// reverse the region, reverb it with room to ring, reverse again, keep the part before the region.
// that part builds up and ends (pre-delay ms) before the region starts; the gate is applied last
inline bool renderReverseReverb (const RevParams& p, const Clip& origin, juce::AudioPluginFormat* format, RevOut& out,
                                 juce::String& error, juce::AudioPluginInstance* live = nullptr)
{
    const double rate = origin.src->rate;
    Clip c = origin;
    c.start = 0.0;
    c.mute = false;
    out.rate = rate;
    out.dry = renderClips ({ c }, 0.0, c.total(), rate);

    const int n = out.dry.getNumSamples();
    const int tailS = juce::roundToInt (revSeconds (p) * rate);
    const int pd = juce::roundToInt ((double) p.preDelay * 0.001 * rate);
    const int total = n + tailS + pd;

    juce::AudioBuffer<float> b (2, total);
    b.clear();
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < n; ++i) b.setSample (ch, i, out.dry.getSample (ch, n - 1 - i));

    if (! revProcess (p, b, rate, format, error, live)) return false;

    // back to normal time; the reverb output is delayed by the pre-delay first, which leaves a gap before the region
    juce::AudioBuffer<float> r (2, total);
    r.clear();
    for (int ch = 0; ch < 2; ++ch)
        for (int j = 0; j + pd < total; ++j) r.setSample (ch, total - 1 - (j + pd), b.getSample (ch, j));

    double start = origin.start - (double) (tailS + pd) / rate;
    int skip = 0;
    if (start < 0.0)
    {
        skip = juce::roundToInt (-start * rate);
        start = 0.0;
    }
    const int len = tailS - skip;
    if (len < 64)
    {
        error = "There is no room before the region for the swell. Move the region later or use a shorter length.";
        return false;
    }

    out.wet.setSize (2, len);
    for (int ch = 0; ch < 2; ++ch) out.wet.copyFrom (ch, 0, r, ch, skip, len);
    out.start = start;
    out.originOffset = origin.start - start;

    const float peak = out.wet.getMagnitude (0, len);
    if (peak > 0.98f) out.wet.applyGain (0.98f / peak);

    if (p.gate)
    {
        std::vector<float> env ((size_t) len);
        if (revGateRamps (p)) gateRampEnvelope (p, rate, len, env.data()); // accelerating / slowing, ends on the region
        else gateEnvelope (p, start, rate, len, env.data());               // steady, on the project grid
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* x = out.wet.getWritePointer (ch);
            for (int i = 0; i < len; ++i) x[i] *= env[(size_t) i];
        }
    }

    out.wet.applyGainRamp (0, juce::jmin (len, (int) (0.003 * rate)), 0.0f, 1.0f); // no click where the swell starts
    return true;
}

// the swell builds up and ends where the region starts; the gate follows the grid; no room before the region is refused
inline bool revSelfTest()
{
    auto s = std::make_shared<Source>();
    s->audio.setSize (2, 22050);
    juce::Random rnd (1);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 22050; ++i) s->audio.setSample (ch, i, rnd.nextFloat() * 0.5f - 0.25f);

    Clip c;
    c.id = 1;
    c.src = s;
    c.start = 2.0;
    c.length = 0.5;

    RevParams p;
    p.seconds = 1.0;
    RevOut out;
    juce::String error;
    bool ok = renderReverseReverb (p, c, nullptr, out, error) && out.wet.getNumSamples() == 44100
           && std::abs (out.start - 1.0) < 1.0e-6 && std::abs (out.originOffset - 1.0) < 1.0e-6
           && out.wet.getRMSLevel (0, 39690, 4410) > 2.0f * out.wet.getRMSLevel (0, 0, 4410);

    p.gate = true; // 1/4 at 120 BPM: open for the first half of every 0.5 s
    p.rate = 0;
    p.gateFrom = p.gateTo = 0;
    p.depth = 1.0f;
    p.duty = 0.5f;
    p.attack = p.release = 0.0f;
    std::vector<float> env (44100);
    gateEnvelope (p, 0.0, 44100.0, 44100, env.data());
    ok = ok && env[1000] > 0.99f && env[16000] < 0.01f && env[24000] > 0.99f;

    // ramping gate: slow at the start, fast at the end, and a cycle closes at the very end
    p.gateFrom = 0;  // 1/4
    p.gateTo = 5;    // 1/32
    std::vector<float> ramp (44100);
    gateRampEnvelope (p, 44100.0, 44100, ramp.data());
    auto edges = [&ramp] (int from, int to) { int e = 0; for (int i = from + 1; i < to; ++i) e += (ramp[(size_t) i] > 0.5f) != (ramp[(size_t) i - 1] > 0.5f); return e; };
    ok = ok && edges (0, 11025) < edges (33075, 44100) && ramp[44099] < 0.01f;

    c.start = 0.0;
    return ok && ! renderReverseReverb (p, c, nullptr, out, error);
}

// --- project file ---

namespace revio
{
    using juce::var;

    inline var clipToVar (const Clip& c)
    {
        auto* o = new juce::DynamicObject();
        var v (o);
        o->setProperty ("file", c.original()->file.getFullPathName());
        o->setProperty ("start", c.start);
        o->setProperty ("offset", c.offset);
        o->setProperty ("length", c.length);
        o->setProperty ("span", c.span);
        o->setProperty ("fadeIn", c.fadeIn);
        o->setProperty ("fadeOut", c.fadeOut);
        o->setProperty ("curveIn", c.curveIn);
        o->setProperty ("curveOut", c.curveOut);
        o->setProperty ("gainDb", (double) c.gainDb);
        o->setProperty ("reverse", c.reverse);
        o->setProperty ("stretch", c.stretch);
        o->setProperty ("semis", (double) c.semis);
        o->setProperty ("name", c.name);
        return v;
    }

    inline bool clipFromVar (Engine& e, const var& v, Clip& c)
    {
        auto src = e.readSource (juce::File (v.getProperty ("file", var()).toString()));
        if (src == nullptr) return false;

        c = e.makeClip (src, 0.0);
        c.start = (double) v.getProperty ("start", 0.0);
        c.offset = (double) v.getProperty ("offset", 0.0);
        c.length = (double) v.getProperty ("length", 0.0);
        c.span = (double) v.getProperty ("span", 0.0);
        c.fadeIn = (double) v.getProperty ("fadeIn", 0.0);
        c.fadeOut = (double) v.getProperty ("fadeOut", 0.0);
        c.curveIn = (int) v.getProperty ("curveIn", 0);
        c.curveOut = (int) v.getProperty ("curveOut", 0);
        c.gainDb = (float) (double) v.getProperty ("gainDb", 0.0);
        c.reverse = (bool) v.getProperty ("reverse", false);
        c.stretch = juce::jlimit (0.25, 4.0, (double) v.getProperty ("stretch", 1.0));
        c.semis = (float) juce::jlimit (-24.0, 24.0, (double) v.getProperty ("semis", 0.0));
        c.name = v.getProperty ("name", "").toString();
        e.conform (c);
        return c.length > 0.0;
    }

    inline var toVar (const RevSetup& s)
    {
        const auto& p = s.p;
        auto* o = new juce::DynamicObject();
        var v (o);
        o->setProperty ("useBeats", p.useBeats);
        o->setProperty ("seconds", p.seconds);
        o->setProperty ("note", p.note);
        o->setProperty ("bpm", p.bpm);
        o->setProperty ("barQuarters", p.barQuarters);
        o->setProperty ("useVst", p.useVst);
        o->setProperty ("room", (double) p.room);
        o->setProperty ("damping", (double) p.damping);
        o->setProperty ("wet", (double) p.wet);
        o->setProperty ("preDelay", (double) p.preDelay);
        if (p.vstDesc.name.isNotEmpty())
        {
            o->setProperty ("vstDesc", p.vstDesc.createXml()->toString());
            o->setProperty ("vstState", p.vstState.toBase64Encoding());
        }
        o->setProperty ("gate", p.gate);
        o->setProperty ("gateFrom", p.gateFrom);
        o->setProperty ("gateTo", p.gateTo);
        o->setProperty ("hzFrom", p.hzFrom);
        o->setProperty ("hzTo", p.hzTo);
        o->setProperty ("rate", p.rate);
        o->setProperty ("useHz", p.useHz);
        o->setProperty ("hz", p.hz);
        o->setProperty ("depth", (double) p.depth);
        o->setProperty ("duty", (double) p.duty);
        o->setProperty ("shape", p.shape);
        o->setProperty ("attack", (double) p.attack);
        o->setProperty ("release", (double) p.release);
        o->setProperty ("phase", (double) p.phase);
        o->setProperty ("steps", p.steps);

        juce::String pattern;
        for (bool on : p.pattern) pattern << (on ? '1' : '0');
        o->setProperty ("pattern", pattern);
        o->setProperty ("origin", clipToVar (s.origin));
        return v;
    }

    // nullptr when the origin audio is missing: the region then plays but cannot be re-rendered
    inline std::shared_ptr<const RevSetup> fromVar (Engine& e, const var& v, const juce::File& resultFile)
    {
        if (! v.isObject()) return nullptr;

        auto s = std::make_shared<RevSetup>();
        if (! clipFromVar (e, v.getProperty ("origin", var()), s->origin)) return nullptr;
        s->resultFile = resultFile;

        auto& p = s->p;
        p.useBeats = (bool) v.getProperty ("useBeats", false);
        p.seconds = juce::jlimit (0.05, 10.0, (double) v.getProperty ("seconds", 1.5));
        p.note = juce::jlimit (0, 6, (int) v.getProperty ("note", 2));
        p.bpm = juce::jlimit (20.0, 300.0, (double) v.getProperty ("bpm", 120.0));
        p.barQuarters = juce::jmax (1.0, (double) v.getProperty ("barQuarters", 4.0));
        p.useVst = (bool) v.getProperty ("useVst", false);
        p.room = (float) (double) v.getProperty ("room", 0.7);
        p.damping = (float) (double) v.getProperty ("damping", 0.5);
        p.wet = (float) (double) v.getProperty ("wet", 0.8);
        p.preDelay = (float) (double) v.getProperty ("preDelay", 0.0);
        if (auto xml = juce::parseXML (v.getProperty ("vstDesc", var()).toString()))
            p.vstDesc.loadFromXml (*xml);
        p.vstState.fromBase64Encoding (v.getProperty ("vstState", var()).toString());
        p.gate = (bool) v.getProperty ("gate", false);
        p.rate = juce::jlimit (0, 6, (int) v.getProperty ("rate", 3));
        p.useHz = (bool) v.getProperty ("useHz", false);
        p.hz = juce::jlimit (0.1, 40.0, (double) v.getProperty ("hz", 4.0));
        // older projects had one steady speed: both ends get it
        p.gateFrom = juce::jlimit (0, 6, (int) v.getProperty ("gateFrom", p.rate));
        p.gateTo = juce::jlimit (0, 6, (int) v.getProperty ("gateTo", p.rate));
        p.hzFrom = juce::jlimit (0.1, 40.0, (double) v.getProperty ("hzFrom", p.hz));
        p.hzTo = juce::jlimit (0.1, 40.0, (double) v.getProperty ("hzTo", p.hz));
        p.depth = (float) (double) v.getProperty ("depth", 1.0);
        p.duty = (float) (double) v.getProperty ("duty", 0.5);
        p.shape = juce::jlimit (0, 3, (int) v.getProperty ("shape", 0));
        p.attack = (float) (double) v.getProperty ("attack", 2.0);
        p.release = (float) (double) v.getProperty ("release", 20.0);
        p.phase = (float) (double) v.getProperty ("phase", 0.0);
        p.steps = (bool) v.getProperty ("steps", false);

        const auto pattern = v.getProperty ("pattern", var()).toString();
        for (int i = 0; i < 16 && i < pattern.length(); ++i) p.pattern[i] = pattern[i] == '1';
        return s;
    }
}
