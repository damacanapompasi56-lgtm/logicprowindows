#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <cmath>

// BPM and key of a piece of audio (the whole of it).
//
// tempo: an onset-strength curve from the spectral flux of a log-magnitude STFT (hop ~11.6 ms), its autocorrelation over
// 40..240 BPM, then a beat-grid search: for each candidate tempo the best phase is found and the onset strength at the
// predicted beats is summed over the whole file; the tempo is refined to 0.01 BPM the same way. half / double / 2:3
// candidates are scored too and reported as alternatives; a mild prior around 120 BPM settles the octave.
// key: a chroma vector (energy per pitch class, 55 Hz - 5 kHz, whole file) correlated with the 24 Krumhansl-Schmuckler
// major / minor profiles; the relative key and the runner-up are alternatives.
// confidence (0..1): how clearly the winner beats the rest, and how periodic / how tonal the material is.
namespace analysis
{
    struct Candidate { double bpm = 0.0; float score = 0.0f; juce::String why; };

    struct Result
    {
        double bpm = 0.0;
        float bpmConfidence = 0.0f;
        std::vector<Candidate> bpmAlternatives;

        int key = -1;            // 0..11 = C..B
        bool minor = false;
        float keyConfidence = 0.0f;
        std::vector<std::pair<juce::String, float>> keyAlternatives;

        bool ok() const { return bpm > 0.0; }
    };

