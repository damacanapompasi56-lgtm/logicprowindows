#pragma once
#include "Inserts.h"
#include "ReverseReverb.h"

// the Reverse Reverb window: length, reverb, rhythmic gate with a shape preview, preview playback, render
class ReverseDialog : public juce::Component
{
public:
    using Apply = std::function<void (const RevParams&, int)>; // settings, index of the track to put the swell on

    ReverseDialog (Engine& e, PluginLibrary* lib, const Clip& o, const RevParams& p, const juce::StringArray& tracks,
                   int track, Apply a)
        : engine (e), library (lib), origin (o), apply (std::move (a)), barQuarters (p.barQuarters)
    {
        preview.get = [this] { return read (false); };
        addAndMakeVisible (preview);

        lenMode.addItemList ({ "Seconds", "Note value" }, 1);
        noteBox.addItemList (revNotes, 1);
        engineBox.addItemList ({ "Built-in reverb", "VST3 reverb" }, 1);
        rateBox.addItemList (revRates, 1);
        shapeBox.addItemList (revShapes, 1);
        trackBox.addItemList (tracks, 1);

        if (library != nullptr)
            for (auto& d : library->list.getTypes())
                if (! d.isInstrument) vstTypes.push_back (d);
        for (size_t i = 0; i < vstTypes.size(); ++i)
            vstBox.addItem (vstTypes[i].name + "  (" + vstTypes[i].manufacturerName + ")", (int) i + 1);

        auto bar = [this] (juce::Slider& s, double lo, double hi, double step, const juce::String& suffix, double v)
        {
            s.setSliderStyle (juce::Slider::LinearBar);
            s.setRange (lo, hi, step);
            s.setTextValueSuffix (suffix);
            s.setValue (v, juce::dontSendNotification);
            s.setScrollWheelEnabled (false);
            s.onValueChange = [this] { changed(); };
            addAndMakeVisible (s);
        };
        bar (seconds, 0.05, 10.0, 0.01, " s", p.seconds);
        bar (bpm, 20.0, 300.0, 0.1, " BPM", p.bpm);
        bar (room, 0.0, 100.0, 1.0, " % room", p.room * 100.0);
        bar (damping, 0.0, 100.0, 1.0, " % damp", p.damping * 100.0);
        bar (wet, 0.0, 100.0, 1.0, " % wet", p.wet * 100.0);
        bar (pre, 0.0, 250.0, 1.0, " ms pre", p.preDelay);
        bar (hz, 0.1, 40.0, 0.01, " Hz", p.hz);
        bar (depth, 0.0, 100.0, 1.0, " % depth", p.depth * 100.0);
        bar (duty, 1.0, 100.0, 1.0, " % open", p.duty * 100.0);
        bar (attack, 0.0, 200.0, 0.1, " ms atk", p.attack);
        bar (release, 0.0, 500.0, 0.1, " ms rel", p.release);
        bar (phase, 0.0, 100.0, 1.0, " % phase", p.phase * 100.0);

        lenMode.setSelectedItemIndex (p.useBeats ? 1 : 0, juce::dontSendNotification);
        noteBox.setSelectedItemIndex (p.note, juce::dontSendNotification);
        engineBox.setSelectedItemIndex (p.useVst ? 1 : 0, juce::dontSendNotification);
        rateBox.setSelectedItemIndex (p.rate, juce::dontSendNotification);
        shapeBox.setSelectedItemIndex (p.shape, juce::dontSendNotification);
        trackBox.setSelectedItemIndex (juce::jmax (0, track), juce::dontSendNotification);

        for (auto* c : { &lenMode, &noteBox, &engineBox, &rateBox, &shapeBox, &trackBox })
        {
            c->onChange = [this] { changed(); };
            addAndMakeVisible (c);
        }
        vstBox.setTextWhenNothingSelected ("Pick a VST3 effect");
        vstBox.onChange = [this]
        {
            const int i = vstBox.getSelectedItemIndex();
            if (i >= 0 && i < (int) vstTypes.size()) loadVst (vstTypes[(size_t) i], nullptr);
            changed();
        };
        addAndMakeVisible (vstBox);

        if (p.useVst)
            for (size_t i = 0; i < vstTypes.size(); ++i)
                if (vstTypes[i].isDuplicateOf (p.vstDesc))
                {
                    vstBox.setSelectedItemIndex ((int) i, juce::dontSendNotification);
                    loadVst (vstTypes[i], p.vstState.getSize() > 0 ? &p.vstState : nullptr);
                }

        vstEdit.onClick = [this] { if (vst != nullptr) openPluginWindow (*vst, scratch, "Reverse Reverb"); };
        addAndMakeVisible (vstEdit);

        for (auto* t : { &gateOn, &hzMode, &stepsOn })
        {
            t->setColour (juce::ToggleButton::textColourId, theme::text);
            t->setColour (juce::ToggleButton::tickColourId, theme::accent);
            t->setColour (juce::ToggleButton::tickDisabledColourId, theme::dim);
            t->onClick = [this] { changed(); };
            addAndMakeVisible (t);
        }
        gateOn.setToggleState (p.gate, juce::dontSendNotification);
        hzMode.setToggleState (p.useHz, juce::dontSendNotification);
        stepsOn.setToggleState (p.steps, juce::dontSendNotification);
        stepsOn.setTooltip ("16 steps, one per gate cycle; a closed step stays silent");

        for (int i = 0; i < 16; ++i)
        {
            auto& s = steps[i];
            s.setButtonText (juce::String (i + 1));
            s.setClickingTogglesState (true);
            s.setToggleState (p.pattern[i], juce::dontSendNotification);
            s.setColour (juce::TextButton::buttonOnColourId, theme::accent);
            s.onClick = [this] { changed(); };
            s.setWantsKeyboardFocus (false);
            addAndMakeVisible (s);
        }

        previewBtn.onClick = [this] { runPreview(); };
        stopBtn.onClick = [this] { engine.stopPreview(); };
        cancelBtn.onClick = [this] { finish (false); };
        renderBtn.onClick = [this] { finish (true); };
        renderBtn.setColour (juce::TextButton::buttonColourId, theme::signal);
        for (auto* b : { &previewBtn, &stopBtn, &cancelBtn, &renderBtn })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        }

