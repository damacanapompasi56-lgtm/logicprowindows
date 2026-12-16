#pragma once
#include "ReverseReverb.h"
#include "Widgets.h"

// Region > "Ritmik Gate…": the rhythmic gate of Reverse Reverb (the same envelope code), on its own. start and end
// speed (note values on the project tempo, or Hz) — slow to fast or the other way, the same value for a steady gate on
// the grid — and depth. a small picture of the first selected region with the gate drawn over it, Preview, Apply.
// shape, duty and a 16-step pattern are under "Gelişmiş". Apply prints the gate into a new audio file for every
// selected region (the original file is never touched; Undo brings the region back)
class GateView : public juce::Component
{
public:
    std::function<void (const RevParams&)> onApply;
    std::function<void (const RevParams&)> onPreview;

    GateView (const Clip& first, double projectBpm, RevParams start) : p (std::move (start)), region (first)
    {
        p.gate = true;
        p.bpm = projectBpm;

        mode.addItemList ({ tr ("Nota (BPM'e bağlı)"), "Hz" }, 1);
        mode.setSelectedItemIndex (p.useHz ? 1 : 0, juce::dontSendNotification);
        mode.onChange = [this] { p.useHz = mode.getSelectedItemIndex() == 1; setKnobs(); changed(); };

        for (auto* k : { &from, &to })
        {
            k->slider.textFromValueFunction = [this] (double v) { return p.useHz ? juce::String (v, 1) + " Hz" : revRates[juce::jlimit (0, 6, (int) v)]; };
            k->slider.onValueChange = [this] { changed(); };
        }
        depth.slider.onValueChange = [this] { changed(); };
        duty.slider.onValueChange = [this] { changed(); };

        bpm.setRange (20.0, 300.0, 0.1);
        bpm.setValue (projectBpm, juce::dontSendNotification);
        bpm.setSliderStyle (juce::Slider::IncDecButtons);
        bpm.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 70, 24);
        bpm.onValueChange = [this] { changed(); };
        syncBpm.setButtonText (tr ("Projenin BPM'i"));
        syncBpm.onClick = [this, projectBpm] { bpm.setValue (projectBpm); };

        swap.onClick = [this] { const double a = from.slider.getValue(); from.slider.setValue (to.slider.getValue()); to.slider.setValue (a); };
        shape.addItemList (revShapes, 1);
        shape.setSelectedItemIndex (juce::jlimit (0, revShapes.size() - 1, p.shape), juce::dontSendNotification);
        shape.onChange = [this] { changed(); };
        advanced.setButtonText (tr ("Gelişmiş"));
        advanced.onClick = [this] { showAdvanced(); };
        stepsOn.setButtonText (tr ("Adım dizisi (16 adım)"));
        stepsOn.setToggleState (p.steps, juce::dontSendNotification);
        stepsOn.onClick = [this] { changed(); };
        for (int i = 0; i < 16; ++i)
        {
            auto* b = stepButtons.add (new juce::TextButton (juce::String (i + 1)));
            b->setClickingTogglesState (true);
            b->setToggleState (p.pattern[i], juce::dontSendNotification);
            b->setColour (juce::TextButton::buttonOnColourId, theme::accent);
            b->onClick = [this] { changed(); };
            addChildComponent (b);
        }

        preview.onClick = [this] { if (onPreview) onPreview (p); };
        apply.onClick = [this] { if (onApply) onApply (p); };
        apply.setColour (juce::TextButton::buttonColourId, theme::accent);

        for (auto* c : std::initializer_list<juce::Component*> { &mode, &from, &swap, &to, &depth, &bpm, &syncBpm, &advanced, &preview, &apply })
            addAndMakeVisible (c);
        for (auto* c : std::initializer_list<juce::Component*> { &shape, &duty, &stepsOn }) addChildComponent (c);

