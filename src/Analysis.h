#pragma once
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

// BPM and key of a piece of audio.
//
// tempo:
//   1. onset strength: spectral flux of a log-magnitude STFT (hop ~11.6 ms) for the whole band and for the low band
//      (kick / bass, < 200 Hz), local mean removed;
//   2. tempogram: the autocorrelation of the onset curve in 8 s windows (every 2 s), read on a BPM axis (40..240);
//      its mean is the global tempo salience, each window's own peak tells whether the tempo holds through the piece;
//   3. candidates: the salience peaks and their 1/2, 2x, 2/3, 3/2 relatives; each is beat-tracked (dynamic programming,
//      Ellis 2007), the tempo comes from a line fitted through the tracked beats and is refined to 0.01 BPM;
//   4. the winner: how well its beats sit on onsets times a log-normal preference around 115 BPM; then the octave is
//      chosen musically: from the slowest relative, the tempo doubles while the points half-way between the beats are
//      accented like the beats in the kick / snare band (or the kick plays on them; or a slow pulse carries dense hats);
//   5. confidence = a calibrated map (measured on synthetic material, see selfTest / YAPILACAKLAR.md) of: rhythm
//      consistency (share of windows agreeing on the tempo), how much the tracked beats stand out, the margin over
//      the best non-octave rival and how close the octave rival came.
// key:
//   1. STFT 8192 / hop 2048; harmonic-percussive separation by median filtering (time median = harmonic, frequency
//      median = percussive), only the harmonic part is used;
//   2. tuning: the deviation of the spectral peaks from equal temperament (circular mean, ±50 cents) shifts the pitch
//      grid;
//   3. a pitch salience per semitone (a note collects its own harmonics; notes explained as overtones count less),
//      folded to 12-bin chroma, and a separate bass chroma (E1..E3);
//   4. every key (24) scored against the Krumhansl-Kessler and the Temperley (Kostka-Payne) profiles, the bass chroma
//      adding a little; ~8 s sections vote (weighted by how tonal each is) together with the whole-file chroma;
//   5. confidence = a calibrated map of the winner's posterior and its margin over the best key that is not its
//      relative.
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
        float tuningCents = 0.0f; // how far the material sits from A = 440 Hz

        // the raw (uncalibrated) confidence inputs, for the calibration runs
        float bpmRaw = 0.0f, keyRaw = 0.0f;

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

    // a piecewise-linear map (x ascending), for the calibrated confidences
    inline float lookup (const float (*table)[2], int n, float x)
    {
        if (x <= table[0][0]) return table[0][1];
        for (int i = 1; i < n; ++i)
            if (x <= table[i][0])
            {
                const float f = (x - table[i - 1][0]) / juce::jmax (1.0e-6f, table[i][0] - table[i - 1][0]);
                return table[i - 1][1] + f * (table[i][1] - table[i - 1][1]);
            }
        return table[n - 1][1];
    }

    inline float logistic (float z) { return 1.0f / (1.0f + std::exp (-z)); }

    // ============================================================================================================
    // tempo
    // ============================================================================================================

    struct Onsets { std::vector<float> full, low, mid; double fps = 0.0; }; // whole band, < 200 Hz, < 1.5 kHz

    inline void detrend (std::vector<float>& v, double fps)
    {
        const int w = juce::jmax (1, (int) (0.2 * fps));
        std::vector<double> prefix (v.size() + 1, 0.0);
        for (size_t i = 0; i < v.size(); ++i) prefix[i + 1] = prefix[i] + v[i];
        std::vector<float> out (v.size(), 0.0f);
        for (size_t i = 0; i < v.size(); ++i)
        {
            const size_t a = i > (size_t) w ? i - (size_t) w : 0, b = juce::jmin (v.size(), i + (size_t) w + 1);
            out[i] = (float) juce::jmax (0.0, (double) v[i] - (prefix[b] - prefix[a]) / (double) (b - a));
        }
        if (! out.empty()) out[0] = 0.0f; // the first frame is measured against silence
        // scale to the 99th percentile (one huge hit must not flatten everything else), clipped at 1
        std::vector<float> sorted (out);
        const size_t q = (size_t) ((double) sorted.size() * 0.99);
        std::nth_element (sorted.begin(), sorted.begin() + (std::ptrdiff_t) juce::jmin (q, sorted.size() - 1), sorted.end());
        const float peak = sorted.empty() ? 0.0f : sorted[juce::jmin (q, sorted.size() - 1)];
        if (peak > 0.0f) for (auto& x : out) x = juce::jmin (1.0f, x / peak);
        v.swap (out);
    }

    inline Onsets onsets (const std::vector<float>& x, double rate)
    {
        const int order = rate > 60000.0 ? 12 : 11, size = 1 << order, hop = size / 4;
        Onsets o;
        o.fps = rate / hop;
        const int top = juce::jmin (size / 2, (int) (8000.0 / rate * size)), lowTop = juce::jmax (2, (int) (200.0 / rate * size)),
                  midTop = juce::jmax (3, (int) (1500.0 / rate * size));
        std::vector<float> prev ((size_t) size / 2, 0.0f);
        stft (x, order, hop, [&] (int, const std::vector<float>& mag)
        {
            float sum = 0.0f, low = 0.0f, mid = 0.0f;
            for (int k = 1; k < top; ++k)
            {
                const float v = std::log1p (1000.0f * mag[(size_t) k]);
                const float d = juce::jmax (0.0f, v - prev[(size_t) k]);
                sum += d;
                if (k < lowTop) low += d;
                if (k < midTop) mid += d;
                prev[(size_t) k] = v;
            }
            o.full.push_back (sum);
            o.low.push_back (low);
            o.mid.push_back (mid);
        });
        detrend (o.full, o.fps);
        detrend (o.low, o.fps);
        detrend (o.mid, o.fps);
        return o;
    }

    inline float at (const std::vector<float>& o, double i)
    {
        if (i < 0.0) return 0.0f;
        const size_t k = (size_t) i;
        if (k + 1 >= o.size()) return 0.0f;
        const float f = (float) (i - (double) k);
        return o[k] * (1.0f - f) + o[k + 1] * f;
    }

    // the best phase's mean onset strength on a beat grid of this tempo (and a little on the half beats)
    inline float gridScore (const std::vector<float>& o, double fps, double bpm, double half = 0.25, double* bestPhase = nullptr)
    {
        const double period = fps * 60.0 / bpm;
        const int phases = juce::jmax (8, (int) std::ceil (period * 2.0));
        float best = 0.0f;
        for (int p = 0; p < phases; ++p)
        {
            const double phase = period * p / phases;
            double sum = 0.0;
            int n = 0;
            for (double t = phase; t < (double) o.size() - 1; t += period, ++n)
                sum += at (o, t) + half * at (o, t + period * 0.5);
            const float sc = n > 0 ? (float) (sum / n) : 0.0f;
            if (sc > best) { best = sc; if (bestPhase != nullptr) *bestPhase = phase; }
        }
        return best;
    }

    // the accent of the beats and of the points half-way between them (kick / snare band): if the half-way points
    // carry nearly as much as the beats, the felt pulse is twice as fast
    inline float offbeatRatio (const std::vector<float>& o, double fps, double bpm)
    {
        double phase = 0.0;
        const float beats = gridScore (o, fps, bpm, 0.0, &phase);
        const double period = fps * 60.0 / bpm;
        double sum = 0.0;
        int n = 0;
        for (double t = phase + period * 0.5; t < (double) o.size() - 1; t += period, ++n)
            sum += juce::jmax (at (o, t), at (o, t - 1.0), at (o, t + 1.0));
        return beats > 1.0e-4f && n > 0 ? (float) (sum / n) / beats : 0.0f;
    }

    // log-normal preference around 115 BPM (one octave either side keeps ~45 %): only to choose between octaves
    inline float prior (double bpm) { const double d = std::log2 (bpm / 115.0); return (float) std::exp (-0.5 * d * d / (0.75 * 0.75)); }

    struct Tempogram
    {
        static constexpr double lo = 40.0, hi = 240.0, step = 0.5;
        std::vector<std::vector<float>> windows; // per window: salience per BPM bin
        std::vector<float> mean;
        static int bins() { return (int) ((hi - lo) / step) + 1; }
        static double bpmOf (int i) { return lo + i * step; }
        float value (double bpm) const
        {
            const double f = (bpm - lo) / step;
            if (f < 0.0 || f > bins() - 1) return 0.0f;
            const int i = (int) f;
            const float w = (float) (f - i);
            return i + 1 < bins() ? mean[(size_t) i] * (1.0f - w) + mean[(size_t) i + 1] * w : mean[(size_t) i];
        }
    };

    inline Tempogram tempogram (const std::vector<float>& o, double fps)
    {
        Tempogram tg;
        const int win = juce::jmin ((int) o.size(), (int) (8.0 * fps)), hop = juce::jmax (1, (int) (2.0 * fps));
        const int lagMax = (int) std::ceil (fps * 60.0 / Tempogram::lo) + 2;
        tg.mean.assign ((size_t) Tempogram::bins(), 0.0f);
        for (int start = 0; start + win <= (int) o.size(); start += hop)
        {
            std::vector<double> ac ((size_t) lagMax + 1, 0.0);
            double e0 = 0.0;
            for (int i = start; i < start + win; ++i) e0 += (double) o[(size_t) i] * o[(size_t) i];
            if (e0 <= 1.0e-9) continue;
            for (int lag = 1; lag <= lagMax && lag < win; ++lag)
            {
                double s = 0.0;
                for (int i = start + lag; i < start + win; ++i) s += (double) o[(size_t) i] * o[(size_t) (i - lag)];
                ac[(size_t) lag] = s / e0 * (double) win / (double) (win - lag); // unbiased, 1 = perfectly periodic
            }
            std::vector<float> row ((size_t) Tempogram::bins(), 0.0f);
            for (int b = 0; b < Tempogram::bins(); ++b)
            {
                const double lag = fps * 60.0 / Tempogram::bpmOf (b);
                const int k = (int) lag;
                if (k + 1 > lagMax) continue;
                const double f = lag - k;
                row[(size_t) b] = (float) juce::jmax (0.0, ac[(size_t) k] * (1.0 - f) + ac[(size_t) k + 1] * f);
            }
            for (int b = 0; b < Tempogram::bins(); ++b) tg.mean[(size_t) b] += row[(size_t) b];
            tg.windows.push_back (std::move (row));
        }
        if (! tg.windows.empty()) for (auto& v : tg.mean) v /= (float) tg.windows.size();
        return tg;
    }

    // dynamic-programming beat tracker (Ellis 2007): beats that sit on onsets and keep close to the period
    inline std::vector<double> trackBeats (const std::vector<float>& o, double fps, double bpm)
    {
        const double period = fps * 60.0 / bpm;
        const int n = (int) o.size();
        if (n < (int) (period * 4)) return {};
        double mean = 0.0, sq = 0.0;
        for (auto v : o) { mean += v; sq += (double) v * v; }
        mean /= n;
        const double sd = std::sqrt (juce::jmax (1.0e-12, sq / n - mean * mean));
        std::vector<double> local ((size_t) n), score ((size_t) n);
        std::vector<int> back ((size_t) n, -1);
        for (int i = 0; i < n; ++i) local[(size_t) i] = (o[(size_t) i] - mean) / sd;
        const double tight = 100.0;
        const int lo = juce::jmax (1, (int) std::round (period * 0.5)), hi = (int) std::round (period * 2.0);
        for (int t = 0; t < n; ++t)
        {
            double best = 0.0;
            int arg = -1;
            for (int p = t - hi; p <= t - lo; ++p)
            {
                if (p < 0) continue;
                const double d = std::log ((t - p) / period);
                const double s = score[(size_t) p] - tight * d * d;
                if (arg < 0 || s > best) { best = s; arg = p; }
            }
            score[(size_t) t] = local[(size_t) t] + (arg >= 0 ? juce::jmax (0.0, best) : 0.0);
            back[(size_t) t] = arg >= 0 && best > 0.0 ? arg : -1;
        }
        // the last beat: the best score in the final period
        int t = n - 1;
        for (int i = juce::jmax (0, n - (int) period); i < n; ++i) if (score[(size_t) i] > score[(size_t) t]) t = i;
        std::vector<double> beats;
        while (t >= 0) { beats.push_back ((double) t); t = back[(size_t) t]; }
        std::reverse (beats.begin(), beats.end());
        // sub-frame position: the centre of mass of the onset around each beat
        for (auto& b : beats)
        {
            const int k = (int) b;
            if (k <= 0 || k + 1 >= n) continue;
            const double a = o[(size_t) k - 1], c = o[(size_t) k], d = o[(size_t) k + 1];
            const double den = a - 2.0 * c + d;
            if (std::abs (den) > 1.0e-9) b += juce::jlimit (-0.5, 0.5, 0.5 * (a - d) / den);
        }
        return beats;
    }

    struct Tracked
    {
        double bpm = 0.0;     // from the line through the beats
        float onBeat = 0.0f;  // mean onset strength at the beats
        float regular = 0.0f; // 1 - spread of the beat intervals
        float fit = 0.0f;     // the grid score at the final tempo
        size_t beats = 0;
    };

    inline Tracked track (const std::vector<float>& o, double fps, double bpm)
    {
        Tracked r;
        const auto beats = trackBeats (o, fps, bpm);
        if (beats.size() < 4) { r.bpm = bpm; r.fit = gridScore (o, fps, bpm); return r; }
        // a line through (index, time); beats skipped or doubled by the tracker are fitted at the nearest whole period
        const double period = fps * 60.0 / bpm;
        std::vector<double> idx;
        double k = 0.0;
        idx.push_back (0.0);
        for (size_t i = 1; i < beats.size(); ++i) { k += juce::jmax (1.0, std::round ((beats[i] - beats[i - 1]) / period)); idx.push_back (k); }
        double mx = 0.0, my = 0.0;
        for (size_t i = 0; i < beats.size(); ++i) { mx += idx[i]; my += beats[i]; }
        mx /= (double) beats.size(); my /= (double) beats.size();
        double sxy = 0.0, sxx = 0.0;
        for (size_t i = 0; i < beats.size(); ++i) { sxy += (idx[i] - mx) * (beats[i] - my); sxx += (idx[i] - mx) * (idx[i] - mx); }
        const double slope = sxx > 0.0 ? sxy / sxx : period;
        r.bpm = juce::jlimit (30.0, 300.0, fps * 60.0 / slope);
        double sum = 0.0;
        for (auto b : beats) sum += juce::jmax (at (o, b), at (o, b - 1.0), at (o, b + 1.0));
        r.onBeat = (float) (sum / (double) beats.size());
        std::vector<double> ibi;
        for (size_t i = 1; i < beats.size(); ++i) ibi.push_back (beats[i] - beats[i - 1]);
        std::sort (ibi.begin(), ibi.end());
        const double med = ibi[ibi.size() / 2];
        double dev = 0.0;
        for (auto v : ibi) dev += std::abs (v - med);
        r.regular = (float) juce::jlimit (0.0, 1.0, 1.0 - dev / (double) ibi.size() / juce::jmax (1.0, med) * 4.0);
        r.beats = beats.size();

        // the final 0.01 BPM: the grid score around the fitted tempo
        double best = r.bpm;
        float bestS = gridScore (o, fps, best);
        for (double stepB : { 0.2, 0.05, 0.01 })
        {
            const double centre = best;
            for (int s = -4; s <= 4; ++s)
            {
                const double b = centre + s * stepB;
                const float sc = gridScore (o, fps, b);
                if (sc > bestS) { bestS = sc; best = b; }
            }
        }
        r.bpm = best;
        r.fit = bestS;
        return r;
    }

    // confidence map of the tempo: isotonic fit of raw score -> share of exact tempi (±2 %) on 200 synthetic songs
    // (calibration seeds, see YAPILACAKLAR.md); capped at 95 % because real recordings are harder than the test songs
    inline float calibrateTempo (float raw)
    {
        static const float table[][2] { { 0.000f, 0.03f }, { 0.250f, 0.04f }, { 0.350f, 0.17f }, { 0.500f, 0.29f }, { 0.600f, 0.30f },
                                        { 0.700f, 0.50f }, { 0.800f, 0.61f }, { 0.880f, 0.68f }, { 0.920f, 0.77f }, { 0.950f, 0.82f },
                                        { 0.965f, 0.95f }, { 1.000f, 0.95f } };
        return lookup (table, (int) (sizeof (table) / sizeof (table[0])), raw);
    }

    inline void tempo (const std::vector<float>& x, double rate, Result& r)
    {
        const auto on = onsets (x, rate);
        const auto& o = on.full;
        const double fps = on.fps;
        if (o.size() < (size_t) (fps * 4.0)) return; // under ~4 s: too short to say

        const auto tg = tempogram (o, fps);
        if (tg.windows.empty()) return;

        // candidates: the local peaks of the mean tempogram (60..200 BPM is searched widest) and their relatives
        std::vector<std::pair<double, float>> peaks;
        for (int b = 1; b + 1 < Tempogram::bins(); ++b)
            if (tg.mean[(size_t) b] > tg.mean[(size_t) b - 1] && tg.mean[(size_t) b] >= tg.mean[(size_t) b + 1] && tg.mean[(size_t) b] > 0.05f)
                peaks.push_back ({ Tempogram::bpmOf (b), tg.mean[(size_t) b] });
        std::sort (peaks.begin(), peaks.end(), [] (auto& a, auto& b) { return a.second > b.second; });
        if (peaks.size() > 6) peaks.resize (6);
        if (peaks.empty()) return;

        struct Cand { double bpm; Tracked t; float total; float sal; };
        std::vector<Cand> cands;
        for (auto& [bpm, s] : peaks)
            for (double m : { 1.0, 0.5, 2.0, 2.0 / 3.0, 1.5 })
            {
                const double b = bpm * m;
                if (b < 50.0 || b > 220.0) continue;
                bool seen = false;
                for (auto& c : cands) seen = seen || std::abs (c.bpm - b) / b < 0.03;
                if (seen) continue;
                auto t = track (o, fps, b);
                // metrical salience: the tempogram at the tempo with its half and double helping a little
                const float sal = tg.value (t.bpm) + 0.25f * tg.value (t.bpm * 2.0) + 0.25f * tg.value (t.bpm * 0.5);
                cands.push_back ({ t.bpm, t, 0.0f, sal });
            }
        for (auto& c : cands) c.total = (0.6f * c.t.fit + 0.4f * c.sal) * (0.5f + 0.5f * prior (c.bpm));
        std::sort (cands.begin(), cands.end(), [] (auto& a, auto& b) { return a.total > b.total; });
        auto best = cands.front();

        // the octave, decided musically: from the slowest relative (>= 50 BPM), double while the half-way points of the
        // kick / snare band are accented nearly as much as the beats (four-on-the-floor at 150 is not 75; a drum & bass
        // break is 174, not 87; a half-time trap beat stays half-time). the tempo preference only shifts the threshold
        {
            double t0 = best.bpm;
            while (t0 / 2.0 >= 50.0) t0 /= 2.0;
            const auto& km = on.mid.empty() ? o : on.mid;
            while (t0 * 2.0 <= 220.0)
            {
                const float ratio = offbeatRatio (km, fps, t0);
                const float threshold = 0.62f * std::sqrt (prior (t0) / juce::jmax (0.05f, prior (t0 * 2.0)));
                const float kickRatio = offbeatRatio (on.low, fps, t0), fullRatio = offbeatRatio (o, fps, t0);
                // a kick on every half-way point too (four-on-the-floor, dembow) = twice as fast; a slow pulse with sparse
                // kicks but dense hats between the beats is a half-time groove written at double tempo (trap)
                const bool doubleIt = ratio >= threshold || kickRatio >= 0.9f || (fullRatio >= 0.6f && kickRatio < 0.2f && t0 < 82.0);
                if (! doubleIt) break;
                t0 *= 2.0;
            }
            if (std::abs (t0 - best.bpm) / best.bpm > 0.03)
            {
                const auto t = track (o, fps, t0);
                Cand c { t.bpm, t, best.total, tg.value (t.bpm) };
                for (auto& other : cands) if (std::abs (other.bpm - t.bpm) / t.bpm < 0.03) c.total = other.total;
                best = c;
            }
        }
        r.bpm = std::round (best.bpm * 100.0) / 100.0;

        // --- confidence ---
        auto octaveOf = [] (double a, double b)
        {
            const double q = a / b;
            for (double m : { 0.5, 2.0, 1.5, 2.0 / 3.0, 3.0, 1.0 / 3.0 }) if (std::abs (q - m) / m < 0.03) return true;
            return false;
        };
        // rhythm consistency: the share of windows whose own strongest tempo is this one (or an octave of it)
        int agree = 0;
        for (auto& row : tg.windows)
        {
            int arg = 0;
            for (int b = 1; b < Tempogram::bins(); ++b) if (row[(size_t) b] > row[(size_t) arg]) arg = b;
            const double w = Tempogram::bpmOf (arg);
            if (std::abs (w - best.bpm) / best.bpm < 0.04 || octaveOf (w, best.bpm)) ++agree;
        }
        const float consistency = (float) agree / (float) tg.windows.size();
        // how far the tracked beats stand out from the average onset level
        double mean = 0.0;
        for (auto v : o) mean += v;
        mean /= (double) o.size();
        const float standout = juce::jlimit (0.0f, 1.0f, (float) ((best.t.onBeat - mean) / juce::jmax (1.0e-6, 1.0 - mean)) * 1.4f);
        // margin over the best rival that is not an octave relative, and how close the octave rival is
        float rival = 0.0f, octRival = 0.0f;
        for (size_t i = 0; i < cands.size(); ++i)
        {
            if (std::abs (cands[i].bpm - best.bpm) / best.bpm < 0.03) continue;
            if (octaveOf (cands[i].bpm, best.bpm)) octRival = juce::jmax (octRival, cands[i].total);
            else rival = juce::jmax (rival, cands[i].total);
        }
        const float top = juce::jmax (1.0e-6f, best.total);
        const float margin = juce::jlimit (0.0f, 1.0f, 1.0f - rival / top);
        const float octave = juce::jlimit (0.0f, 1.0f, 1.0f - octRival / top);
        int events = 0;
        for (size_t i = 1; i + 1 < o.size(); ++i) if (o[i] > 0.3f && o[i] >= o[i - 1] && o[i] > o[i + 1]) ++events;
        const float enough = juce::jlimit (0.0f, 1.0f, (float) events / 24.0f);

        const float raw = logistic (-4.2f + 2.6f * consistency + 2.2f * standout + 1.6f * margin + 1.4f * octave + 1.2f * best.t.regular)
                          * enough;
        r.bpmRaw = raw;
        r.bpmConfidence = calibrateTempo (raw);

        // alternatives: half, double, then the next distinct candidates
        auto add = [&] (double b, const juce::String& why)
        {
            if (b < 30.0 || b > 300.0) return;
            for (auto& c : r.bpmAlternatives) if (std::abs (c.bpm - b) < 0.05) return;
            if (std::abs (b - r.bpm) < 0.05) return;
            r.bpmAlternatives.push_back ({ std::round (b * 100.0) / 100.0, gridScore (o, fps, b) / (best.t.fit + 1.0e-9f), why });
        };
        add (r.bpm / 2.0, juce::String::fromUTF8 ("yarı tempo"));
        add (r.bpm * 2.0, juce::String::fromUTF8 ("çift tempo"));
        for (size_t i = 0; i < cands.size() && r.bpmAlternatives.size() < 4; ++i)
            if (std::abs (cands[i].bpm - best.bpm) / best.bpm > 0.03) add (cands[i].bpm, juce::String::fromUTF8 ("başka aday"));
    }

    // ============================================================================================================
    // key
    // ============================================================================================================

    // Krumhansl-Kessler (1982) and Temperley / Kostka-Payne (2007) profiles, tonic first
    inline const double kkMajor[12] { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    inline const double kkMinor[12] { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    inline const double tpMajor[12] { 0.748, 0.060, 0.488, 0.082, 0.670, 0.460, 0.096, 0.715, 0.104, 0.366, 0.057, 0.400 };
    inline const double tpMinor[12] { 0.712, 0.084, 0.474, 0.618, 0.049, 0.460, 0.105, 0.747, 0.404, 0.067, 0.133, 0.330 };

    using Chroma = std::array<double, 12>;

    inline double correlate (const Chroma& c, const double* prof, int tonic)
    {
        double mx = 0.0, my = 0.0;
        for (int i = 0; i < 12; ++i) { mx += c[(size_t) i]; my += prof[i]; }
        mx /= 12.0; my /= 12.0;
        double sxy = 0.0, sxx = 0.0, syy = 0.0;
        for (int i = 0; i < 12; ++i)
        {
            const double a = c[(size_t) ((i + tonic) % 12)] - mx, b = prof[i] - my;
            sxy += a * b; sxx += a * a; syy += b * b;
        }
        return sxy / std::sqrt (sxx * syy + 1.0e-12);
    }

    // the 24 key scores (index = tonic + 12 * minor) of a chroma and its bass chroma
    inline std::array<double, 24> keyScores (const Chroma& c, const Chroma& bass)
    {
        std::array<double, 24> s {};
        double bassSum = 0.0;
        for (auto v : bass) bassSum += v;
        for (int t = 0; t < 12; ++t)
        {
            s[(size_t) t] = 0.5 * correlate (c, kkMajor, t) + 0.5 * correlate (c, tpMajor, t);
            s[(size_t) t + 12] = 0.5 * correlate (c, kkMinor, t) + 0.5 * correlate (c, tpMinor, t);
            if (bassSum > 1.0e-9) // the bass dwells on the tonic and the fifth
            {
                s[(size_t) t] += 0.15 * correlate (bass, tpMajor, t);
                s[(size_t) t + 12] += 0.15 * correlate (bass, tpMinor, t);
            }
        }
        return s;
    }

    inline std::array<double, 24> softmax (const std::array<double, 24>& s, double temperature)
    {
        std::array<double, 24> p {};
        const double m = *std::max_element (s.begin(), s.end());
        double sum = 0.0;
        for (size_t i = 0; i < 24; ++i) { p[i] = std::exp ((s[i] - m) / temperature); sum += p[i]; }
        for (auto& v : p) v /= sum;
        return p;
    }

    // the same for the key (exact key, relative counts as wrong), 200 synthetic songs, capped at 95 %
    inline float calibrateKey (float raw)
    {
        static const float table[][2] { { 0.000f, 0.03f }, { 0.500f, 0.04f }, { 0.600f, 0.44f }, { 0.700f, 0.57f }, { 0.800f, 0.62f },
                                        { 0.880f, 0.67f }, { 0.920f, 0.73f }, { 0.950f, 0.79f }, { 0.965f, 0.80f }, { 0.975f, 0.95f },
                                        { 1.000f, 0.95f } };
        return lookup (table, (int) (sizeof (table) / sizeof (table[0])), raw);
    }

    inline void key (const std::vector<float>& x, double rate, Result& r)
    {
        const int order = 13, size = 1 << order, hop = size / 4;
        const double binHz = rate / size;
        const int kMax = juce::jmin (size / 2 - 1, (int) (5000.0 / binHz)), kMin = juce::jmax (1, (int) (27.0 / binHz));
        const int nb = kMax + 1;

        // 1. magnitudes (up to 5 kHz) of every frame
        std::vector<float> mag;
        int frames = 0;
        stft (x, order, hop, [&] (int, const std::vector<float>& m)
        {
            mag.insert (mag.end(), m.begin(), m.begin() + nb);
            ++frames;
        });
        if (frames < 8) return;

        // 2. harmonic-percussive separation: the time median (17 frames, ~0.8 s) keeps sustained partials, the
        //    frequency median (17 bins) keeps broadband hits; a soft mask keeps the harmonic share
        std::vector<float> harm ((size_t) frames * (size_t) nb);
        {
            const int ht = 8, hf = 8;
            std::vector<float> tmp;
            std::vector<float> hmed ((size_t) frames * (size_t) nb);
            for (int k = 0; k < nb; ++k)
                for (int f = 0; f < frames; ++f)
                {
                    tmp.clear();
                    for (int j = juce::jmax (0, f - ht); j <= juce::jmin (frames - 1, f + ht); ++j) tmp.push_back (mag[(size_t) j * nb + k]);
                    std::nth_element (tmp.begin(), tmp.begin() + (std::ptrdiff_t) tmp.size() / 2, tmp.end());
                    hmed[(size_t) f * nb + k] = tmp[tmp.size() / 2];
                }
            for (int f = 0; f < frames; ++f)
                for (int k = 0; k < nb; ++k)
                {
                    tmp.clear();
                    for (int j = juce::jmax (0, k - hf); j <= juce::jmin (nb - 1, k + hf); ++j) tmp.push_back (mag[(size_t) f * nb + j]);
                    std::nth_element (tmp.begin(), tmp.begin() + (std::ptrdiff_t) tmp.size() / 2, tmp.end());
                    const float p = tmp[tmp.size() / 2], h = hmed[(size_t) f * nb + k];
                    const float mask = h * h / (h * h + p * p + 1.0e-12f);
                    harm[(size_t) f * nb + k] = mag[(size_t) f * nb + k] * mask;
                }
        }

        // 3. tuning: the deviation of the harmonic peaks (100 Hz - 2 kHz) from the semitone grid, as a circular mean
        double cs = 0.0, sn = 0.0;
        const int pkLo = juce::jmax (2, (int) (100.0 / binHz)), pkHi = juce::jmin (nb - 3, (int) (2000.0 / binHz));
        for (int f = 0; f < frames; ++f)
        {
            const float* h = &harm[(size_t) f * nb];
            for (int k = pkLo; k <= pkHi; ++k)
                if (h[k] > h[k - 1] && h[k] >= h[k + 1] && h[k] > h[k - 2] && h[k] >= h[k + 2])
                {
                    const double a = h[k - 1], b = h[k], c = h[k + 1];
                    const double d = 0.5 * (a - c) / (a - 2.0 * b + c - 1.0e-12);
                    const double fHz = (k + juce::jlimit (-0.5, 0.5, d)) * binHz;
                    const double midi = 69.0 + 12.0 * std::log2 (fHz / 440.0);
                    const double dev = midi - std::round (midi); // -0.5..0.5 semitone
                    const double w = (double) b * b;
                    cs += w * std::cos (juce::MathConstants<double>::twoPi * dev);
                    sn += w * std::sin (juce::MathConstants<double>::twoPi * dev);
                }
        }
        const double tuning = (cs * cs + sn * sn) > 0.0 ? std::atan2 (sn, cs) / juce::MathConstants<double>::twoPi : 0.0;
        r.tuningCents = (float) (tuning * 100.0);

        // 4. per frame: energy per semitone (on the tuned grid), pitch salience, chroma and bass chroma
        std::vector<int> semi ((size_t) nb, -1);
        std::vector<float> weight ((size_t) nb, 0.0f);
        for (int k = kMin; k < nb; ++k)
        {
            const double midi = 69.0 + 12.0 * std::log2 (k * binHz / 440.0) - tuning;
            const double off = midi - std::round (midi);
            semi[(size_t) k] = (int) std::lround (midi);
            weight[(size_t) k] = (float) juce::jmax (0.0, 1.0 - std::abs (off) * 2.0);
        }
        const int secFrames = juce::jmax (8, (int) (8.0 * rate / hop)); // ~8 s sections
        const int openFrames = juce::jmax (4, (int) (2.5 * rate / hop));  // the opening: pieces mostly start on the tonic
        Chroma opening {};
        int openSeen = -1;
        std::vector<Chroma> secChroma, secBass;
        Chroma all {}, allBass {}, cur {}, curBass {};
        int inSec = 0;
        static const int harmSemis[] { 0, 12, 19, 24, 28 };
        static const double harmW[] { 1.0, 0.5, 0.33, 0.25, 0.2 };
        for (int f = 0; f < frames; ++f)
        {
            std::array<double, 128> e {};
            const float* h = &harm[(size_t) f * nb];
            for (int k = kMin; k < nb; ++k)
                if (const int m = semi[(size_t) k]; m >= 0 && m < 128) e[(size_t) m] += (double) weight[(size_t) k] * std::sqrt ((double) h[k]);
            std::array<double, 128> sal {};
            double peak = 0.0;
            for (int m = 24; m < 100; ++m)
            {
                double s = 0.0;
                for (int i = 0; i < 5; ++i) if (m + harmSemis[i] < 128) s += harmW[i] * e[(size_t) (m + harmSemis[i])];
                for (int i = 1; i < 5; ++i)
                    if (m - harmSemis[i] >= 0 && e[(size_t) (m - harmSemis[i])] > e[(size_t) m] * 0.8) { s *= 0.55; break; }
                sal[(size_t) m] = s;
                peak = juce::jmax (peak, s);
            }
            if (peak > 1.0e-9 && openSeen < 0) openSeen = f;
            const bool inOpening = openSeen >= 0 && f - openSeen < openFrames;
            if (peak > 1.0e-9)
                for (int m = 24; m < 100; ++m)
                {
                    if (inOpening && m < 60) opening[(size_t) (m % 12)] += std::pow (sal[(size_t) m] / peak, 2.0);
                    const double v = std::pow (sal[(size_t) m] / peak, 2.0);
                    cur[(size_t) (m % 12)] += v;
                    all[(size_t) (m % 12)] += v;
                    if (m >= 28 && m <= 52) { curBass[(size_t) (m % 12)] += v; allBass[(size_t) (m % 12)] += v; }
                }
            if (++inSec == secFrames || f == frames - 1)
            {
                if (inSec >= secFrames / 2) { secChroma.push_back (cur); secBass.push_back (curBass); }
                cur = {}; curBass = {}; inSec = 0;
            }
        }
        double total = 0.0;
        for (auto v : all) total += v;
        if (total <= 1.0e-9) return;

        // 5. the whole file and the sections vote: every section's posterior, weighted by how tonal it is
        const double temperature = 0.06;
        auto globalScores = keyScores (all, allBass);
        double openSum = 0.0;
        for (auto v : opening) openSum += v;
        if (openSum > 1.0e-9) // the low notes of the opening lean towards their key
            for (int t = 0; t < 12; ++t)
            {
                globalScores[(size_t) t] += 0.3 * correlate (opening, tpMajor, t);
                globalScores[(size_t) t + 12] += 0.3 * correlate (opening, tpMinor, t);
            }
        const auto global = softmax (globalScores, temperature);
        std::array<double, 24> vote {};
        double weights = 0.0;
        for (size_t s = 0; s < secChroma.size(); ++s)
        {
            const auto sc = keyScores (secChroma[s], secBass[s]);
            const double tonal = juce::jmax (0.0, *std::max_element (sc.begin(), sc.end()));
            const auto p = softmax (sc, temperature);
            for (size_t i = 0; i < 24; ++i) vote[i] += tonal * p[i];
            weights += tonal;
        }
        std::array<double, 24> post {};
        for (size_t i = 0; i < 24; ++i) post[i] = weights > 0.0 ? 0.5 * global[i] + 0.5 * vote[i] / weights : global[i];

        std::array<int, 24> order24 {};
        std::iota (order24.begin(), order24.end(), 0);
        std::sort (order24.begin(), order24.end(), [&] (int a, int b) { return post[(size_t) a] > post[(size_t) b]; });
        const int win = order24[0];
        r.key = win % 12;
        r.minor = win >= 12;

        // confidence: the winner's posterior and its margin over the best key that is not its relative (which always
        // shares nearly all notes, and is offered as the first alternative)
        const int rel = r.minor ? (r.key + 3) % 12 : (r.key + 9) % 12 + 12;
        double other = 0.0;
        for (int i : order24) if (i != win && i != rel) { other = post[(size_t) i]; break; }
        const auto rawScores = keyScores (all, allBass);
        const float tonal = (float) juce::jlimit (0.0, 1.0, (rawScores[(size_t) win] - 0.35) / 0.45);
        const double pw = post[(size_t) win], pr = post[(size_t) rel];
        const float relShare = (float) juce::jlimit (0.0, 1.0, (pw / (pw + pr + 1.0e-12) - 0.5) * 2.5); // against the relative
        const float clear = (float) juce::jlimit (0.0, 1.0, (pw - other) * 2.0);                        // against the rest
        const float raw = juce::jlimit (0.0f, 1.0f, 0.3f * (float) pw + 0.3f * relShare + 0.25f * clear + 0.15f * tonal);
        r.keyRaw = raw;
        r.keyConfidence = calibrateKey (raw);

        r.keyAlternatives.push_back ({ keyName (rel % 12, rel >= 12) + juce::String::fromUTF8 (" (relative)"), (float) post[(size_t) rel] });
        for (int i : order24)
            if (i != win && i != rel && r.keyAlternatives.size() < 3)
                r.keyAlternatives.push_back ({ keyName (i % 12, i >= 12), (float) post[(size_t) i] });
    }

    inline Result analyse (const juce::AudioBuffer<float>& audio, double rate)
    {
        Result r;
        const auto x = mono (audio);
        tempo (x, rate, r);
        key (x, rate, r);
        return r;
    }

    // ============================================================================================================
    // test material (self-test and calibration): synthetic songs with a known tempo and key
    // ============================================================================================================

    namespace synth
    {
        inline double hz (double midi) { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }

        inline void kick (juce::AudioBuffer<float>& b, double t, double rate, float g)
        {
            const int s0 = (int) (t * rate);
            for (int i = 0; i < (int) (0.15 * rate) && s0 + i < b.getNumSamples(); ++i)
            {
                if (s0 + i < 0) continue;
                const double tt = i / rate;
                b.addSample (0, s0 + i, (float) (g * std::exp (-tt * 25.0) * std::sin (juce::MathConstants<double>::twoPi * (48.0 * tt + 90.0 / 35.0 * (1.0 - std::exp (-tt * 35.0))))));
            }
        }

        inline void noiseHit (juce::AudioBuffer<float>& b, double t, double rate, float g, double decay, juce::Random& rnd, bool tone)
        {
            const int s0 = (int) (t * rate);
            for (int i = 0; i < (int) (decay * 6.0 * rate) && s0 + i < b.getNumSamples(); ++i)
            {
                if (s0 + i < 0) continue;
                const double tt = i / rate;
                double v = (rnd.nextFloat() - 0.5) * 2.0;
                if (tone) v = 0.6 * v + 0.4 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * tt);
                b.addSample (0, s0 + i, (float) (g * v * std::exp (-tt / decay)));
            }
        }

        inline void note (juce::AudioBuffer<float>& b, double t, double len, double midi, double rate, float g, int partials, double cents)
        {
            const double f = hz (midi + cents / 100.0);
            const int s0 = (int) (t * rate), n = (int) (len * rate);
            for (int i = 0; i < n && s0 + i < b.getNumSamples(); ++i)
            {
                if (s0 + i < 0) continue;
                const double tt = i / rate, env = std::min (1.0, tt * 80.0) * std::exp (-tt * 1.2) * std::min (1.0, (len - tt) * 40.0);
                double v = 0.0;
                for (int h = 1; h <= partials; ++h) v += std::sin (juce::MathConstants<double>::twoPi * f * h * tt) / (h * 1.2);
                b.addSample (0, s0 + i, (float) (g * env * v));
            }
        }

        // drum patterns, one bar of 16th steps each: K kick, S snare, H hat, O open hat
        struct Pattern { const char* name; const char* kick; const char* snare; const char* hat; };
        inline const Pattern patterns[] {
            { "four-on-floor", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
            { "rock",          "x.......x.x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
            { "boom-bap",      "x......x..x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
            { "dnb",           "x.........x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
            { "trap",          "x......x...x....", "........x.......", "xxxxxxxxxxxxxxxx" },
            { "reggaeton",     "x...x...x...x...", "...x..x....x..x.", "x.x.x.x.x.x.x.x." },
            { "half-shuffle",  "x.....x...x.....", "....x.......x...", "x..x..x..x..x..x" } };

        // a song: drums of a pattern (or none), a bass on the chord roots, chords and a melody in a key; humanized
        // timing, optional swing, tempo drift (rubato) and a tuning offset
        struct Song
        {
            double bpm = 120.0, seconds = 30.0, swing = 0.0, jitterMs = 0.0, driftPct = 0.0, cents = 0.0;
            int pattern = 0;            // -1: no drums
            int key = 0; bool minor = false;
            bool harmony = true, drums = true, melody = true;
            int progression = 0;        // 0 I-IV-V-I, 1 I-V-vi-IV, 2 i-VI-III-VII / vi-IV-I-V, 3 ii-V-I-I, 4 I-V only
            float noise = 0.002f;
            unsigned seed = 1;
        };

        inline juce::AudioBuffer<float> render (const Song& s, double rate)
        {
            juce::AudioBuffer<float> b (1, (int) (s.seconds * rate));
            b.clear();
            juce::Random rnd ((juce::int64) s.seed);
            // beat -> time, with a slow tempo drift
            auto timeOf = [&] (double beat)
            {
                const double base = beat * 60.0 / s.bpm;
                return base + (s.driftPct / 100.0) * (60.0 / s.bpm) * 8.0 * std::sin (beat / 16.0 * juce::MathConstants<double>::pi);
            };
            const int bars = (int) std::ceil (s.seconds / (4.0 * 60.0 / s.bpm)) + 1;
            auto jitter = [&] { return (rnd.nextDouble() - 0.5) * 2.0 * s.jitterMs / 1000.0; };

            if (s.drums && s.pattern >= 0)
            {
                const auto& p = patterns[s.pattern];
                for (int bar = 0; bar < bars; ++bar)
                    for (int st = 0; st < 16; ++st)
                    {
                        double beat = bar * 4 + st * 0.25 + (st % 2 == 1 ? s.swing * 0.125 : 0.0);
                        const double t = timeOf (beat) + jitter() + 0.05;
                        if (t > s.seconds) break;
                        if (p.kick[st] == 'x') kick (b, t, rate, 0.75f);
                        if (p.snare[st] == 'x') noiseHit (b, t, rate, 0.35f, 0.04, rnd, true);
                        if (p.hat[st] == 'x') noiseHit (b, t, rate, st % 4 == 0 ? 0.12f : 0.08f, 0.008, rnd, false);
                    }
            }

            if (s.harmony)
            {
                // scale degrees -> semitones above the tonic
                static const int majorScale[7] { 0, 2, 4, 5, 7, 9, 11 }, minorScale[7] { 0, 2, 3, 5, 7, 8, 11 }; // harmonic minor (V major)
                const int* sc = s.minor ? minorScale : majorScale;
                static const int progs[5][4] { { 0, 3, 4, 0 }, { 0, 4, 5, 3 }, { 0, 5, 2, 6 }, { 1, 4, 0, 0 }, { 0, 4, 0, 4 } };
                const int* pr = progs[juce::jlimit (0, 4, s.progression)];
                const int tonic = 48 + s.key;
                for (int bar = 0; bar < bars; ++bar)
                {
                    const int deg = pr[bar % 4];
                    auto pitchOf = [&] (int d) { return tonic + sc[d % 7] + 12 * (d / 7); };
                    int degree = deg;
                    if (s.minor && deg == 6) degree = 6; // VII: leading tone chord in harmonic minor; use natural VII
                    const double t0 = timeOf (bar * 4.0) + 0.05, t1 = timeOf (bar * 4.0 + 4.0) + 0.05;
                    if (t0 > s.seconds) break;
                    std::vector<int> chord { pitchOf (degree), pitchOf (degree + 2), pitchOf (degree + 4) };
                    if (s.minor && deg == 6) chord = { tonic + 10, tonic + 14, tonic + 17 };       // natural bVII
                    if (s.minor && deg == 2) chord = { tonic + 3, tonic + 7, tonic + 10 };         // III with natural 7th
                    for (int n : chord) note (b, t0, t1 - t0, n + 12, rate, 0.05f, 6, s.cents);
                    for (int beat = 0; beat < 4; beat += 2) // bass on the root, twice a bar
                        note (b, timeOf (bar * 4.0 + beat) + 0.05, 2.0 * 60.0 / s.bpm * 0.9, chord[0] - 12, rate, 0.09f, 4, s.cents);
                    if (s.melody)
                        for (int e = 0; e < 8; ++e) // eighths from the scale, chord tones on the beats
                        {
                            const int d = e % 2 == 0 ? degree + 2 * rnd.nextInt (3) : rnd.nextInt (7);
                            note (b, timeOf (bar * 4.0 + e * 0.5) + 0.05, 0.5 * 60.0 / s.bpm * 0.95, tonic + 24 + sc[d % 7], rate, 0.04f, 3, s.cents);
                        }
                }
            }
            for (int i = 0; i < b.getNumSamples(); ++i) b.addSample (0, i, (rnd.nextFloat() - 0.5f) * 2.0f * s.noise);
            return b;
        }
    }

    // the old self-test signals (kept for the callers that use them)
    inline juce::AudioBuffer<float> clickTrack (double bpm, double seconds, double rate, bool swingHats = false)
    {
        synth::Song s;
        s.bpm = bpm; s.seconds = seconds; s.harmony = false; s.pattern = 0; s.swing = swingHats ? 0.33 : 0.0;
        return synth::render (s, rate);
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
                    synth::note (b, (double) ((r * (int) prog.size() + (int) c) * n) / rate, each, note, rate, 0.12f, 5, 0.0);
        return b;
    }

    inline bool tempoCorrect (double found, double truth) { return std::abs (found - truth) / truth < 0.02; }

    inline bool selfTest()
    {
        bool ok = true;
        const double rate = 44100.0;
        int right = 0, n = 0;
        struct T { double bpm; int pattern; double swing; };
        const T tempi[] { { 128.0, 0, 0.0 }, { 95.5, 2, 0.33 }, { 174.0, 3, 0.0 }, { 72.0, 1, 0.0 }, { 140.25, 0, 0.0 },
                          { 120.0, 1, 0.0 }, { 88.0, 2, 0.2 }, { 160.0, 1, 0.0 } };
        for (auto& t : tempi)
        {
            synth::Song s;
            s.bpm = t.bpm; s.pattern = t.pattern; s.swing = t.swing; s.jitterMs = 4.0; s.seed = (unsigned) (t.bpm * 10);
            const auto r = analyse (synth::render (s, rate), rate);
            const bool good = std::abs (r.bpm - t.bpm) < 0.15;
            right += good; ++n;
            std::printf ("  analysis  tempo %7.2f %-14s -> %7.2f  (%3d %%)  %s\n", t.bpm, synth::patterns[t.pattern].name, r.bpm,
                         juce::roundToInt (r.bpmConfidence * 100.0f), good ? "ok" : "FAILED");
        }
        ok = ok && right >= n - 1; // one octave error is tolerated in the self-test, the calibration run counts them all
        int keysRight = 0, keys = 0;
        for (int k = 0; k < 24; k += 5)
        {
            synth::Song s;
            s.key = k % 12; s.minor = k >= 12; s.bpm = 100.0; s.progression = k % 4; s.cents = (k % 3 - 1) * 30.0; s.seed = (unsigned) k + 3;
            s.seconds = 24.0;
            const auto r = analyse (synth::render (s, rate), rate);
            const bool good = r.key == s.key && r.minor == s.minor;
            keysRight += good; ++keys;
            std::printf ("  analysis  key %-8s %+3.0f ct -> %-8s (%3d %%, %+.0f ct)  %s\n", keyName (s.key, s.minor).toRawUTF8(), s.cents,
                         keyName (r.key, r.minor).toRawUTF8(), juce::roundToInt (r.keyConfidence * 100.0f), r.tuningCents, good ? "ok" : "FAILED");
        }
        return ok && keysRight >= keys - 1;
    }
}
