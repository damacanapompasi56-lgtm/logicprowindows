#pragma once
#include "Inserts.h"
#include "ReverseReverb.h"
#include "RegionDialogs.h"

// the Reverse Reverb window, kept simple: length, reverb (built-in with three knobs, or a VST3 effect whose own window
// opens on top and stays usable), rhythmic gate (start speed, end speed, depth), a preview of the swell, Preview and
// Apply. everything else (shape, duty, attack/release, step pattern, pre-delay, tempo, target track) is under "Gelişmiş",
// closed by default. the window is not modal, so the plug-in window can be used while it is open
class ReverseDialog : public juce::Component, private juce::Timer
{
public:
    using Apply = std::function<void (const RevParams&, int)>; // settings, index of the track to put the swell on

    ReverseDialog (Engine& e, PluginLibrary* lib, const Clip& o, const RevParams& p, const juce::StringArray& tracks,
                   int track, Apply a)
        : engine (e), library (lib), origin (o), apply (std::move (a)), barQuarters (p.barQuarters)
    {
        // length
        lenMode.addItemList ({ tr ("Saniye"), tr ("Nota değeri (BPM)") }, 1);
        lenMode.setSelectedItemIndex (p.useBeats ? 1 : 0, juce::dontSendNotification);
        noteBox.addItemList (revNotes, 1);
        noteBox.setSelectedItemIndex (p.note, juce::dontSendNotification);
        seconds.slider.setValue (p.seconds, juce::dontSendNotification);

        // reverb
        engineBox.addItem (tr ("Dahili reverb"), 1);
        if (library != nullptr)
            for (auto& d : library->list.getTypes())
                if (! d.isInstrument) vstTypes.push_back (d);
        std::sort (vstTypes.begin(), vstTypes.end(), [] (const auto& x, const auto& y)
        {
            const bool rx = x.name.containsIgnoreCase ("verb"), ry = y.name.containsIgnoreCase ("verb"); // reverbs first
            return rx != ry ? rx : x.name.compareIgnoreCase (y.name) < 0;
        });
        for (size_t i = 0; i < vstTypes.size(); ++i)
            engineBox.addItem (vstTypes[i].name + "  (" + vstTypes[i].manufacturerName + ")", (int) i + 2);
        engineBox.setSelectedId (1, juce::dontSendNotification);
        if (p.useVst)
            for (size_t i = 0; i < vstTypes.size(); ++i)
                if (vstTypes[i].isDuplicateOf (p.vstDesc))
                {
                    engineBox.setSelectedId ((int) i + 2, juce::dontSendNotification);
                    loadVst (vstTypes[i], p.vstState.getSize() > 0 ? &p.vstState : nullptr);
                }
        engineBox.onChange = [this]
        {
            const int i = engineBox.getSelectedId() - 2;
            vst.reset();
            if (i >= 0 && i < (int) vstTypes.size()) loadVst (vstTypes[(size_t) i], nullptr);
            changed();
        };
        size.slider.setValue (p.room * 100.0, juce::dontSendNotification);
        damping.slider.setValue (p.damping * 100.0, juce::dontSendNotification);
        wet.slider.setValue (p.wet * 100.0, juce::dontSendNotification);
        editBtn.onClick = [this] { openVst(); };

        // gate
        gateOn.setButtonText (tr ("Ritmik gate"));
        gateOn.setToggleState (p.gate, juce::dontSendNotification);
        speedMode.addItemList ({ tr ("Nota"), "Hz" }, 1);
        speedMode.setSelectedItemIndex (p.useHz ? 1 : 0, juce::dontSendNotification);
        hzFrom = p.hzFrom;
        hzTo = p.hzTo;
        noteFrom = p.gateFrom;
        noteTo = p.gateTo;
        depth.slider.setValue (p.depth * 100.0, juce::dontSendNotification);
        swap.onClick = [this]
        {
            std::swap (hzFrom, hzTo);
            std::swap (noteFrom, noteTo);
            showSpeeds();
            changed();
        };
        swap.setTooltip (tr ("Yönü çevir: yavaştan hızlıya / hızlıdan yavaşa"));

        // advanced
        advanced.setButtonText (tr ("Gelişmiş"));
        advanced.setClickingTogglesState (true);
        advanced.onClick = [this] { layoutHeight(); };
        shapeBox.addItemList (revShapes, 1);
        shapeBox.setSelectedItemIndex (p.shape, juce::dontSendNotification);
        trackBox.addItemList (tracks, 1);
        trackBox.setSelectedItemIndex (juce::jmax (0, track), juce::dontSendNotification);
        stepsOn.setButtonText (tr ("16 adımlı desen"));
        stepsOn.setToggleState (p.steps, juce::dontSendNotification);
        duty.slider.setValue (p.duty * 100.0, juce::dontSendNotification);
        attack.slider.setValue (p.attack, juce::dontSendNotification);
        release.slider.setValue (p.release, juce::dontSendNotification);
        pre.slider.setValue (p.preDelay, juce::dontSendNotification);
        phase.slider.setValue (p.phase * 100.0, juce::dontSendNotification);
        bpm.slider.setValue (p.bpm, juce::dontSendNotification);
        for (int i = 0; i < 16; ++i)
        {
            auto& s = steps[i];
            s.setClickingTogglesState (true);
            s.setToggleState (p.pattern[i], juce::dontSendNotification);
            s.setColour (juce::TextButton::buttonOnColourId, theme::accent);
            s.onClick = [this] { changed(); };
            s.setWantsKeyboardFocus (false);
        }

        for (auto* c : std::initializer_list<juce::Component*> { &lenMode, &noteBox, &seconds, &engineBox, &size, &damping, &wet,
                                                                  &editBtn, &gateOn, &speedMode, &from, &to, &depth, &swap,
                                                                  &preview, &advanced, &previewBtn, &stopBtn, &cancelBtn,
                                                                  &renderBtn })
            addAndMakeVisible (c);
        for (auto* c : std::initializer_list<juce::Component*> { &shapeBox, &trackBox, &stepsOn, &duty, &attack, &release, &pre,
                                                                  &phase, &bpm })
            addChildComponent (c);
        for (auto& s : steps) addChildComponent (s);

        for (auto* c : { &lenMode, &noteBox, &speedMode, &shapeBox })
            c->onChange = [this] { showSpeeds(); changed(); };
        for (auto* k : { &seconds, &size, &damping, &wet, &depth, &duty, &attack, &release, &pre, &phase, &bpm })
            k->slider.onValueChange = [this] { changed(); };
        from.slider.onValueChange = [this] { readSpeeds(); changed(); };
        to.slider.onValueChange = [this] { readSpeeds(); changed(); };
        for (auto* t : { &gateOn, &stepsOn }) t->onClick = [this] { changed(); };

        previewBtn.onClick = [this] { runPreview(); };
        stopBtn.onClick = [this] { engine.stopPreview(); };
        cancelBtn.onClick = [this] { finish (false); };
        renderBtn.onClick = [this] { finish (true); };
        renderBtn.setColour (juce::TextButton::buttonColourId, theme::accent);
        for (auto* b : { &previewBtn, &stopBtn, &cancelBtn, &renderBtn }) b->setWantsKeyboardFocus (false);

        preview.owner = this;
        showSpeeds();
        changed();
        layoutHeight();
        startTimerHz (4);
    }

