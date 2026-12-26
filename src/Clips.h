#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

// audio regions and everything that shapes their sound. a file's audio is never changed:
// gain, fades and looping are applied while mixing; reverse, stretch and pitch make a copy in memory

// decoded audio, shared by every region that uses it
struct Source
{
    juce::AudioBuffer<float> audio;
    double rate = 44100.0;
    juce::File file;
    juce::String name;
    double seconds() const { return audio.getNumSamples() / rate; }
};

struct RevSetup; // Reverse Reverb settings, see ReverseReverb.h

// the Event FX of a region as plain data: copied with the region and saved in the project. two separate chains with no
// slot limit: chain 0 runs before the channel strip (only the region's sound), chain 1 after it (the channel's signal
// while the region plays). each chain can be switched off as a whole
struct EventSetup
{
    struct Slot { juce::PluginDescription desc; juce::MemoryBlock state; bool bypass = false; }; // empty desc.name = empty slot
    std::vector<Slot> chain[2];
    bool off[2] { false, false };

    bool empty (int k) const
    {
        for (auto& s : chain[k]) if (s.desc.name.isNotEmpty()) return false;
        return true;
    }
};

struct EventRuntime; // the live plug-ins of such a chain, see Engine.h
struct MidiData;     // the notes of a MIDI region, see Midi.h

// a region: seconds on the timeline, seconds into the source, duration
struct Clip
{
    int id = 0;
    std::shared_ptr<const Source> src;  // what plays
    double start = 0.0, offset = 0.0, length = 0.0;
    std::shared_ptr<const Source> orig; // the file's own audio, when src is a processed copy
    juce::String name;                  // empty = the file's name
    juce::String tag;                   // analysis label ("128 BPM · F# min"), shown after the name
    juce::Colour colour { 0x00000000 }; // transparent = the track's colour
    double span = 0.0;                  // looped: total duration on the timeline; 0 = no loop
    double fadeIn = 0.0, fadeOut = 0.0, stretch = 1.0;
    float gainDb = 0.0f, semis = 0.0f;
    int curveIn = 0, curveOut = 0;
    bool reverse = false, mute = false, lock = false;
    bool speedIn = false, speedOut = false; // fade in = tape speeding up from a stop, fade out = tape stop
    std::shared_ptr<const RevSetup> rev; // only on a Reverse Reverb region: how to render it again
    std::shared_ptr<const EventSetup> fx; // Event FX: the chain that only this region's sound passes through
    std::shared_ptr<EventRuntime> run;    // its live plug-ins; the engine sets this, a copy of a region never shares them
    juce::MemoryBlock melodyneState;      // Melodyne ARA plug-in state (pitch, timing, vibrato edits); saved with the project
    juce::MemoryBlock melodyneArchive;    // Melodyne ARA document archive (the edits themselves); saved with the project
    std::shared_ptr<const MidiData> midi; // a MIDI region (src is then silent); never changed in place, edits make a new one

    bool looped() const { return span > length; }
    double total() const { return juce::jmax (length, span); }
    double end() const { return start + total(); }
    std::shared_ptr<const Source> original() const { return orig != nullptr ? orig : src; }
    juce::String title() const { return name.isNotEmpty() ? name : src->name; }
};

// true if the region has an Event FX plug-in; `active` = at least one that is not bypassed
inline bool hasFx (const Clip& c, bool active = false)
{
    if (c.fx != nullptr)
        for (int k = 0; k < 2; ++k)
            for (auto& s : c.fx->chain[k])
                if (s.desc.name.isNotEmpty() && ! (active && (s.bypass || c.fx->off[k]))) return true;
    return false;
}

inline const juce::StringArray fadeCurves { "Linear", "Equal Power", "S-Curve", "Exponential", "Logaritmik" };

inline float fadeShape (int curve, double x)
{
    const float f = (float) juce::jlimit (0.0, 1.0, x), pi = juce::MathConstants<float>::pi;
    if (curve == 1) return std::sin (f * pi * 0.5f);
    if (curve == 2) return 0.5f - 0.5f * std::cos (f * pi);
    if (curve == 3) return f * f;
    if (curve == 4) return std::log10 (1.0f + 9.0f * f); // fast start, slow end
    return f;
}

