#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Fonts.h"
#include "AppInfo.h"

// built-in 8-band EQ; it lives in an insert slot like any plug-in, so bypass, undo and saving come for free
// shortcut: no host parameters, so no automation and no undo of single points
class ChannelEq : public juce::AudioPluginInstance
{
public:
    enum Type { highPass, lowShelf, peak, highShelf, lowPass };
    struct Band { Type type; std::atomic<float> freq, gain, q; std::atomic<bool> on; };

    Band band[8] { { highPass, 30.0f, 0.0f, 0.71f, false }, { lowShelf, 80.0f, 0.0f, 0.71f, true },
                   { peak, 200.0f, 0.0f, 1.0f, true },      { peak, 500.0f, 0.0f, 1.0f, true },
                   { peak, 1500.0f, 0.0f, 1.0f, true },     { peak, 4000.0f, 0.0f, 1.0f, true },
                   { highShelf, 8000.0f, 0.0f, 0.71f, true }, { lowPass, 18000.0f, 0.0f, 0.71f, false } };
    static constexpr int fftSize = 2048;
    std::atomic<float> scope[fftSize] {}; // latest output, mono, for the analyzer
    std::atomic<int> scopePos { 0 };
    std::atomic<unsigned> blocks { 0 };   // tells the analyzer whether audio still arrives
    std::atomic<double> rate { 44100.0 };
    std::atomic<bool> changed { false };  // edited since the engine last asked

    ChannelEq() : AudioPluginInstance (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                        .withOutput ("Out", juce::AudioChannelSet::stereo())) {}

    static juce::PluginDescription describe()
    {
        juce::PluginDescription d;
        d.name = "Channel EQ";
        d.pluginFormatName = d.manufacturerName = d.fileOrIdentifier = BUILTIN_FORMAT;
        return d;
    }

    juce::IIRCoefficients coefficients (const Band& b) const
    {
        const double sr = rate, f = juce::jmin ((double) b.freq.load(), sr * 0.49), q = b.q.load();
        const float g = juce::Decibels::decibelsToGain (b.gain.load());
        switch (b.type)
        {
            case highPass:  return juce::IIRCoefficients::makeHighPass (sr, f, q);
            case lowShelf:  return juce::IIRCoefficients::makeLowShelf (sr, f, q, g);
            case highShelf: return juce::IIRCoefficients::makeHighShelf (sr, f, q, g);
            case lowPass:   return juce::IIRCoefficients::makeLowPass (sr, f, q);
            default:        return juce::IIRCoefficients::makePeakFilter (sr, f, q, g);
        }
    }

    // only: one band, or -1 for all
    float responseDb (double hz, int only = -1) const
    {
        const auto z = std::polar (1.0, -juce::MathConstants<double>::twoPi * hz / rate.load());
        double m = 1.0;
        for (int i = 0; i < 8; ++i)
            if (band[i].on && (only < 0 || only == i))
            {
                const auto k = coefficients (band[i]);
                const float* c = k.coefficients;
                m *= std::abs (((double) c[0] + (double) c[1] * z + (double) c[2] * z * z)
                               / (1.0 + (double) c[3] * z + (double) c[4] * z * z));
            }
        return (float) juce::Decibels::gainToDecibels (m, -60.0);
    }

    // x: 20 Hz..20 kHz logarithmic, y: +/-24 dB
    juce::Path curve (juce::Rectangle<float> r, int only = -1) const
    {
        juce::Path p;
        for (float x = 0.0f; x <= r.getWidth(); x += 2.0f)
        {
            const float db = responseDb (20.0 * std::pow (1000.0, x / r.getWidth()), only);
            const float y = r.getCentreY() - juce::jlimit (-24.0f, 24.0f, db) / 48.0f * r.getHeight();
            if (x == 0.0f) p.startNewSubPath (r.getX(), y);
            else p.lineTo (r.getX() + x, y);
        }
        return p;
    }

    void prepareToPlay (double sr, int) override
    {
        rate = sr;
        for (auto& side : filters)
            for (auto& f : side) f.reset();
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        const int n = buffer.getNumSamples(), sides = juce::jmin (2, buffer.getNumChannels());
        for (int i = 0; i < 8; ++i)
        {
            if (! band[i].on) continue;
            const auto c = coefficients (band[i]);
            for (int s = 0; s < sides; ++s)
            {
                filters[s][i].setCoefficients (c);
                filters[s][i].processSamples (buffer.getWritePointer (s), n);
            }
        }
        int pos = scopePos;
        for (int i = 0; i < n; ++i, pos = (pos + 1) % fftSize)
            scope[pos] = 0.5f * (buffer.getSample (0, i) + buffer.getSample (sides - 1, i));
        scopePos = pos;
        ++blocks;
    }

    void getStateInformation (juce::MemoryBlock& out) override
    {
        juce::MemoryOutputStream s (out, false);
        for (auto& b : band) { s.writeFloat (b.freq); s.writeFloat (b.gain); s.writeFloat (b.q); s.writeBool (b.on); }
    }