    ~ReverseDialog() override
    {
        engine.stopPreview();
        if (vst != nullptr && vst->window != nullptr) vst->window->setVisible (false);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        for (auto& t : tags)
        {
            g.setColour (t.heading ? theme::dim : theme::text);
            g.setFont (t.heading ? Fonts::semibold (10.5f) : Fonts::regular (12.5f));
            g.drawText (t.heading ? upper (t.text) : t.text, t.area, juce::Justification::centredLeft);
            if (t.heading)
            {
                g.setColour (theme::seam);
                g.fillRect (t.area.getX(), t.area.getBottom() + 1, getWidth() - 2 * t.area.getX(), 1);
            }
        }
    }

    void resized() override
    {
        tags.clear();
        auto r = getLocalBounds().reduced (18, 12);
        auto heading = [&] (const juce::String& text)
        {
            r.removeFromTop (4);
            tags.push_back ({ r.removeFromTop (16), text, true });
            r.removeFromTop (8);
        };

        auto bottom = r.removeFromBottom (32);
        renderBtn.setBounds (bottom.removeFromRight (110));
        bottom.removeFromRight (8);
        cancelBtn.setBounds (bottom.removeFromRight (84));
        previewBtn.setBounds (bottom.removeFromLeft (96));
        bottom.removeFromLeft (6);
        stopBtn.setBounds (bottom.removeFromLeft (70));
        r.removeFromBottom (12);

        heading (tr ("Süre"));
        auto len = r.removeFromTop (100);
        auto left = len.removeFromLeft (200);
        lenMode.setBounds (left.removeFromTop (26));
        left.removeFromTop (8);
        noteBox.setBounds (left.removeFromTop (26));
        seconds.setBounds (len.removeFromLeft (110));

        heading ("Reverb");
        auto rev = r.removeFromTop (104);
        auto revLeft = rev.removeFromLeft (200);
        engineBox.setBounds (revLeft.removeFromTop (26));
        revLeft.removeFromTop (8);
        editBtn.setBounds (revLeft.removeFromTop (26));
        for (auto* k : { &size, &damping, &wet }) k->setBounds (rev.removeFromLeft (100));

        heading (tr ("Ritmik gate"));
        auto gate = r.removeFromTop (104);
        auto gateLeft = gate.removeFromLeft (200);
        gateOn.setBounds (gateLeft.removeFromTop (26));
        gateLeft.removeFromTop (8);
        speedMode.setBounds (gateLeft.removeFromTop (26).removeFromLeft (110));
        from.setBounds (gate.removeFromLeft (100));
        swap.setBounds (gate.removeFromLeft (36).withSizeKeepingCentre (30, 26).translated (0, -6));
        to.setBounds (gate.removeFromLeft (100));
        depth.setBounds (gate.removeFromLeft (100));

        r.removeFromTop (6);
        preview.setBounds (r.removeFromTop (92));
        r.removeFromTop (10);
        advanced.setBounds (r.removeFromTop (24).removeFromLeft (120));

        const bool adv = advanced.getToggleState();
        for (auto* c : std::initializer_list<juce::Component*> { &shapeBox, &trackBox, &stepsOn, &duty, &attack, &release, &pre,
                                                                  &phase, &bpm })
            c->setVisible (adv);
        for (auto& s : steps) s.setVisible (adv);
        if (! adv) return;

        r.removeFromTop (6);
        auto row1 = r.removeFromTop (26);
        tags.push_back ({ row1.removeFromLeft (70), tr ("Şekil"), false });
        shapeBox.setBounds (row1.removeFromLeft (130));
        row1.removeFromLeft (20);
        tags.push_back ({ row1.removeFromLeft (80), tr ("Swell izi"), false });
        trackBox.setBounds (row1.removeFromLeft (200));
        r.removeFromTop (8);
        auto knobs = r.removeFromTop (96);
        for (auto* k : { &duty, &attack, &release, &pre, &phase, &bpm }) k->setBounds (knobs.removeFromLeft (92));
        r.removeFromTop (6);
        stepsOn.setBounds (r.removeFromTop (24).removeFromLeft (200));
        auto stepRow = r.removeFromTop (24);
        const int sw = stepRow.getWidth() / 16;
        for (auto& s : steps) s.setBounds (stepRow.removeFromLeft (sw).reduced (1, 0));
    }

private:
    struct Tag { juce::Rectangle<int> area; juce::String text; bool heading; };