// seconds into the region's audio (after the offset) for t seconds into the region on the timeline. normally the same;
// a looped region wraps; Speed Down slows the tape to a stop over the fade out (the pitch falls with it), Speed Up
// starts from a stop over the fade in. both keep the rest of the region in time
inline double clipSourceTime (const Clip& c, double t)
{
    if (c.looped()) return std::fmod (t, c.length);
    if (c.speedOut && c.fadeOut > 0.0 && t > c.total() - c.fadeOut)
    {
        const double base = c.total() - c.fadeOut, u = juce::jmin (1.0, (t - base) / c.fadeOut);
        return base + c.fadeOut * (u - 0.5 * u * u); // speed 1 - u
    }
    if (c.speedIn && c.fadeIn > 0.0 && t < c.fadeIn)
    {
        const double u = juce::jmax (0.0, t / c.fadeIn);
        return c.fadeIn * 0.5 * (1.0 + u * u); // speed u; meets the normal position at the end of the fade
    }
    return t;
}

// gain of the region `rel` seconds after its start
inline float clipEnvelope (const Clip& c, double rel, float gain)
{
    if (c.fadeIn > 0.0 && rel < c.fadeIn) gain *= fadeShape (c.curveIn, rel / c.fadeIn);
    if (c.fadeOut > 0.0 && c.total() - rel < c.fadeOut) gain *= fadeShape (c.curveOut, (c.total() - rel) / c.fadeOut);
    return gain;
}

// adds one region into out[2][n], whose first sample is number s0 on the timeline; no allocation
inline void mixClip (const Clip& c, float* const* out, int n, juce::int64 s0, double sampleRate)
{
    if (c.mute || c.src == nullptr || c.length <= 0.0) return;
    const auto& src = *c.src;
    const int len = src.audio.getNumSamples();
    if (len < 1) return;

    const double startS = c.start * sampleRate, totalS = c.total() * sampleRate;
    const int i0 = (int) std::max<juce::int64> (0, (juce::int64) std::floor (startS) - s0);
    const int i1 = (int) std::min<juce::int64> (n, (juce::int64) std::ceil (startS + totalS) - s0);
    if (i0 >= i1) return;

    const float gain = juce::Decibels::decibelsToGain (c.gainDb, -100.0f);
    const float* in[2] { src.audio.getReadPointer (0), src.audio.getReadPointer (1) };

    for (int i = i0; i < i1; ++i)
    {
        const double rel = (double) (s0 + i) - startS;
        if (rel < 0.0 || rel >= totalS) continue;

        const double t = rel / sampleRate;
        const double sp = (c.offset + clipSourceTime (c, t)) * src.rate;
        const int a = (int) sp;
        if (a < 0 || a >= len) continue;
        const int b = juce::jmin (a + 1, len - 1);
        const float f = (float) (sp - a), g = clipEnvelope (c, t, gain);
        for (int ch = 0; ch < 2; ++ch)
            out[ch][i] += g * (in[ch][a] + f * (in[ch][b] - in[ch][a]));
    }
}

// the regions as they sound between two times
inline juce::AudioBuffer<float> renderClips (const std::vector<Clip>& clips, double from, double to, double rate)
{
    juce::AudioBuffer<float> out (2, juce::jmax (1, juce::roundToInt ((to - from) * rate)));
    out.clear();
    for (auto c : clips)
    {
        c.start -= from;
        mixClip (c, out.getArrayOfWritePointers(), out.getNumSamples(), 0, rate);
    }
    return out;
}

// WSOLA time stretch: the result is k times as long at the same pitch
inline juce::AudioBuffer<float> stretchAudio (const juce::AudioBuffer<float>& in, double k)
{
    constexpr int frame = 2048, hop = 1024, seek = 512;
    const int len = in.getNumSamples(), outLen = juce::jmax (1, juce::roundToInt (len * k));
    juce::AudioBuffer<float> out (2, outLen);
    out.clear();

    std::vector<float> mono ((size_t) len);
    for (int i = 0; i < len; ++i) mono[(size_t) i] = in.getSample (0, i) + in.getSample (1, i);
    auto at = [&mono, len] (int i) { return i >= 0 && i < len ? mono[(size_t) i] : 0.0f; };

    int prev = 0;
    for (int m = 0; m * hop < outLen; ++m)
    {
        int pos = (int) (m * hop / k);
        if (m > 0) // the offset that continues the last frame best
        {
            float best = -1.0e30f;
            int bestPos = pos;
            for (int d = -seek; d <= seek; d += 2)
            {
                float dot = 0.0f, energy = 1.0e-9f;
                for (int i = 0; i < hop; i += 4)
                {
                    const float x = at (pos + d + i);
                    dot += x * at (prev + hop + i);
                    energy += x * x;
                }
                if (const float score = dot / std::sqrt (energy); score > best) { best = score; bestPos = pos + d; }
            }
            pos = bestPos;
        }

        for (int i = 0; i < frame && m * hop + i < outLen; ++i)
        {
            if (pos + i < 0 || pos + i >= len) continue;
            const float w = m == 0 && i < hop ? 1.0f
                                              : 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / frame);
            for (int ch = 0; ch < 2; ++ch) out.addSample (ch, m * hop + i, w * in.getSample (ch, pos + i));
        }
        prev = pos;
    }
    return out;
}

