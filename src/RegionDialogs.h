#pragma once
#include "Widgets.h"

// a window around one of the small region dialogs below; closes itself after Apply or Cancel
struct ToolWindow : juce::DocumentWindow
{
    ToolWindow (const juce::String& title, juce::Component* content) : DocumentWindow (title, theme::panel, closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (content, true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        toFront (true);
    }
    void closeButtonPressed() override { close (this); }

    // deletes the window (later, so it is never deleted from inside one of its own buttons)
    static void close (juce::Component* inside)
    {
        if (auto* w = inside->findParentComponentOfClass<ToolWindow>())
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ToolWindow> (w)] { delete safe.getComponent(); });
        else if (auto* t = dynamic_cast<ToolWindow*> (inside))
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ToolWindow> (t)] { delete safe.getComponent(); });
    }
};

// Boşlukları Sil (Strip Silence): threshold, shortest silence, and the room kept before and after every sound, so the
// start of a word or a breath is never cut. the waveform shows live what goes (red); Apply splits the region and drops
// the silent parts (one undo step)
class SilenceView : public juce::Component
{
public:
    struct Params { float threshold = -45.0f; double minSilence = 0.25, pre = 0.02, post = 0.08; };
    std::function<void (const Params&)> onApply;

    SilenceView (const Clip& c, Params p) : clip (c)
    {
        Clip dry = c;
        dry.start = 0.0;
        dry.mute = false;
        audio = renderClips ({ dry }, 0.0, dry.total(), c.src->rate);
        rate = c.src->rate;

        for (auto* k : { &threshold, &minSilence, &pre, &post })
        {
            k->slider.onValueChange = [this] { update(); };
            addAndMakeVisible (k);
        }
        threshold.slider.setValue (p.threshold, juce::dontSendNotification);
        minSilence.slider.setValue (p.minSilence * 1000.0, juce::dontSendNotification);
        pre.slider.setValue (p.pre * 1000.0, juce::dontSendNotification);
        post.slider.setValue (p.post * 1000.0, juce::dontSendNotification);
        threshold.slider.getProperties().set ("bipolar", false);

        apply.setColour (juce::TextButton::buttonColourId, theme::accent);
        apply.onClick = [this] { if (onApply) onApply (read()); ToolWindow::close (this); };
        cancel.onClick = [this] { ToolWindow::close (this); };
        addAndMakeVisible (apply);
        addAndMakeVisible (cancel);
        makePeaks();
        update();
        setSize (720, 420);
    }

    Params read() const
    {
        return { (float) threshold.slider.getValue(), minSilence.slider.getValue() / 1000.0, pre.slider.getValue() / 1000.0,
                 post.slider.getValue() / 1000.0 };
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        const auto w = wave.toFloat();
        g.setColour (theme::well);
        g.fillRoundedRectangle (w, 5.0f);

        // what goes: red shade; what stays: the region colour
        const double total = audio.getNumSamples() / rate;
        auto xOf = [&] (double t) { return w.getX() + (float) (t / total) * w.getWidth(); };
        g.setColour (juce::Colour (0xffe0485a).withAlpha (0.22f));
        double last = 0.0;
        for (auto& [a, b] : keep)
        {
            if (a > last) g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (last), w.getY(), xOf (a), w.getBottom()));
            last = b;
        }
        if (last < total) g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (last), w.getY(), w.getRight(), w.getBottom()));

        const float mid = w.getCentreY(), half = w.getHeight() * 0.45f;
        for (int x = 0; x < (int) peaks.size(); ++x)
        {
            const double t = (x + 0.5) / (double) peaks.size() * total;
            bool kept = false;
            for (auto& [a, b] : keep) kept = kept || (t >= a && t < b);
            g.setColour (kept ? juce::Colour (0xff7fb8f0) : juce::Colour (0xff6a5058));
            const float h = juce::jmax (1.0f, peaks[(size_t) x] * half);
            g.fillRect (w.getX() + (float) x, mid - h, 1.0f, h * 2.0f);
        }

        // the threshold as two lines
        const float th = juce::Decibels::decibelsToGain ((float) threshold.slider.getValue()) * half;
        g.setColour (theme::amber.withAlpha (0.8f));
        g.fillRect (w.getX(), mid - th, w.getWidth(), 1.0f);
        g.fillRect (w.getX(), mid + th, w.getWidth(), 1.0f);

        g.setColour (theme::dim);
        g.setFont (Fonts::regular (12.0f));
        g.drawText (juce::String ((int) keep.size()) + tr (" parça kalacak  •  kırmızı alanlar silinecek"),
                    info, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        auto bottom = r.removeFromBottom (32);
        apply.setBounds (bottom.removeFromRight (110));
        bottom.removeFromRight (8);
        cancel.setBounds (bottom.removeFromRight (90));
        info = bottom;
        r.removeFromBottom (10);
        auto knobs = r.removeFromBottom (120);
        const int kw = knobs.getWidth() / 4;
        for (auto* k : { &threshold, &minSilence, &pre, &post }) k->setBounds (knobs.removeFromLeft (kw).reduced (12, 0));
        r.removeFromBottom (10);
        wave = r;
        makePeaks();
    }