    void setStateInformation (const void* data, int size) override
    {
        if (size != 8 * 13) return;
        juce::MemoryInputStream s (data, (size_t) size, false);
        for (auto& b : band)
        {
            b.freq = juce::jlimit (20.0f, 20000.0f, s.readFloat());
            b.gain = juce::jlimit (-24.0f, 24.0f, s.readFloat());
            b.q = juce::jlimit (0.1f, 10.0f, s.readFloat());
            b.on = s.readBool();
        }
    }

    void fillInPluginDescription (juce::PluginDescription& d) const override { d = describe(); }
    const juce::String getName() const override { return describe().name; }
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

private:
    juce::IIRFilter filters[2][8];
};

// top row: band on/off. graph: drag a point (frequency, gain), wheel = Q, double-click = on/off.
// bottom table: drag a value up or down
class EqEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit EqEditor (ChannelEq& e) : AudioProcessorEditor (e), eq (e)
    {
        setSize (720, 390);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = graph();
        g.fillAll (juce::Colour (0xff2d2d2d));
        g.setColour (juce::Colour (0xff161616));
        g.fillRect (r);
        g.setFont (Fonts::regular (10.0f));

        {
            const juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (r.toNearestInt());

            for (int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
            {
                const float x = xOf ((float) hz);
                g.setColour (juce::Colour (0xff2b2b2b));
                g.fillRect (x, r.getY(), 1.0f, r.getHeight());
                g.setColour (juce::Colour (0xff8a8a8a));
                g.drawText (hz < 1000 ? juce::String (hz) : juce::String (hz / 1000) + "k",
                            (int) x + 3, (int) r.getBottom() - 14, 30, 12, juce::Justification::left);
            }
            for (int db = -18; db <= 18; db += 6)
            {
                g.setColour (juce::Colour (db == 0 ? 0xff555555 : 0xff2b2b2b));
                g.fillRect (r.getX(), yOf ((float) db), r.getWidth(), 1.0f);
                g.setColour (juce::Colour (0xff8a8a8a));
                g.drawText (juce::String (db), (int) r.getRight() - 30, (int) yOf ((float) db) - 6, 26, 12,
                            juce::Justification::right);
            }

            juce::Path spectrum; // analyzer
            spectrum.startNewSubPath (r.getX(), r.getBottom());
            const double sr = eq.rate;
            for (float x = r.getX(); x <= r.getRight(); x += 3.0f)
            {
                const int bin = juce::jlimit (0, ChannelEq::fftSize / 2 - 1, (int) (hzAt (x) * ChannelEq::fftSize / sr));
                spectrum.lineTo (x, juce::jmap (level[(size_t) bin], -90.0f, 0.0f, r.getBottom(), r.getY()));
            }
            spectrum.lineTo (r.getRight(), r.getBottom());
            g.setColour (juce::Colour (0x554fa8d8));
            g.fillPath (spectrum);

            for (int i = 0; i < 8; ++i)
                if (eq.band[i].on)
                {
                    auto area = eq.curve (r, i);
                    area.lineTo (r.getRight(), r.getCentreY());
                    area.lineTo (r.getX(), r.getCentreY());
                    area.closeSubPath();
                    g.setColour (colour (i).withAlpha (0.2f));
                    g.fillPath (area);
                }

            g.setColour (juce::Colour (0xffe8e070));
            g.strokePath (eq.curve (r), juce::PathStrokeType (2.0f));
            for (int i = 0; i < 8; ++i)
            {
                g.setColour (eq.band[i].on ? colour (i) : juce::Colour (0xff666666));
                g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (point (i)));
            }
        }

        const int w = getWidth() / 8;
        for (int i = 0; i < 8; ++i)
        {
            const auto& b = eq.band[i];
            const bool on = b.on;
            const auto top = juce::Rectangle<int> (i * w, 0, w, topH).reduced (2);
            g.setColour (on ? colour (i).withAlpha (0.35f) : juce::Colour (0xff3a3a3a));
            g.fillRoundedRectangle (top.toFloat(), 3.0f);
            g.setColour (on ? colour (i) : juce::Colour (0xff8a8a8a));
            g.strokePath (icon (b.type, top.toFloat().reduced (30.0f, 7.0f)), juce::PathStrokeType (1.5f));

            const bool cut = b.type == ChannelEq::highPass || b.type == ChannelEq::lowPass;
            const juce::String text[3] { juce::String (juce::roundToInt (b.freq.load())) + " Hz",
                                         cut ? juce::String ("-") : juce::String (b.gain.load(), 1) + " dB",
                                         "Q " + juce::String (b.q.load(), 2) };
            g.setColour (juce::Colour (on ? 0xffd2d2d2 : 0xff777777));
            for (int row = 0; row < 3; ++row)
                g.drawText (text[row], i * w, getHeight() - tableH + 3 + row * rowH, w, rowH, juce::Justification::centred);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        held = field = -1;
        const int column = juce::jlimit (0, 7, e.x / (getWidth() / 8));

        if (e.y < topH)
        {
            eq.band[column].on = ! eq.band[column].on;
            touched();
        }
        else if (e.y >= getHeight() - tableH)
        {
            held = column;
            field = juce::jlimit (0, 2, (e.y - (getHeight() - tableH) - 3) / rowH);
            const auto& b = eq.band[held];
            start = field == 0 ? b.freq.load() : field == 1 ? b.gain.load() : b.q.load();
        }
        else
            held = nearest (e.position);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (held < 0) return;
        auto& b = eq.band[held];
        const bool cut = b.type == ChannelEq::highPass || b.type == ChannelEq::lowPass;
        const float up = (float) -e.getDistanceFromDragStartY();

        if (field < 0)
        {
            b.freq = juce::jlimit (20.0f, 20000.0f, hzAt (e.position.x));
            if (! cut)
                b.gain = juce::jlimit (-24.0f, 24.0f, (graph().getCentreY() - e.position.y) / graph().getHeight() * 48.0f);
        }
        else if (field == 0) b.freq = juce::jlimit (20.0f, 20000.0f, start * std::pow (2.0f, up / 50.0f));
        else if (field == 2) b.q = juce::jlimit (0.1f, 10.0f, start * std::pow (2.0f, up / 60.0f));
        else if (! cut)      b.gain = juce::jlimit (-24.0f, 24.0f, start + up * 0.2f);
        else return;

        b.on = true;
        touched();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! graph().contains (e.position)) return;
        if (const int i = nearest (e.position); i >= 0) { eq.band[i].on = ! eq.band[i].on; touched(); }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (const int i = nearest (e.position); i >= 0)
        {
            eq.band[i].q = juce::jlimit (0.1f, 10.0f, eq.band[i].q * std::pow (2.0f, w.deltaY));
            touched();
        }
    }