    // the swell as it will look: the rendered audio after Preview, otherwise a rising sketch; the gate's gain on top
    struct SwellPreview : juce::Component
    {
        ReverseDialog* owner = nullptr;
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (theme::well);
            g.fillRoundedRectangle (r, 5.0f);
            if (owner == nullptr) return;
            const auto p = owner->read (false);
            const int n = juce::jmax (2, getWidth() - 12);
            const float mid = r.getCentreY(), half = r.getHeight() * 0.42f;

            std::vector<float> env ((size_t) n, 1.0f);
            if (p.gate)
            {
                const double rate = (double) n / revSeconds (p);
                if (revGateRamps (p)) gateRampEnvelope (p, rate, n, env.data());
                else gateEnvelope (p, 0.0, rate, n, env.data());
            }

            const auto& wet = owner->lastWet;
            for (int i = 0; i < n; ++i)
            {
                float a;
                if (wet.getNumSamples() > 0)
                {
                    const int s0 = (int) ((juce::int64) i * wet.getNumSamples() / n), s1 = juce::jmax (s0 + 1, (int) ((juce::int64) (i + 1) * wet.getNumSamples() / n));
                    a = juce::jmax (wet.getMagnitude (0, s0, s1 - s0), wet.getMagnitude (1, s0, s1 - s0));
                }
                else
                {
                    const float u = (float) i / (float) n;
                    a = 0.9f * u * u * (0.75f + 0.25f * std::sin ((float) i * 0.9f)) * env[(size_t) i];
                }
                g.setColour (juce::Colour (0xff7fb8f0).withAlpha (0.85f));
                const float h = juce::jmax (0.5f, juce::jmin (1.0f, a) * half);
                g.fillRect (r.getX() + 6.0f + (float) i, mid - h, 1.0f, h * 2.0f);
            }