private:
    void makePeaks()
    {
        const int w = juce::jmax (1, wave.getWidth());
        peaks.assign ((size_t) w, 0.0f);
        const int n = audio.getNumSamples();
        for (int x = 0; x < w; ++x)
        {
            const int a = (int) ((juce::int64) x * n / w), b = juce::jmax (a + 1, (int) ((juce::int64) (x + 1) * n / w));
            float p = 0.0f;
            for (int ch = 0; ch < audio.getNumChannels(); ++ch) p = juce::jmax (p, audio.getMagnitude (ch, a, juce::jmin (b, n) - a));
            peaks[(size_t) x] = juce::jmin (1.0f, p);
        }
    }

    void update()
    {
        const auto p = read();
        keep = findSounds (audio, rate, p.threshold, p.minSilence, p.pre, p.post);
        repaint();
    }

    Clip clip;
    juce::AudioBuffer<float> audio;
    double rate = 44100.0;
    std::vector<std::pair<double, double>> keep;
    std::vector<float> peaks;
    juce::Rectangle<int> wave, info;
    Knob threshold { tr ("Eşik"), -80.0, -10.0, -45.0, 0.5, " dB" }, minSilence { tr ("En kısa sessizlik"), 20.0, 3000.0, 250.0, 1.0, " ms" },
        pre { tr ("Öncesi (pre)"), 0.0, 300.0, 20.0, 1.0, " ms" }, post { tr ("Sonrası (post)"), 0.0, 1000.0, 80.0, 1.0, " ms" };
    juce::TextButton apply { tr ("Uygula") }, cancel { tr ("Vazgeç") };
};

// Transpose: one big knob for semitones (-24..+24), a small one for cents, and the value typed in its box
class TransposeView : public juce::Component
{
public:
    std::function<void (float)> onApply; // semitones (with the cents as a fraction)

    explicit TransposeView (float now)
    {
        const int semi = (int) std::round (now);
        semis.slider.setValue (semi, juce::dontSendNotification);
        cents.slider.setValue (juce::roundToInt ((now - (float) semi) * 100.0f), juce::dontSendNotification);
        addAndMakeVisible (semis);
        addAndMakeVisible (cents);
        apply.setColour (juce::TextButton::buttonColourId, theme::accent);
        apply.onClick = [this]
        {
            if (onApply) onApply ((float) semis.slider.getValue() + (float) cents.slider.getValue() / 100.0f);
            ToolWindow::close (this);
        };
        cancel.onClick = [this] { ToolWindow::close (this); };
        reset.onClick = [this] { semis.slider.setValue (0.0); cents.slider.setValue (0.0); };
        for (auto* b : { &apply, &cancel, &reset }) addAndMakeVisible (b);
        setSize (380, 300);
    }

    void paint (juce::Graphics& g) override { g.fillAll (theme::panel); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        auto bottom = r.removeFromBottom (32);
        apply.setBounds (bottom.removeFromRight (100));
        bottom.removeFromRight (8);
        cancel.setBounds (bottom.removeFromRight (80));
        reset.setBounds (bottom.removeFromLeft (80));
        r.removeFromBottom (12);
        cents.setBounds (r.removeFromRight (110).withSizeKeepingCentre (110, 120));
        semis.setBounds (r);
    }

private:
    Knob semis { tr ("Yarım ses"), -24.0, 24.0, 0.0, 1.0, " st", 0.0 }, cents { "Cent", -100.0, 100.0, 0.0, 1.0, " ct", 0.0 };
    juce::TextButton apply { tr ("Uygula") }, cancel { tr ("Vazgeç") }, reset { tr ("Sıfırla") };
};