// shortcut: processes the whole source on the message thread; long files take a moment
inline juce::AudioBuffer<float> processAudio (const juce::AudioBuffer<float>& in, bool reverse, double stretch, float semis)
{
    juce::AudioBuffer<float> b;
    b.makeCopyOf (in);
    if (reverse) b.reverse (0, b.getNumSamples());

    const double pitch = std::pow (2.0, semis / 12.0), k = stretch * pitch;
    if (std::abs (k - 1.0) > 1.0e-6) b = stretchAudio (b, k);
    if (std::abs (pitch - 1.0) < 1.0e-6) return b;

    // resampling by `pitch` shifts the pitch and brings the length back to in * stretch
    const int len = b.getNumSamples(), outLen = juce::jmax (1, juce::roundToInt (in.getNumSamples() * stretch));
    juce::AudioBuffer<float> out (2, outLen);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < outLen; ++i)
        {
            const double p = i * pitch;
            const int a = juce::jmin ((int) p, len - 1), next = juce::jmin (a + 1, len - 1);
            const float f = (float) (p - (int) p);
            out.setSample (ch, i, b.getSample (ch, a) + f * (b.getSample (ch, next) - b.getSample (ch, a)));
        }
    return out;
}

// times (seconds into the source) where the level jumps, between two source times
inline std::vector<double> findTransients (const Source& s, double from, double to)
{
    std::vector<double> found;
    const int step = juce::jmax (1, (int) (s.rate * 0.005)), end = juce::jmin (s.audio.getNumSamples(), (int) (to * s.rate));
    std::vector<float> past (10, 0.0f);
    size_t n = 0;
    for (int i = juce::jmax (0, (int) (from * s.rate)); i + step <= end; i += step, ++n)
    {
        float energy = 0.0f, average = 0.0f;
        for (int k = i; k < i + step; ++k)
        {
            const float x = 0.5f * (s.audio.getSample (0, k) + s.audio.getSample (1, k));
            energy += x * x / (float) step;
        }
        for (float p : past) average += p / (float) past.size();
        const double t = i / s.rate;
        if (energy > 4.0f * average + 1.0e-4f && (found.empty() || t - found.back() > 0.08)) found.push_back (t);
        past[n % past.size()] = energy;
    }
    return found;
}

// splits the region with this id at timeline time t; false if t is not inside it (looped regions: flatten first)
inline bool splitClip (std::vector<Clip>& clips, int id, double t, int newId)
{
    for (auto& c : clips)
        if (c.id == id)
        {
            if (c.looped() || t <= c.start + 1.0e-4 || t >= c.end() - 1.0e-4) return false;
            Clip right = c;
            right.id = newId;
            right.start = t;
            right.offset = c.offset + (t - c.start);
            right.length = c.end() - t;
            right.span = c.span = 0.0;
            right.fadeIn = c.fadeOut = 0.0;
            right.fadeOut = juce::jmin (right.fadeOut, right.length);
            c.length = t - c.start;
            c.fadeIn = juce::jmin (c.fadeIn, c.length);
            clips.push_back (right); // invalidates c
            return true;
        }
    return false;
}

// turns a looped region into one region per repeat; returns their ids
inline std::vector<int> flattenLoop (std::vector<Clip>& clips, int id, const std::function<int()>& nextId)
{
    for (size_t i = 0; i < clips.size(); ++i)
        if (clips[i].id == id)
        {
            const Clip c = clips[i];
            if (! c.looped()) return { id };
            std::vector<Clip> parts;
            for (int k = 0; k * c.length < c.span - 1.0e-6; ++k)
            {
                Clip p = c;
                p.id = k == 0 ? id : nextId();
                p.start = c.start + k * c.length;
                p.length = juce::jmin (c.length, c.span - k * c.length);
                p.span = 0.0;
                if (k > 0) p.fadeIn = 0.0;
                if ((k + 1) * c.length < c.span - 1.0e-6) p.fadeOut = 0.0;
                parts.push_back (p);
            }
            std::vector<int> ids;
            for (auto& p : parts) ids.push_back (p.id);
            clips.erase (clips.begin() + (std::ptrdiff_t) i);
            clips.insert (clips.end(), parts.begin(), parts.end());
            return ids;
        }
    return {};
}