private:
    static constexpr int topH = 30, rowH = 16, tableH = 54;

    static juce::Colour colour (int i)
    {
        static constexpr juce::uint32 colours[8] { 0xffd9534f, 0xffe08a3c, 0xffd8c23a, 0xff6bbf4a,
                                                   0xff2fbfa6, 0xff4a90e2, 0xff9b6ddf, 0xffd666a8 };
        return juce::Colour (colours[i]);
    }

    static juce::Path icon (ChannelEq::Type t, juce::Rectangle<float> r)
    {
        const float x = r.getX(), w = r.getWidth(), top = r.getY(), mid = r.getCentreY(), bottom = r.getBottom();
        const float from = t == ChannelEq::highPass ? bottom : t == ChannelEq::lowShelf ? top : mid;
        const float to = t == ChannelEq::lowPass ? bottom : t == ChannelEq::highShelf ? top : mid;
        juce::Path p;
        p.startNewSubPath (x, from);
        if (t == ChannelEq::peak) p.quadraticTo (x + w * 0.5f, 2.0f * top - mid, x + w, mid);
        else p.cubicTo (x + w * 0.5f, from, x + w * 0.5f, to, x + w, to);
        return p;
    }

    juce::Rectangle<float> graph() const { return getLocalBounds().withTrimmedTop (topH).withTrimmedBottom (tableH).toFloat(); }
    float xOf (float hz) const { return graph().getX() + std::log10 (hz / 20.0f) / 3.0f * graph().getWidth(); }
    float hzAt (float x) const { return 20.0f * std::pow (1000.0f, (x - graph().getX()) / graph().getWidth()); }
    float yOf (float db) const { return graph().getCentreY() - db / 48.0f * graph().getHeight(); }
    juce::Point<float> point (int i) const { return { xOf (eq.band[i].freq), yOf (eq.band[i].gain) }; }

    int nearest (juce::Point<float> p) const
    {
        for (int i = 0; i < 8; ++i)
            if (point (i).getDistanceFrom (p) < 12.0f) return i;
        return -1;
    }

    void touched() { eq.changed = true; repaint(); }

    void timerCallback() override
    {
        float data[ChannelEq::fftSize * 2] {};
        const unsigned now = eq.blocks;
        if (now != seen) // silence when the EQ is bypassed, so the analyzer falls
        {
            const int from = eq.scopePos;
            for (int i = 0; i < ChannelEq::fftSize; ++i)
            {
                const float hann = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / ChannelEq::fftSize);
                data[i] = hann * eq.scope[(from + i) % ChannelEq::fftSize];
            }
        }
        seen = now;
        fft.performFrequencyOnlyForwardTransform (data);
        for (int i = 0; i < ChannelEq::fftSize / 2; ++i)
            level[(size_t) i] = juce::jmax (level[(size_t) i] - 2.0f,
                                            juce::Decibels::gainToDecibels (data[i] * 4.0f / ChannelEq::fftSize, -90.0f));
        repaint();
    }

    ChannelEq& eq;
    juce::dsp::FFT fft { 11 };
    std::vector<float> level = std::vector<float> (ChannelEq::fftSize / 2, -90.0f);
    int held = -1, field = -1;
    float start = 0.0f;
    unsigned seen = 0;
};

inline juce::AudioProcessorEditor* ChannelEq::createEditor() { return new EqEditor (*this); }