        // the first region's outline for the picture (dry audio, its own length)
        Clip c = region;
        c.start = 0.0;
        c.mute = false;
        c.fadeIn = c.fadeOut = 0.0;
        audio = renderClips ({ c }, 0.0, c.total(), c.src->rate);
        rate = c.src->rate;

        setKnobs();
        setSize (560, 330);
    }

    const RevParams& params() const { return p; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        g.setColour (theme::dim);
        g.setFont (Fonts::semibold (10.5f));
        g.drawText (tr ("HIZ  ·  DERİNLİK"), 20, 12, 300, 16, juce::Justification::centredLeft);

        // the region with the gate's gain over it
        const auto r = wave.toFloat();
        g.setColour (theme::well);
        g.fillRoundedRectangle (r, 6.0f);
        const int n = audio.getNumSamples(), w = juce::jmax (1, (int) r.getWidth());
        if (n > 0)
        {
            std::vector<float> env ((size_t) n, 1.0f);
            if (revGateRamps (p)) gateRampEnvelope (p, rate, n, env.data());
            else gateEnvelope (p, region.start, rate, n, env.data());

            juce::Path shapeP, gainP;
            for (int x = 0; x < w; ++x)
            {
                const int a = (int) ((juce::int64) n * x / w), b = juce::jmax (a + 1, (int) ((juce::int64) n * (x + 1) / w));
                float peak = 0.0f, gmin = 1.0f;
                for (int s = a; s < b && s < n; ++s)
                {
                    peak = juce::jmax (peak, std::abs (audio.getSample (0, s)), std::abs (audio.getSample (audio.getNumChannels() > 1 ? 1 : 0, s)));
                    gmin = juce::jmin (gmin, env[(size_t) s]);
                }
                const float gain = env[(size_t) juce::jmin (n - 1, (a + b) / 2)];
                const float h = juce::jmin (1.0f, peak) * gain * (r.getHeight() * 0.5f - 4.0f);
                const float xx = r.getX() + (float) x;
                shapeP.addRectangle (xx, r.getCentreY() - h, 1.0f, juce::jmax (0.5f, 2.0f * h));
                const float gy = r.getBottom() - 4.0f - gain * (r.getHeight() - 8.0f);
                if (x == 0) gainP.startNewSubPath (xx, gy); else gainP.lineTo (xx, gy);
                juce::ignoreUnused (gmin);
            }
            g.setColour ((region.colour.isTransparent() ? theme::accent : region.colour).withAlpha (0.85f));
            g.fillPath (shapeP);
            g.setColour (juce::Colours::white.withAlpha (0.65f));
            g.strokePath (gainP, juce::PathStrokeType (1.2f));
        }
        g.setColour (theme::seam);
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.0f));
        g.drawText (speedText(), wave.reduced (8, 4), juce::Justification::topRight);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (20, 0).withTrimmedTop (32);
        auto knobs = r.removeFromTop (100);
        auto left = knobs.removeFromLeft (150);
        mode.setBounds (left.removeFromTop (26));
        left.removeFromTop (8);
        bpm.setBounds (left.removeFromTop (26));
        left.removeFromTop (4);
        syncBpm.setBounds (left.removeFromTop (22));
        knobs.removeFromLeft (10);
        from.setBounds (knobs.removeFromLeft (92));
        swap.setBounds (knobs.removeFromLeft (34).withSizeKeepingCentre (30, 26).translated (0, -6));
        to.setBounds (knobs.removeFromLeft (92));
        depth.setBounds (knobs.removeFromLeft (92));
        if (advancedOpen) duty.setBounds (knobs.removeFromLeft (92));

        r.removeFromTop (10);
        if (advancedOpen)
        {
            auto a = r.removeFromTop (26);
            shape.setBounds (a.removeFromLeft (150));
            a.removeFromLeft (12);
            stepsOn.setBounds (a.removeFromLeft (200));
            r.removeFromTop (6);
            auto s = r.removeFromTop (24);
            const int bw = s.getWidth() / 16;
            for (int i = 0; i < 16; ++i) stepButtons[i]->setBounds (s.removeFromLeft (bw).reduced (1, 0));
            r.removeFromTop (10);
        }
        wave = r.removeFromTop (90);
        r.removeFromTop (12);
        auto buttons = r.removeFromTop (30);
        advanced.setBounds (buttons.removeFromLeft (110));
        apply.setBounds (buttons.removeFromRight (110));
        buttons.removeFromRight (8);
        preview.setBounds (buttons.removeFromRight (110));
    }

    juce::String speedText() const
    {
        const auto [a, b] = revGateHz (p);
        auto name = [this] (int note, double hz) { return p.useHz ? juce::String (hz, 1) + " Hz" : revRates[juce::jlimit (0, 6, note)]; };
        const auto first = name (p.gateFrom, a), last = name (p.gateTo, b);
        return first == last ? first + tr (" (sabit)") : first + tr (" → ") + last;
    }