// Strip Silence: the parts of `audio` that are sound, as (start, end) in seconds. a gap is where the level stays under
// the threshold for at least minSilence; every sound keeps `pre` before it and `post` after it, so word starts, breaths
// and tails are not cut. a gap that the padding closes is no gap
inline std::vector<std::pair<double, double>> findSounds (const juce::AudioBuffer<float>& audio, double rate, float thresholdDb,
                                                         double minSilence, double pre, double post)
{
    const int n = audio.getNumSamples(), win = juce::jmax (1, (int) (rate * 0.01)), hop = juce::jmax (1, win / 2);
    const float limit = juce::Decibels::decibelsToGain (thresholdDb);
    std::vector<std::pair<double, double>> loud; // windows over the threshold, merged
    for (int i = 0; i < n; i += hop)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            peak = juce::jmax (peak, audio.getMagnitude (ch, i, juce::jmin (win, n - i)));
        if (peak < limit) continue;
        const double a = i / rate, b = juce::jmin (n, i + win) / rate;
        if (! loud.empty() && a - loud.back().second < minSilence) loud.back().second = b; // gap too short: same sound
        else loud.push_back ({ a, b });
    }

    std::vector<std::pair<double, double>> keep;
    const double total = n / rate;
    for (auto [a, b] : loud)
    {
        a = juce::jmax (0.0, a - pre);
        b = juce::jmin (total, b + post);
        if (! keep.empty() && a <= keep.back().second) keep.back().second = juce::jmax (keep.back().second, b);
        else keep.push_back ({ a, b });
    }
    return keep;
}

inline bool clipSelfTest()
{
    auto s = std::make_shared<Source>();
    s->audio.setSize (2, 44100);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 44100; ++i)
            s->audio.setSample (ch, i, i < 22050 ? 0.0f : 0.5f * std::sin (0.05f * (float) i));

    Clip c;
    c.id = 1;
    c.src = s;
    c.length = 1.0;
    c.fadeIn = 0.5;
    c.span = 2.5;
    std::vector<Clip> list { c };
    int next = 1;
    const auto ids = flattenLoop (list, 1, [&next] { return ++next; });
    bool ok = ids.size() == 3 && std::abs (list.back().length - 0.5) < 1.0e-9;

    ok = ok && processAudio (s->audio, false, 1.5, 0.0f).getNumSamples() == 66150;
    ok = ok && processAudio (s->audio, false, 1.0, 7.0f).getNumSamples() == 44100;
    ok = ok && processAudio (s->audio, true, 1.0, 0.0f).getSample (0, 44099) == s->audio.getSample (0, 0);
    const auto hits = findTransients (*s, 0.0, 1.0);
    ok = ok && hits.size() == 1 && std::abs (hits[0] - 0.5) < 0.02;

    c.span = 0.0;
    c.mute = true;
    ok = ok && renderClips ({ c }, 0.0, 1.0, 44100.0).getMagnitude (0, 44100) == 0.0f;

    // tape stop: normal speed into the fade, slowing to a stop; half the fade's audio is played. speed up meets the
    // normal position at the end of the fade
    c.mute = false;
    c.fadeIn = 0.0;
    c.fadeOut = 0.4;
    c.speedOut = true;
    ok = ok && std::abs (clipSourceTime (c, 0.6) - 0.6) < 1.0e-9 && std::abs (clipSourceTime (c, 1.0) - 0.8) < 1.0e-9
            && clipSourceTime (c, 0.9) > clipSourceTime (c, 0.8);
    c.speedOut = false;
    c.fadeIn = 0.2;
    c.speedIn = true;
    ok = ok && std::abs (clipSourceTime (c, 0.2) - 0.2) < 1.0e-9 && std::abs (clipSourceTime (c, 0.0) - 0.1) < 1.0e-9;
    for (int curve = 0; curve < fadeCurves.size(); ++curve)
        ok = ok && std::abs (fadeShape (curve, 0.0)) < 1.0e-6f && std::abs (fadeShape (curve, 1.0) - 1.0f) < 1.0e-4f;

    // strip silence: two bursts 1 s apart are two sounds; a 50 ms gap is not a gap
    juce::AudioBuffer<float> words (2, 44100 * 3);
    words.clear();
    auto burst = [&words] (double from, double to)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = (int) (from * 44100); i < (int) (to * 44100); ++i) words.setSample (ch, i, 0.5f * std::sin (0.1f * (float) i));
    };
    burst (0.5, 0.8);
    burst (0.85, 1.0);
    burst (2.0, 2.3);
    const auto parts = findSounds (words, 44100.0, -40.0f, 0.2, 0.02, 0.05);
    ok = ok && parts.size() == 2 && std::abs (parts[0].first - 0.48) < 0.02 && parts[0].second > 1.0 && parts[0].second < 1.1
            && std::abs (parts[1].first - 1.98) < 0.02;
    return ok;
}