    inline const char* const pitchNames[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    inline juce::String keyName (int key, bool minor)
    {
        if (key < 0) return "?";
        return juce::String (pitchNames[key % 12]) + (minor ? " min" : " maj");
    }

    // mono mix
    inline std::vector<float> mono (const juce::AudioBuffer<float>& b)
    {
        std::vector<float> m ((size_t) b.getNumSamples(), 0.0f);
        const int chs = juce::jmax (1, b.getNumChannels());
        for (int c = 0; c < b.getNumChannels(); ++c)
            juce::FloatVectorOperations::addWithMultiply (m.data(), b.getReadPointer (c), 1.0f / (float) chs, b.getNumSamples());
        return m;
    }

    // magnitude spectra of a mono signal; calls f (frameIndex, magnitudes[size/2]) per frame
    template <typename F>
    void stft (const std::vector<float>& x, int order, int hop, F&& f)
    {
        const int size = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> window ((size_t) size), buf ((size_t) size * 2);
        for (int i = 0; i < size; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) size);
        std::vector<float> mag ((size_t) size / 2);
        int frame = 0;
        for (size_t start = 0; start + (size_t) size <= x.size() + (size_t) size / 2; start += (size_t) hop, ++frame)
        {
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < size; ++i)
            {
                const size_t k = start + (size_t) i;
                buf[(size_t) i] = k < x.size() ? x[k] * window[(size_t) i] : 0.0f;
            }
            fft.performFrequencyOnlyForwardTransform (buf.data(), true);
            std::copy (buf.begin(), buf.begin() + size / 2, mag.begin());
            f (frame, mag);
        }
    }

    // --- tempo ---

    // onset strength per hop: spectral flux of log magnitude, minus its local mean, rectified
    inline std::vector<float> onsetCurve (const std::vector<float>& x, double rate, double& frameRate, double topHz = 8000.0)
    {
        const int order = rate > 60000.0 ? 12 : 11, size = 1 << order, hop = size / 4;
        frameRate = rate / hop;
        const int maxBin = juce::jmax (2, juce::jmin (size / 2, (int) (topHz / rate * size)));
        std::vector<float> prev ((size_t) size / 2, 0.0f), flux;
        stft (x, order, hop, [&] (int, const std::vector<float>& mag)
        {
            float sum = 0.0f;
            for (int k = 1; k < maxBin; ++k)
            {
                const float v = std::log1p (1000.0f * mag[(size_t) k]);
                sum += juce::jmax (0.0f, v - prev[(size_t) k]);
                prev[(size_t) k] = v;
            }
            flux.push_back (sum);
        });
        // remove the slowly varying part (local mean over ~0.4 s), keep the peaks
        const int w = juce::jmax (1, (int) (0.2 * frameRate));
        std::vector<float> out (flux.size(), 0.0f);
        double run = 0.0;
        std::vector<double> prefix (flux.size() + 1, 0.0);
        for (size_t i = 0; i < flux.size(); ++i) prefix[i + 1] = prefix[i] + flux[i];
        juce::ignoreUnused (run);
        for (size_t i = 0; i < flux.size(); ++i)
        {
            const size_t a = i > (size_t) w ? i - (size_t) w : 0, b = juce::jmin (flux.size(), i + (size_t) w + 1);
            const double mean = (prefix[b] - prefix[a]) / (double) (b - a);
            out[i] = (float) juce::jmax (0.0, (double) flux[i] - mean);
        }
        float peak = 0.0f;
        for (auto v : out) peak = juce::jmax (peak, v);
        if (peak > 0.0f) for (auto& v : out) v /= peak;
        return out;
    }

    // linear interpolation of the onset curve at a fractional frame
    inline float at (const std::vector<float>& o, double i)
    {
        if (i < 0.0) return 0.0f;
        const size_t k = (size_t) i;
        if (k + 1 >= o.size()) return 0.0f;
        const float f = (float) (i - (double) k);
        return o[k] * (1.0f - f) + o[k + 1] * f;
    }

    // how well a beat grid of this tempo fits the whole curve: the best phase's mean onset strength at the beats
    // (with a little weight on the half beats) — and that phase
    inline float gridScore (const std::vector<float>& o, double frameRate, double bpm, double* bestPhase = nullptr, double half = 0.25)
    {
        const double period = frameRate * 60.0 / bpm;
        const int phases = juce::jmax (8, (int) std::ceil (period * 2.0));
        float best = 0.0f;
        for (int p = 0; p < phases; ++p)
        {
            const double phase = period * p / phases;
            double sum = 0.0;
            int n = 0;
            for (double t = phase; t < (double) o.size() - 1; t += period, ++n)
                sum += at (o, t) + half * at (o, t + period * 0.5);
            const float s = n > 0 ? (float) (sum / n) : 0.0f;
            if (s > best) { best = s; if (bestPhase != nullptr) *bestPhase = phase; }
        }
        return best;
    }

    // a mild preference for 70..180 BPM (log-normal around 120): only to choose between octaves
    inline float prior (double bpm) { const double d = std::log2 (bpm / 120.0); return (float) std::exp (-0.5 * d * d / (0.9 * 0.9)); }

    inline void tempo (const std::vector<float>& x, double rate, Result& r)
    {
        double fr = 0.0;
        const auto o = onsetCurve (x, rate, fr);
        if (o.size() < (size_t) (fr * 3.0)) return; // under ~3 s: too short to say

        // autocorrelation over 40..240 BPM
        const int lagMin = (int) std::floor (fr * 60.0 / 240.0), lagMax = (int) std::ceil (fr * 60.0 / 40.0);
        std::vector<double> ac ((size_t) lagMax + 2, 0.0);
        for (int lag = lagMin; lag <= lagMax; ++lag)
        {
            double s = 0.0;
            for (size_t i = (size_t) lag; i < o.size(); ++i) s += o[i] * o[i - (size_t) lag];
            ac[(size_t) lag] = s / (double) (o.size() - (size_t) lag);
        }

        // candidates: the strongest autocorrelation peaks
        std::vector<std::pair<double, double>> peaks; // (bpm, strength)
        for (int lag = lagMin + 1; lag < lagMax; ++lag)
            if (ac[(size_t) lag] > ac[(size_t) lag - 1] && ac[(size_t) lag] >= ac[(size_t) lag + 1])
            {
                const double a = ac[(size_t) lag - 1], b = ac[(size_t) lag], c = ac[(size_t) lag + 1];
                const double d = (a - c) / (2.0 * (a - 2.0 * b + c) + 1.0e-12); // parabolic peak
                peaks.push_back ({ fr * 60.0 / (lag + juce::jlimit (-0.5, 0.5, d)), b });
            }
        std::sort (peaks.begin(), peaks.end(), [] (auto& p, auto& q) { return p.second > q.second; });
        if (peaks.size() > 8) peaks.resize (8);
        if (peaks.empty()) return;

        // each candidate and its octave relatives scored on the beat grid; the tempo refined to 0.01 BPM
        auto refine = [&] (double bpm)
        {
            double best = bpm;
            float bestS = gridScore (o, fr, bpm);
            for (double step : { 0.5, 0.1, 0.02, 0.01 })
            {
                const double centre = best;
                for (int k = -5; k <= 5; ++k)
                {
                    const double b = centre + k * step;
                    if (b < 30.0 || b > 300.0) continue;
                    const float s = gridScore (o, fr, b);
                    if (s > bestS) { bestS = s; best = b; }
                }
            }
            return std::make_pair (best, bestS);
        };

        std::vector<Candidate> all;
        for (auto& [bpm, strength] : peaks)
            for (double m : { 1.0, 0.5, 2.0, 2.0 / 3.0, 1.5 })
            {
                const double b = bpm * m;
                if (b < 40.0 || b > 240.0) continue;
                bool seen = false;
                for (auto& c : all) seen = seen || std::abs (c.bpm - b) / b < 0.02;
                if (seen) continue;
                auto [fine, s] = refine (b);
                all.push_back ({ fine, s, {} });
            }
        if (all.empty()) return;

        // the winner: grid fit times the prior. a faster octave must fit nearly as well to win (its beats are a subset)
        auto total = [] (const Candidate& c) { return c.score * (0.55f + 0.45f * prior (c.bpm)); };
        std::sort (all.begin(), all.end(), [&] (auto& a, auto& b) { return total (a) > total (b); });
        auto best = all.front();

        // octave check on the low band (kick / bass): if the half-beats carry as much low energy as the beats, the
        // pulse is twice as fast (drum & bass at 174 rather than 87); if every other beat is empty, half as fast
        double frLow = 0.0;
        const auto low = onsetCurve (x, rate, frLow, 180.0);
        for (int pass = 0; pass < 2; ++pass)
        {
            const float sW = gridScore (low, frLow, best.bpm, nullptr, 0.0), sD = gridScore (low, frLow, best.bpm * 2.0, nullptr, 0.0);
            if (best.bpm * 2.0 <= 220.0 && sW > 0.05f && sD > 0.8f * sW)
            {
                auto [fine, s] = refine (best.bpm * 2.0);
                best = { fine, s, {} };
            }
            else break;
        }
        r.bpm = std::round (best.bpm * 100.0) / 100.0;

        // confidence: periodicity (best grid fit against a random grid's) and the margin over the next distinct tempo
        double randomFit = 0.0;
        for (double b = 41.3; b < 240.0; b += 7.77) randomFit += gridScore (o, fr, b);
        randomFit /= std::floor ((240.0 - 41.3) / 7.77) + 1.0;
        const float periodic = juce::jlimit (0.0f, 1.0f, (float) ((best.score - randomFit) / (best.score + 1.0e-9)) * 1.6f);
        float margin = 1.0f;
        for (size_t i = 1; i < all.size(); ++i)
        {
            const double ratio = all[i].bpm / best.bpm;
            const bool octave = std::abs (ratio - 0.5) < 0.02 || std::abs (ratio - 2.0) < 0.04 || std::abs (ratio - 1.5) < 0.03
                             || std::abs (ratio - 2.0 / 3.0) < 0.02;
            if (! octave) { margin = juce::jlimit (0.0f, 1.0f, 1.0f - total (all[i]) / total (best)); break; }
        }
        // too few events to establish a pulse (a few hits in a short region): say so through the confidence
        int events = 0;
        for (size_t i = 1; i + 1 < o.size(); ++i) if (o[i] > 0.3f && o[i] >= o[i - 1] && o[i] > o[i + 1]) ++events;
        const float enough = juce::jlimit (0.0f, 1.0f, (float) events / 16.0f);
        r.bpmConfidence = juce::jlimit (0.0f, 1.0f, (0.65f * periodic + 0.35f * juce::jmin (1.0f, margin * 2.5f)) * enough);

        // alternatives: half, double, and the next distinct candidates
        auto add = [&] (double b, const juce::String& why)
        {
            if (b < 30.0 || b > 300.0) return;
            for (auto& c : r.bpmAlternatives) if (std::abs (c.bpm - b) < 0.05) return;
            if (std::abs (b - r.bpm) < 0.05) return;
            r.bpmAlternatives.push_back ({ std::round (b * 100.0) / 100.0, gridScore (o, fr, b) / (best.score + 1.0e-9f), why });
        };
        add (r.bpm / 2.0, juce::String::fromUTF8 ("yarı tempo"));
        add (r.bpm * 2.0, juce::String::fromUTF8 ("çift tempo"));
        for (size_t i = 1; i < all.size() && r.bpmAlternatives.size() < 4; ++i)
            add (all[i].bpm, juce::String::fromUTF8 ("başka aday"));
    }

    // --- key ---

    inline void key (const std::vector<float>& x, double rate, Result& r)
    {
        const int order = 13, size = 1 << order; // 8192: ~5 Hz bins at 44.1 kHz, enough for the low notes
        std::array<double, 12> chroma {};
        const double binHz = rate / size;
        // per bin: its pitch class and weight (a triangle around the nearest semitone), from 55 Hz to 5 kHz
        std::vector<std::pair<int, float>> map ((size_t) size / 2, { -1, 0.0f });
        for (int k = 1; k < size / 2; ++k)
        {
            const double f = k * binHz;
            if (f < 55.0 || f > 5000.0) continue;
            const double midi = 69.0 + 12.0 * std::log2 (f / 440.0);
            const double off = midi - std::round (midi);
            map[(size_t) k] = { ((int) std::lround (midi) % 12 + 12) % 12, (float) juce::jmax (0.0, 1.0 - std::abs (off) * 2.0) };
        }
        // energy per semitone (midi 24..120), then a harmonic salience: a note is credited with the energy of its own
        // harmonics, so the fundamentals stand out and a chord's fifths and octaves do not pull the key to the dominant
        std::vector<int> midiOf ((size_t) size / 2, -1);
        for (int k = 1; k < size / 2; ++k)
        {
            const double f = k * binHz;
            if (f < 30.0 || f > 5000.0) continue;
            midiOf[(size_t) k] = (int) std::lround (69.0 + 12.0 * std::log2 (f / 440.0));
        }
        stft (x, order, size / 2, [&] (int, const std::vector<float>& mag)
        {
            std::array<double, 128> e {};
            for (size_t k = 1; k < mag.size(); ++k)
                if (map[k].first >= 0 && midiOf[k] >= 0 && midiOf[k] < 128) e[(size_t) midiOf[k]] += (double) map[k].second * std::sqrt ((double) mag[k]);
            static const int harm[] { 0, 12, 19, 24, 28 };
            static const double hw[] { 1.0, 0.5, 0.33, 0.25, 0.2 };
            std::array<double, 128> sal {};
            double peak = 0.0;
            for (int m = 24; m < 100; ++m)
            {
                double s = 0.0;
                for (int h = 0; h < 5; ++h) if (m + harm[h] < 128) s += hw[h] * e[(size_t) (m + harm[h])];
                // a note whose energy is mostly explained as a harmonic of a lower one counts less
                for (int h = 1; h < 5; ++h)
                    if (m - harm[h] >= 0 && e[(size_t) (m - harm[h])] > e[(size_t) m] * 0.8) { s *= 0.55; break; }
                sal[(size_t) m] = s;
                peak = juce::jmax (peak, s);
            }
            if (peak <= 0.0) return;
            for (int m = 24; m < 100; ++m)
                chroma[(size_t) (m % 12)] += std::pow (sal[(size_t) m] / peak, 2.0);
        });
        double total = 0.0;
        for (auto v : chroma) total += v;
        if (total <= 1.0e-9) return;

        static const double majorP[12] { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        static const double minorP[12] { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
        auto corr = [&] (const double* prof, int tonic)
        {
            double mx = 0.0, my = 0.0;
            for (int i = 0; i < 12; ++i) { mx += chroma[(size_t) i]; my += prof[i]; }
            mx /= 12.0; my /= 12.0;
            double sxy = 0.0, sxx = 0.0, syy = 0.0;
            for (int i = 0; i < 12; ++i)
            {
                const double a = chroma[(size_t) ((i + tonic) % 12)] - mx, b = prof[i] - my;
                sxy += a * b; sxx += a * a; syy += b * b;
            }
            return sxy / std::sqrt (sxx * syy + 1.0e-12);
        };
        struct K { int tonic; bool minor; double r; };
        std::vector<K> keys;
        for (int t = 0; t < 12; ++t) { keys.push_back ({ t, false, corr (majorP, t) }); keys.push_back ({ t, true, corr (minorP, t) }); }
        std::sort (keys.begin(), keys.end(), [] (auto& a, auto& b) { return a.r > b.r; });
        const auto best = keys.front();
        r.key = best.tonic;
        r.minor = best.minor;

        // the relative key always scores close: the margin is taken over the best key that is not the relative one
        const int relTonic = best.minor ? (best.tonic + 3) % 12 : (best.tonic + 9) % 12;
        double next = -1.0;
        for (size_t i = 1; i < keys.size(); ++i)
            if (! (keys[i].tonic == relTonic && keys[i].minor != best.minor)) { next = keys[i].r; break; }
        const float tonal = (float) juce::jlimit (0.0, 1.0, (best.r - 0.3) / 0.5);
        const float margin = (float) juce::jlimit (0.0, 1.0, (best.r - next) / 0.25);
        r.keyConfidence = juce::jlimit (0.0f, 1.0f, 0.5f * tonal + 0.5f * margin);

        double relR = 0.0;
        for (auto& k : keys) if (k.tonic == relTonic && k.minor != best.minor) relR = k.r;
        r.keyAlternatives.push_back ({ keyName (relTonic, ! best.minor) + juce::String::fromUTF8 (" (relative)"), (float) relR });
        for (size_t i = 1; i < keys.size() && r.keyAlternatives.size() < 3; ++i)
            if (! (keys[i].tonic == relTonic && keys[i].minor != best.minor))
                r.keyAlternatives.push_back ({ keyName (keys[i].tonic, keys[i].minor), (float) keys[i].r });
    }

    inline Result analyse (const juce::AudioBuffer<float>& audio, double rate)
    {
        Result r;
        const auto x = mono (audio);
        tempo (x, rate, r);
        key (x, rate, r);
        return r;
    }

    // --- self-test with known signals -----------------------------------------------------------------------------

    // a drum-like loop: kick on every beat, hat on the off-beats, a little noise, at the given tempo
    inline juce::AudioBuffer<float> clickTrack (double bpm, double seconds, double rate, bool swingHats = false)
    {
        juce::AudioBuffer<float> b (1, (int) (seconds * rate));
        b.clear();
        juce::Random rnd (7);
        const double beat = 60.0 / bpm;
        for (double t = 0.05; t < seconds - 0.2; t += beat)
        {
            const int s0 = (int) (t * rate);
            for (int i = 0; i < (int) (0.12 * rate) && s0 + i < b.getNumSamples(); ++i) // kick: falling sine
            {
                const double tt = i / rate;
                b.addSample (0, s0 + i, (float) (0.8 * std::exp (-tt * 30.0) * std::sin (juce::MathConstants<double>::twoPi * (50.0 + 80.0 * std::exp (-tt * 40.0)) * tt)));
            }
            const int h0 = (int) ((t + beat * (swingHats ? 0.58 : 0.5)) * rate);
            for (int i = 0; i < (int) (0.03 * rate) && h0 + i < b.getNumSamples(); ++i) // hat: noise burst
                b.addSample (0, h0 + i, (rnd.nextFloat() - 0.5f) * 0.3f * std::exp (-(float) i / (float) (0.008 * rate)));
        }
        for (int i = 0; i < b.getNumSamples(); ++i) b.addSample (0, i, (rnd.nextFloat() - 0.5f) * 0.002f);
        return b;
    }

    // chords as sums of harmonic tones (midi notes), each held `each` seconds, the progression repeated
    inline juce::AudioBuffer<float> chords (const std::vector<std::vector<int>>& prog, double each, int repeats, double rate)
    {
        const int n = (int) (each * rate);
        juce::AudioBuffer<float> b (1, n * (int) prog.size() * repeats);
        b.clear();
        for (int r = 0; r < repeats; ++r)
            for (size_t c = 0; c < prog.size(); ++c)
                for (int note : prog[c])
                {
                    const double f = 440.0 * std::pow (2.0, (note - 69) / 12.0);
                    const int s0 = (int) ((r * (int) prog.size() + (int) c) * n);
                    for (int i = 0; i < n; ++i)
                    {
                        const double t = i / rate, env = std::min (1.0, t * 50.0) * std::exp (-t * 1.5);
                        double v = 0.0;
                        for (int h = 1; h <= 5; ++h) v += std::sin (juce::MathConstants<double>::twoPi * f * h * t) / (h * 1.3);
                        b.addSample (0, s0 + i, (float) (0.12 * env * v));
                    }
                }
        return b;
    }

    inline bool selfTest()
    {
        bool ok = true;
        const double rate = 44100.0;
        for (double bpm : { 128.0, 95.5, 174.0, 72.0, 140.25 })
        {
            const auto r = analyse (clickTrack (bpm, 30.0, rate, bpm < 100.0), rate); // the slower ones with swung hats
            const bool good = std::abs (r.bpm - bpm) < 0.15;
            std::printf ("  analysis  tempo %7.2f -> %7.2f  (%3d %%)  %s\n", bpm, r.bpm, juce::roundToInt (r.bpmConfidence * 100.0f), good ? "ok" : "FAILED");
            ok = ok && good;
        }
        struct KeyCase { const char* name; std::vector<std::vector<int>> prog; int key; bool minor; };
        const KeyCase cases[] {
            { "C maj (I IV V I)",   { { 60, 64, 67 }, { 65, 69, 72 }, { 67, 71, 74 }, { 60, 64, 67 } }, 0, false },
            { "A min (i iv V i)",   { { 57, 60, 64 }, { 62, 65, 69 }, { 64, 68, 71 }, { 57, 60, 64 } }, 9, true },
            { "F# min (i iv V i)",  { { 54, 57, 61 }, { 59, 62, 66 }, { 61, 65, 68 }, { 54, 57, 61 } }, 6, true },
            { "G maj (I V vi IV)",  { { 55, 59, 62 }, { 62, 66, 69 }, { 64, 67, 71 }, { 60, 64, 67 } }, 7, false },
            { "Eb maj (I vi IV V)", { { 63, 67, 70 }, { 60, 63, 67 }, { 68, 72, 75 }, { 70, 74, 77 } }, 3, false } };
        for (auto& k : cases)
        {
            const auto r = analyse (chords (k.prog, 1.5, 4, rate), rate);
            const bool good = r.key == k.key && r.minor == k.minor;
            std::printf ("  analysis  key %-20s -> %-7s (%3d %%)  %s\n", k.name, keyName (r.key, r.minor).toRawUTF8(),
                         juce::roundToInt (r.keyConfidence * 100.0f), good ? "ok" : "FAILED");
            ok = ok && good;
        }
        return ok;
    }
}