            if (p.gate) // the gate's gain as a line
            {
                juce::Path line;
                for (int i = 0; i < n; ++i)
                {
                    const float x = r.getX() + 6.0f + (float) i, y = r.getBottom() - 6.0f - env[(size_t) i] * (r.getHeight() - 12.0f);
                    if (i == 0) line.startNewSubPath (x, y); else line.lineTo (x, y);
                }
                g.setColour (theme::amber);
                g.strokePath (line, juce::PathStrokeType (1.2f));
            }

            g.setColour (theme::dim);
            g.setFont (Fonts::regular (11.0f));
            g.drawText (juce::String (revSeconds (p), 2) + " s" + (p.gate ? tr ("  •  gate ") + owner->speedText() : juce::String())
                            + (wet.getNumSamples() > 0 ? juce::String() : tr ("  •  Preview ile gerçek dalga")),
                        r.reduced (8.0f, 4.0f), juce::Justification::topLeft);
        }
    };

    // speeds: notes (1/4 ... 1/32 T) as knob steps, or Hz
    bool hzMode() const { return speedMode.getSelectedItemIndex() == 1; }

    void showSpeeds()
    {
        const bool hz = hzMode();
        for (auto* k : { &from, &to })
        {
            if (hz)
            {
                k->slider.setRange (0.25, 40.0, 0.01);
                k->slider.setSkewFactorFromMidPoint (6.0);
                k->slider.textFromValueFunction = nullptr;
                k->slider.valueFromTextFunction = nullptr;
                k->slider.setTextValueSuffix (" Hz");
            }
            else
            {
                k->slider.setRange (0.0, 6.0, 1.0);
                k->slider.setSkewFactor (1.0);
                k->slider.setTextValueSuffix ({});
                k->slider.textFromValueFunction = [] (double v) { return revRates[juce::jlimit (0, 6, (int) v)]; };
                k->slider.valueFromTextFunction = [] (const juce::String& t)
                {
                    const int i = revRates.indexOf (t.trim(), true);
                    return (double) (i >= 0 ? i : 3);
                };
            }
        }
        from.slider.setValue (hz ? hzFrom : noteFrom, juce::dontSendNotification);
        to.slider.setValue (hz ? hzTo : noteTo, juce::dontSendNotification);
        from.slider.updateText();
        to.slider.updateText();
    }

    void readSpeeds()
    {
        if (hzMode()) { hzFrom = from.slider.getValue(); hzTo = to.slider.getValue(); }
        else { noteFrom = (int) from.slider.getValue(); noteTo = (int) to.slider.getValue(); }
    }

    juce::String speedText() const
    {
        return hzMode() ? juce::String (hzFrom, 1) + juce::String::fromUTF8 (" \xe2\x86\x92 ") + juce::String (hzTo, 1) + " Hz"
                        : revRates[noteFrom] + juce::String::fromUTF8 (" \xe2\x86\x92 ") + revRates[noteTo];
    }

    // withVst = false skips reading the plug-in's state (the preview repaints a lot)
    RevParams read (bool withVst = true) const
    {
        RevParams p;
        p.useBeats = lenMode.getSelectedItemIndex() == 1;
        p.seconds = seconds.slider.getValue();
        p.note = juce::jmax (0, noteBox.getSelectedItemIndex());
        p.bpm = bpm.slider.getValue();
        p.barQuarters = barQuarters;
        p.useVst = engineBox.getSelectedId() >= 2 && vst != nullptr;
        p.room = (float) (size.slider.getValue() / 100.0);
        p.damping = (float) (damping.slider.getValue() / 100.0);
        p.wet = (float) (wet.slider.getValue() / 100.0);
        p.preDelay = (float) pre.slider.getValue();
        if (withVst && p.useVst)
        {
            p.vstDesc = vst->plugin->getPluginDescription();
            vst->plugin->getStateInformation (p.vstState);
        }
        p.gate = gateOn.getToggleState();
        p.useHz = hzMode();
        p.gateFrom = noteFrom;
        p.gateTo = noteTo;
        p.hzFrom = hzFrom;
        p.hzTo = hzTo;
        p.rate = noteFrom;
        p.hz = hzFrom;
        p.depth = (float) (depth.slider.getValue() / 100.0);
        p.duty = (float) (duty.slider.getValue() / 100.0);
        p.shape = juce::jmax (0, shapeBox.getSelectedItemIndex());
        p.attack = (float) attack.slider.getValue();
        p.release = (float) release.slider.getValue();
        p.phase = (float) (phase.slider.getValue() / 100.0);
        p.steps = stepsOn.getToggleState();
        for (int i = 0; i < 16; ++i) p.pattern[i] = steps[i].getToggleState();
        return p;
    }

    void changed()
    {
        const bool beats = lenMode.getSelectedItemIndex() == 1, vstOn = engineBox.getSelectedId() >= 2, gate = gateOn.getToggleState();
        seconds.setEnabled (! beats);
        noteBox.setEnabled (beats);
        for (auto* k : { &size, &damping, &wet }) k->setVisible (! vstOn);
        editBtn.setVisible (vstOn);
        editBtn.setEnabled (vst != nullptr);
        for (auto* c : std::initializer_list<juce::Component*> { &speedMode, &from, &to, &depth, &swap, &shapeBox, &duty, &attack,
                                                                  &release, &phase, &stepsOn })
            c->setEnabled (gate);
        for (auto& s : steps) s.setEnabled (gate && stepsOn.getToggleState());
        lastWet.setSize (0, 0); // the old render no longer matches
        preview.repaint();
    }

    void layoutHeight()
    {
        setSize (560, advanced.getToggleState() ? 820 : 620);
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) w->setSize (getWidth(), getHeight() + w->getTitleBarHeight());
        resized();
    }

    void loadVst (const juce::PluginDescription& d, const juce::MemoryBlock* state)
    {
        juce::String error;
        vst = library != nullptr ? engine.makeInsert (library->format, d, error, state) : nullptr;
        if (vst == nullptr)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, d.name, error);
    }

    // the plug-in's own window, on top of this one and fully usable (this window is not modal)
    void openVst()
    {
        if (vst == nullptr) return;
        openPluginWindow (*vst, scratch, "Reverse Reverb", nullptr, nullptr, true);
        if (vst->window != nullptr)
        {
            auto* w = vst->window.get();
            if (auto* mine = getTopLevelComponent())
                w->setTopLeftPosition (juce::jmax (0, mine->getRight() + 8), mine->getY());
            w->toFront (true);
        }
    }

    // the swell followed by the region, so it can be judged in context. the open plug-in is used as it is now
    void runPreview()
    {
        RevOut out;
        juce::String error;
        if (! renderReverseReverb (read(), origin, library != nullptr ? &library->format : nullptr, out, error,
                                   vst != nullptr ? vst->plugin.get() : nullptr))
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
        lastWet.makeCopyOf (out.wet);
        preview.repaint();
        engine.playPreview (mixed, out.rate);
    }

    // the window is closed after the render, and never from inside one of its own buttons
    void finish (bool ok)
    {
        engine.stopPreview();
        const auto p = ok ? read() : RevParams();
        const int track = trackBox.getSelectedItemIndex();
        auto cb = apply;
        if (ok && cb) cb (p, track);
        if (vst != nullptr && vst->window != nullptr) vst->window->setVisible (false);
        ToolWindow::close (this);
    }

    void timerCallback() override // plug-in edits change the sound: the shown render is out of date
    {
        if (vst != nullptr && vst->edited.exchange (false)) { lastWet.setSize (0, 0); preview.repaint(); }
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
    juce::AudioBuffer<float> lastWet;
    double hzFrom = 2.0, hzTo = 12.0;
    int noteFrom = 1, noteTo = 5;

    SwellPreview preview;
    juce::ComboBox lenMode, noteBox, engineBox, speedMode, shapeBox, trackBox;
    Knob seconds { tr ("Süre"), 0.05, 10.0, 1.5, 0.01, " s" },
        size { tr ("Boyut"), 0.0, 100.0, 70.0, 1.0, " %" }, damping { "Damping", 0.0, 100.0, 50.0, 1.0, " %" },
        wet { "Wet", 0.0, 100.0, 80.0, 1.0, " %" },
        from { tr ("Başlangıç hızı"), 0.0, 6.0, 1.0, 1.0 }, to { tr ("Bitiş hızı"), 0.0, 6.0, 5.0, 1.0 },
        depth { tr ("Derinlik"), 0.0, 100.0, 100.0, 1.0, " %" },
        duty { tr ("Açık kalma"), 1.0, 100.0, 50.0, 1.0, " %" }, attack { "Attack", 0.0, 200.0, 2.0, 0.1, " ms" },
        release { "Release", 0.0, 500.0, 20.0, 0.1, " ms" }, pre { "Pre-delay", 0.0, 250.0, 0.0, 1.0, " ms" },
        phase { "Faz", 0.0, 100.0, 0.0, 1.0, " %" }, bpm { "BPM", 20.0, 300.0, 120.0, 0.1 };
    juce::ToggleButton gateOn, stepsOn, advanced;
    juce::TextButton steps[16];
    IconButton swap { tr ("Yönü çevir"), icons::swapArrows(), theme::accent };
    juce::TextButton editBtn { tr ("Plug-in'i aç (Edit)…") }, previewBtn { "Preview" }, stopBtn { tr ("Durdur") },
        cancelBtn { tr ("Vazgeç") }, renderBtn { tr ("Uygula") };
};