        changed();
        setSize (600, 640);
    }

    ~ReverseDialog() override { engine.stopPreview(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        for (auto& t : tags)
        {
            if (t.heading)
            {
                g.setColour (theme::accent);
                g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
                g.drawText (t.text, t.area, juce::Justification::centredLeft);
                g.setColour (juce::Colour (0xff0d1014));
                g.fillRect (t.area.getX(), t.area.getBottom(), t.area.getWidth(), 1);
            }
            else
            {
                g.setColour (theme::dim);
                g.setFont (juce::Font (juce::FontOptions (10.5f)));
                g.drawText (t.text, t.area, juce::Justification::centredLeft);
            }
        }
    }

    void resized() override
    {
        tags.clear();
        auto r = getLocalBounds().reduced (14, 8);

        auto section = [&] (const juce::String& text)
        {
            r.removeFromTop (6);
            tags.push_back ({ r.removeFromTop (18), text, true });
            r.removeFromTop (4);
        };
        auto line = [&] (const juce::String& label, std::initializer_list<juce::Component*> comps)
        {
            auto row = r.removeFromTop (24);
            r.removeFromTop (4);
            tags.push_back ({ row.removeFromLeft (112), label, false });
            const int w = row.getWidth() / (int) comps.size();
            for (auto* c : comps) c->setBounds (row.removeFromLeft (w).reduced (2, 0));
        };

        auto bottom = r.removeFromBottom (30);
        renderBtn.setBounds (bottom.removeFromRight (110).reduced (2, 0));
        cancelBtn.setBounds (bottom.removeFromRight (80).reduced (2, 0));
        previewBtn.setBounds (bottom.removeFromLeft (90).reduced (2, 0));
        stopBtn.setBounds (bottom.removeFromLeft (70).reduced (2, 0));

        section ("LENGTH OF THE SWELL");
        line ("Length", { &lenMode, &seconds, &noteBox });
        line ("Tempo", { &bpm });

        section ("REVERB");
        line ("Reverb", { &engineBox, &vstBox, &vstEdit });
        line ("Room / damping", { &room, &damping });
        line ("Wet / pre-delay", { &wet, &pre });

        section ("RHYTHMIC GATE");
        line ("Gate", { &gateOn });
        line ("Speed", { &rateBox, &hz, &hzMode });
        line ("Depth / open", { &depth, &duty });
        line ("Shape / attack / rel.", { &shapeBox, &attack, &release });
        line ("Phase / pattern", { &phase, &stepsOn });
        for (int row = 0; row < 2; ++row)
        {
            auto strip = r.removeFromTop (24);
            r.removeFromTop (4);
            strip.removeFromLeft (112);
            const int w = strip.getWidth() / 8;
            for (int i = 0; i < 8; ++i) steps[row * 8 + i].setBounds (strip.removeFromLeft (w).reduced (2, 0));
        }
        preview.setBounds (r.removeFromTop (66));

        section ("OUTPUT");
        line ("Put the swell on", { &trackBox });
    }

private:
    struct Tag { juce::Rectangle<int> area; juce::String text; bool heading; };

    // one cycle grid of the gate envelope, as it will sound from the start of the grid
    struct GatePreview : juce::Component
    {
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff11151a));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (juce::Colour (0xff0d1014));
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

            const auto p = get();
            const int n = juce::jmax (2, getWidth() - 8);
            const double cycles = p.steps ? 16.0 : 4.0, window = revPeriod (p) * cycles;
            const float top = r.getY() + 6.0f, bottom = r.getBottom() - 6.0f;

            for (int c = 0; c <= (int) cycles; ++c)
            {
                g.setColour (theme::dim.withAlpha (c % 4 == 0 ? 0.35f : 0.15f));
                g.fillRect (r.getX() + 4.0f + (float) c * (float) (n - 1) / (float) cycles, top, 1.0f, bottom - top);
            }

            if (! p.gate)
            {
                g.setColour (theme::dim);
                g.setFont (juce::Font (juce::FontOptions (11.0f)));
                g.drawText ("Gate off", getLocalBounds(), juce::Justification::centred);
                return;
            }

            std::vector<float> env ((size_t) n);
            gateEnvelope (p, 0.0, (double) n / window, n, env.data());

            juce::Path line, fill;
            for (int i = 0; i < n; ++i)
            {
                const float x = r.getX() + 4.0f + (float) i, y = bottom - env[(size_t) i] * (bottom - top);
                if (i == 0) { line.startNewSubPath (x, y); fill.startNewSubPath (x, bottom); fill.lineTo (x, y); }
                else { line.lineTo (x, y); fill.lineTo (x, y); }
            }
            fill.lineTo (r.getX() + 4.0f + (float) (n - 1), bottom);
            fill.closeSubPath();
            g.setColour (theme::accent.withAlpha (0.2f));
            g.fillPath (fill);
            g.setColour (theme::accent);
            g.strokePath (line, juce::PathStrokeType (1.4f));
        }

        std::function<RevParams()> get;
    };

    // withVst = false skips reading the plug-in's state (the preview repaints a lot)
    RevParams read (bool withVst = true) const
    {
        RevParams p;
        p.useBeats = lenMode.getSelectedItemIndex() == 1;
        p.seconds = seconds.getValue();
        p.note = juce::jmax (0, noteBox.getSelectedItemIndex());
        p.bpm = bpm.getValue();
        p.barQuarters = barQuarters;
        p.useVst = engineBox.getSelectedItemIndex() == 1;
        p.room = (float) (room.getValue() / 100.0);
        p.damping = (float) (damping.getValue() / 100.0);
        p.wet = (float) (wet.getValue() / 100.0);
        p.preDelay = (float) pre.getValue();
        if (withVst && p.useVst && vst != nullptr)
        {
            p.vstDesc = vst->plugin->getPluginDescription();
            vst->plugin->getStateInformation (p.vstState);
        }
        p.gate = gateOn.getToggleState();
        p.rate = juce::jmax (0, rateBox.getSelectedItemIndex());
        p.useHz = hzMode.getToggleState();
        p.hz = hz.getValue();
        p.depth = (float) (depth.getValue() / 100.0);
        p.duty = (float) (duty.getValue() / 100.0);
        p.shape = juce::jmax (0, shapeBox.getSelectedItemIndex());
        p.attack = (float) attack.getValue();
        p.release = (float) release.getValue();
        p.phase = (float) (phase.getValue() / 100.0);
        p.steps = stepsOn.getToggleState();
        for (int i = 0; i < 16; ++i) p.pattern[i] = steps[i].getToggleState();
        return p;
    }

    void changed()
    {
        const bool beats = lenMode.getSelectedItemIndex() == 1, vstOn = engineBox.getSelectedItemIndex() == 1,
                   gate = gateOn.getToggleState(), hzOn = hzMode.getToggleState();
        seconds.setEnabled (! beats);
        noteBox.setEnabled (beats);
        for (auto* s : { &room, &damping, &wet })
            s->setEnabled (! vstOn);
        vstBox.setEnabled (vstOn);
        vstEdit.setEnabled (vstOn && vst != nullptr);
        rateBox.setEnabled (gate && ! hzOn);
        hz.setEnabled (gate && hzOn);
        hzMode.setEnabled (gate);
        for (auto* s : { &depth, &duty, &attack, &release, &phase })
            s->setEnabled (gate);
        shapeBox.setEnabled (gate);
        stepsOn.setEnabled (gate);
        for (auto& s : steps) s.setEnabled (gate && stepsOn.getToggleState());
        preview.repaint();
    }

    void loadVst (const juce::PluginDescription& d, const juce::MemoryBlock* state)
    {
        juce::String error;
        vst = library != nullptr ? engine.makeInsert (library->format, d, error, state) : nullptr;
        if (vst == nullptr)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, d.name, error);
    }

    // the swell followed by the region, so it can be judged in context
    void runPreview()
    {
        RevOut out;
        juce::String error;
        if (! renderReverseReverb (read(), origin, library != nullptr ? &library->format : nullptr, out, error))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Reverse Reverb", error);
            return;
        }

        const int offset = juce::roundToInt (out.originOffset * out.rate);
        auto mixed = std::make_shared<juce::AudioBuffer<float>> (2, juce::jmax (out.wet.getNumSamples(), offset)
                                                                         + out.dry.getNumSamples());
        mixed->clear();
        for (int ch = 0; ch < 2; ++ch)
        {
            mixed->copyFrom (ch, 0, out.wet, ch, 0, out.wet.getNumSamples());
            mixed->addFrom (ch, offset, out.dry, ch, 0, out.dry.getNumSamples());
        }
        engine.playPreview (mixed, out.rate);
    }

    // the window is closed after the render, and never from inside one of its own buttons
    void finish (bool ok)
    {
        engine.stopPreview();
        const auto p = ok ? read() : RevParams();
        const int track = trackBox.getSelectedItemIndex();
        auto cb = apply;
        juce::Component::SafePointer<ReverseDialog> safe (this);
        juce::MessageManager::callAsync ([safe, ok, p, track, cb]
        {
            if (ok && cb) cb (p, track);
            if (safe != nullptr)
                if (auto* w = safe->findParentComponentOfClass<juce::DialogWindow>())
                    w->exitModalState (ok ? 1 : 0);
        });
    }

    Engine& engine;
    PluginLibrary* library;
    const Clip origin;
    Apply apply;
    const double barQuarters;
    std::vector<juce::PluginDescription> vstTypes;
    std::vector<Tag> tags;
    Doc scratch;                  // the plug-in window wants a Doc; its undo steps are never used
    std::unique_ptr<Insert> vst;  // after scratch: dies first, and with it the plug-in window

    GatePreview preview;
    juce::ComboBox lenMode, noteBox, engineBox, vstBox, rateBox, shapeBox, trackBox;
    juce::Slider seconds, bpm, room, damping, wet, pre, hz, depth, duty, attack, release, phase;
    juce::ToggleButton gateOn { "Rhythmic gate on" }, hzMode { "Hz" }, stepsOn { "16-step pattern" };
    juce::TextButton steps[16];
    juce::TextButton vstEdit { "Edit..." }, previewBtn { "Preview" }, stopBtn { "Stop" }, cancelBtn { "Cancel" },
        renderBtn { "Render" };
};