private:
    void setKnobs()
    {
        for (auto* k : { &from, &to })
        {
            if (p.useHz) k->slider.setRange (0.1, 40.0, 0.1);
            else         k->slider.setRange (0.0, 6.0, 1.0);
        }
        from.slider.setValue (p.useHz ? p.hzFrom : p.gateFrom, juce::dontSendNotification);
        to.slider.setValue (p.useHz ? p.hzTo : p.gateTo, juce::dontSendNotification);
        from.slider.updateText();
        to.slider.updateText();
    }

    void showAdvanced()
    {
        advancedOpen = advanced.getToggleState();
        for (auto* c : std::initializer_list<juce::Component*> { &shape, &duty, &stepsOn }) c->setVisible (advancedOpen);
        for (auto* b : stepButtons) b->setVisible (advancedOpen);
        setSize (560, advancedOpen ? 410 : 330);
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) w->setSize (getWidth(), getHeight() + w->getTitleBarHeight());
        resized();
    }

    void changed()
    {
        if (p.useHz) { p.hzFrom = from.slider.getValue(); p.hzTo = to.slider.getValue(); }
        else         { p.gateFrom = (int) from.slider.getValue(); p.gateTo = (int) to.slider.getValue(); }
        p.depth = (float) depth.slider.getValue() / 100.0f;
        p.duty = (float) duty.slider.getValue() / 100.0f;
        p.bpm = bpm.getValue();
        p.shape = shape.getSelectedItemIndex();
        p.steps = stepsOn.getToggleState();
        for (int i = 0; i < 16; ++i) p.pattern[i] = stepButtons[i]->getToggleState();
        repaint();
    }

    RevParams p;
    Clip region;
    juce::AudioBuffer<float> audio;
    double rate = 44100.0;
    juce::Rectangle<int> wave;
    bool advancedOpen = false;

    juce::ComboBox mode, shape;
    Knob from { tr ("Başlangıç hızı"), 0.0, 6.0, 1.0, 1.0 }, to { tr ("Bitiş hızı"), 0.0, 6.0, 5.0, 1.0 },
         depth { tr ("Derinlik"), 0.0, 100.0, 100.0, 1.0, " %" }, duty { tr ("Açık oran"), 5.0, 100.0, 50.0, 1.0, " %" };
    juce::Slider bpm;
    juce::TextButton syncBpm, swap { tr ("⇄") };
    juce::ToggleButton advanced, stepsOn;
    juce::OwnedArray<juce::TextButton> stepButtons;
    juce::TextButton preview { tr ("Preview") }, apply { tr ("Uygula") };
};

// gain of the gate over a region of n samples that starts at t0 on the timeline (steady gates stay on the grid)
inline void gateForRegion (const RevParams& p, double t0, double rate, int n, std::vector<float>& env)
{
    env.assign ((size_t) juce::jmax (0, n), 1.0f);
    if (n <= 0) return;
    if (revGateRamps (p)) gateRampEnvelope (p, rate, n, env.data());
    else gateEnvelope (p, t0, rate, n, env.data());
}
