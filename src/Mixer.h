#pragma once
#include "Inserts.h"
#include "Project.h"
#include "Timeline.h"
#include "Look.h"

inline void addBusItems (juce::PopupMenu& menu, Engine& engine, Channel& channel, Channel* current,
                         std::function<void (Channel*)> pick)
{
    for (auto* bus : engine.targetsFor (channel))
        menu.addItem (bus->name, true, bus == current, [pick, bus] { pick (bus); });
    menu.addItem ("New Bus", [&engine, pick] { pick (&engine.add (true)); });
}

// empty: click for the bus menu. filled: drag = level, double-click = 0 dB, right-click = menu
class SendView : public juce::Slider
{
public:
    SendView (Engine& e, Channel& c, int i, Doc& d, std::function<void()> onChange)
        : engine (e), channel (c), send (c.sends[i]), changed (std::move (onChange)), doc (d)
    {
        setSliderStyle (juce::Slider::LinearBar);
        getProperties().set ("fill", true); // the look draws the send level as a bar
        setTextBoxIsEditable (false);
        setScrollWheelEnabled (false);
        textFromValueFunction = [this] (double v)
        {
            if (send.target == nullptr) return juce::String ("+");
            return juce::String (send.pre ? "PRE " : "") + send.target->name + "  " + juce::String (v, 1);
        };
        setRange (-60.0, 6.0, 0.1);
        setDoubleClickReturnValue (true, 0.0);
        setValue (send.target != nullptr ? juce::Decibels::gainToDecibels (send.gain.load(), -60.0f) : -60.0f,
                  juce::dontSendNotification);
        updateText();
        onValueChange = [this]
        {
            doc.touch();
            if (send.target != nullptr)
                send.gain = juce::Decibels::decibelsToGain ((float) getValue(), -60.0f);
        };
        onDragStart = [this] { startGain = send.gain; };
        onDragEnd = [this] // one undo step per drag or double-click
        {
            const float a = startGain, b = send.gain;
            if (a != b) doc.push ([g = &send.gain, a] { *g = a; }, [g = &send.gain, b] { *g = b; });
        };
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (send.target == nullptr || e.mods.isPopupMenu()) showMenu();
        else Slider::mouseDown (e);
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (send.target != nullptr) Slider::mouseDoubleClick (e);
    }

private:
    void showMenu()
    {
        juce::PopupMenu menu;
        if (send.target != nullptr)
        {
            menu.addItem ("Pre Fader", true, send.pre, [this] { doc.flag (send.pre, true); changed(); });
            menu.addItem ("Post Fader", true, ! send.pre, [this] { doc.flag (send.pre, false); changed(); });
            menu.addItem ("No Send", [this] { doc.route (engine, send.target, nullptr); changed(); });
            menu.addSeparator();
        }
        addBusItems (menu, engine, channel, send.target, [this] (Channel* bus)
        {
            if (send.target == nullptr) send.gain = juce::Decibels::decibelsToGain (-12.0f);
            doc.route (engine, send.target, bus);
            changed();
        });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
    }

    Engine& engine;
    Channel& channel;
    Send& send;
    std::function<void()> changed;
    Doc& doc;
    float startGain = 0.0f;
};

class Strip : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    std::function<void()> onClearSolo, onChanged, onDelete, onGroupMoved;
    int number = 0; // shown above the name bar; 0 = none

    static constexpr int slotH = 13;

    struct Rows
    {
        juce::Rectangle<int> setting, eq, input, fx, sends, output, group, automation, icon, pan, db, fader, ms, number, name;
    };

    // top to bottom as in Logic; the fader takes what is left. the label column on the left uses the same rows
    static Rows layoutRows (int w, int h)
    {
        auto r = juce::Rectangle<int> (0, 0, w, h).reduced (3, 4);
        auto take = [&r] (int height, int gap) { auto a = r.removeFromTop (height); r.removeFromTop (gap); return a; };

        Rows s;
        s.setting    = take (15, 2);
        s.eq         = take (34, 3);
        s.input      = take (15, 3);
        s.fx         = take (Channel::numInserts * slotH, 3);
        s.sends      = take (Channel::numSends * slotH, 3);
        s.output     = take (15, 2);
        s.group      = take (15, 2);
        s.automation = take (15, 4);
        s.icon       = take (22, 2);
        s.pan        = take (30, 2);
        s.db         = take (16, 3);
        s.name = r.removeFromBottom (18);
        r.removeFromBottom (2);
        s.number = r.removeFromBottom (12);
        s.ms = r.removeFromBottom (17);
        r.removeFromBottom (3);
        s.fader = r;
        return s;
    }

    Strip (Channel& c, Engine& e, PluginLibrary& lib, Doc& d)
        : channel (c), engine (e), library (lib), master (&c == &e.master), track (! master && ! c.isBus), doc (d)
    {
        title.setText (c.name, juce::dontSendNotification);
        title.setJustificationType (juce::Justification::centred);
        title.setEditable (false, ! master); // double-click renames
        title.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        title.setColour (juce::Label::backgroundColourId, c.colour.darker (0.25f));
        title.setColour (juce::Label::textColourId, juce::Colours::white);
        title.addMouseListener (this, false);
        title.onTextChange = [this]
        {
            const auto name = title.getText().trim();
            if (name.isNotEmpty()) channel.name = name;
            onChanged(); // sends and outputs show bus names
        };

        input.setButtonText (! track ? c.name : juce::String (inputNames[juce::jlimit (0, 2, c.inputSel.load())]));
        input.setEnabled (track);
        input.onClick = [this] { showInputMenu(); };
        output.setButtonText (master ? juce::String ("Device")
                                     : c.output != nullptr ? c.output->name : juce::String ("Master"));
        output.onClick = [this] { showOutputMenu(); };
        autoBtn.setTooltip ("Automation mode");
        autoBtn.onClick = [this]
        {
            juce::Component::SafePointer<Strip> safe (this);
            showAutoMenu (engine, doc, channel, autoBtn, [safe] { if (safe != nullptr) safe->showAuto(); });
        };

        for (int i = 0; i < Channel::numInserts; ++i)
            addAndMakeVisible (slots.add (new SlotView (engine, library, c, i, doc)));
        if (! master)
            for (int i = 0; i < Channel::numSends; ++i)
                addAndMakeVisible (sends.add (new SendView (engine, c, i, doc, [this] { onChanged(); })));

        mono.setClickingTogglesState (true);
        mono.setToggleState (c.mono, juce::dontSendNotification);
        mono.setButtonText (monoText (c.mono));
        mono.setTooltip ("Mono / Stereo");
        mono.onClick = [this]
        {
            flag (channel.mono, mono.getToggleState());
            mono.setButtonText (monoText (channel.mono));
        };
        invert.setButtonText (juce::String::fromUTF8 ("\xc3\x98"));
        invert.setTooltip ("Phase invert");
        invert.setClickingTogglesState (true);
        invert.setToggleState (c.invert, juce::dontSendNotification);
        invert.setColour (juce::TextButton::buttonOnColourId, theme::accent);
        invert.onClick = [this] { flag (channel.invert, invert.getToggleState()); };

        pan.setSliderStyle (juce::Slider::RotaryVerticalDrag);
        pan.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        pan.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        pan.setRange (-1.0, 1.0, 0.01);
        pan.setValue (c.pan, juce::dontSendNotification);
        pan.setDoubleClickReturnValue (true, 0.0);
        pan.setTitle (c.name + " pan");
        pan.onValueChange = [this] { channel.pan = (float) pan.getValue(); };
        trackUndo (pan, [ch = &c] (double v) { ch->pan = (float) v; }, &c.touchPan);

        showGroup();
        group.setTooltip ("Fader group");
        group.onClick = [this] { showGroupMenu(); };

        fader.setSliderStyle (juce::Slider::LinearVertical);
        fader.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        fader.setRange (-60.0, 6.0, 0.1);
        fader.setSkewFactorFromMidPoint (-12.0);
        fader.setValue (juce::Decibels::gainToDecibels (c.gain.load(), -60.0f), juce::dontSendNotification);
        fader.setDoubleClickReturnValue (true, 0.0);
        fader.setTitle (c.name + " level");
        fader.onValueChange = [this]
        {
            if (! dragging) startGesture(); // typed value
            const double value = fader.getValue(), delta = value - gesture.front().second;
            for (auto& [ch, db] : gesture) // the others keep their offsets; a silent one stays silent
            {
                const double next = ch == &channel ? value : db <= -59.95 ? db : juce::jlimit (-60.0, 6.0, db + delta);
                ch->gain = juce::Decibels::decibelsToGain ((float) next, -60.0f);
            }
            updateDb();
            if (gesture.size() > 1) onGroupMoved();
            if (! dragging) pushLevels();
        };
        fader.onDragStart = [this] { startGesture(); dragging = true; channel.touchGain = true; };
        fader.onDragEnd = [this] { dragging = false; channel.touchGain = false; pushLevels(); };

        dbBox.setEditable (true, false); // click to type a level
        dbBox.setJustificationType (juce::Justification::centred);
        dbBox.setFont (juce::Font (juce::FontOptions (10.0f)));
        dbBox.setColour (juce::Label::backgroundColourId, juce::Colour (0xff11151a));
        dbBox.setColour (juce::Label::outlineColourId, juce::Colour (0xff0d1014));
        dbBox.setColour (juce::Label::textColourId, juce::Colours::white);
        dbBox.onTextChange = [this]
        {
            const auto text = dbBox.getText();
            fader.setValue (text.containsIgnoreCase ("inf") ? -60.0 : text.getDoubleValue(), juce::sendNotificationSync);
            updateDb();
        };

        mute.setClickingTogglesState (true);
        solo.setClickingTogglesState (true);
        mute.setToggleState (c.mute, juce::dontSendNotification);
        solo.setToggleState (c.solo, juce::dontSendNotification);
        mute.setColour (juce::TextButton::buttonOnColourId, theme::mute);
        solo.setColour (juce::TextButton::buttonOnColourId, theme::solo);
        for (auto* b : { &mute, &solo })
            b->setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1c1c1c));
        arm.setClickingTogglesState (true);
        arm.setToggleState (c.armed, juce::dontSendNotification);
        arm.setColour (juce::TextButton::buttonOnColourId, theme::rec);
        arm.setTooltip ("Record enable");
        arm.onClick = [this] { channel.armed = arm.getToggleState(); };
        mute.onClick = [this] { flag (channel.mute, mute.getToggleState()); };
        solo.onClick = [this]
        {
            if (juce::ModifierKeys::currentModifiers.isAltDown()) onClearSolo(); // Alt-click: all solos off
            else flag (channel.solo, solo.getToggleState());
        };

        for (auto* comp : std::initializer_list<juce::Component*> { &title, &input, &output, &pan, &mute, &fader, &dbBox })
            addAndMakeVisible (comp);
        input.setVisible (! master);
        if (! master)
            for (auto* comp : std::initializer_list<juce::Component*> { &autoBtn, &solo, &mono, &invert, &group })
                addAndMakeVisible (comp);
        if (track) addAndMakeVisible (arm);
        for (auto* b : std::initializer_list<juce::Button*> { &input, &output, &autoBtn, &arm, &mute, &solo, &mono, &invert, &group })
            b->setWantsKeyboardFocus (false); // so Space and the other shortcuts stay with the window
        showAuto();
        updateDb();
    }

    void syncFader() // another strip of the group moved this channel
    {
        if (fader.isMouseButtonDown()) return;
        fader.setValue (dbOf (channel), juce::dontSendNotification);
        updateDb();
    }

    void clearSolo()
    {
        solo.setToggleState (false, juce::dontSendNotification);
        channel.solo = false;
    }

    void tick() // 30 Hz: instant attack, 30 dB/s fall, peak hold 1.5 s, latched clip light
    {
        if (channel.autoMode != autoOff) // the engine moves the controls; a held control is the person's
        {
            if (! fader.isMouseButtonDown())
                fader.setValue (juce::Decibels::gainToDecibels (channel.gain.load(), -60.0f), juce::dontSendNotification);
            updateDb();
            if (! pan.isMouseButtonDown())
                pan.setValue (channel.pan, juce::dontSendNotification);
        }

        for (int s = 0; s < 2; ++s)
        {
            const float db = juce::Decibels::gainToDecibels (channel.peak[s].exchange (0.0f), -60.0f);
            level[s] = juce::jmax (db, level[s] - 1.0f);
            clipped = clipped || db > 0.0f;
            peakMax = juce::jmax (peakMax, db);
            if (level[s] >= hold[s]) { hold[s] = level[s]; age[s] = 0; }
            else if (++age[s] > 45) hold[s] = juce::jmax (level[s], hold[s] - 1.0f);
        }
        repaint (meter.expanded (0, 6));
        repaint (peakBox);
        repaint (rows.eq); // the curve follows the EQ window
        for (auto* s : slots) s->repaint(); // bypass can be switched in a plug-in window
    }

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return track && juce::File (files[0]).hasFileExtension ("wav;mp3;flac");
    }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        double at = engine.position;
        for (auto& f : files)
        {
            const double len = importClip (engine, doc, channel, juce::File (f), at);
            if (len > 0.0) at += len;
        }
        onChanged();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && ! master)
            showChannelMenu();
        else if (e.eventComponent == this && rows.eq.contains (e.getPosition()))
            openEq();
        else if (e.eventComponent == this && (meter.contains (e.getPosition()) || peakBox.contains (e.getPosition())))
        {
            clipped = false;
            peakMax = -60.0f;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        g.setGradientFill (juce::ColourGradient (theme::panel.brighter (0.06f), 0.0f, 0.0f,
                                                 theme::bg, 0.0f, (float) b.getHeight(), false));
        g.fillRect (b);
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRect (0, 0, 1, b.getHeight());              // light left edge
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (b.getRight() - 1, 0, 1, b.getHeight()); // divider between strips
        if (master) g.fillRect (0, 0, 2, b.getHeight());

        // parts that have no function yet are drawn only, as in the reference
        {
            const auto f = rows.setting.toFloat();
            g.setColour (theme::slot);
            g.fillRoundedRectangle (f, 5.0f);
            g.setColour (juce::Colour (0xff0d1014));
            g.drawRoundedRectangle (f.reduced (0.5f), 5.0f, 1.0f);
            g.setColour (theme::dim);
            g.setFont (juce::Font (juce::FontOptions (9.0f)));
            g.drawText ("Setting", rows.setting, juce::Justification::centred);

            const auto eq = rows.eq.toFloat();
            g.setColour (juce::Colour (0xff11151a));
            g.fillRoundedRectangle (eq, 4.0f);
            g.setColour (juce::Colour (0xff0d1014));
            g.drawRoundedRectangle (eq.reduced (0.5f), 4.0f, 1.0f);
            if (auto* insert = eqInsert())
            {
                g.setColour (insert->bypass ? theme::dim : juce::Colour (0xff4fa8d8));
                g.strokePath (static_cast<ChannelEq*> (insert->plugin.get())->curve (eq.reduced (3.0f)),
                              juce::PathStrokeType (1.2f));
            }
            else
            {
                g.setColour (theme::accent.withAlpha (0.8f));
                g.fillRect (eq.getX() + 3.0f, eq.getCentreY(), eq.getWidth() - 6.0f, 1.0f);
            }
        }

        const auto icon = (master ? rows.icon : rows.icon.withTrimmedRight (24)).toFloat().withSizeKeepingCentre (18.0f, 18.0f);
        g.setGradientFill (juce::ColourGradient (channel.colour.brighter (0.3f), 0.0f, icon.getY(),
                                                 channel.colour.darker (0.5f), 0.0f, icon.getBottom(), false));
        g.fillEllipse (icon);
        g.setColour (juce::Colour (0xff111111));
        g.drawEllipse (icon, 1.0f);

        if (number > 0)
        {
            g.setColour (theme::dim);
            g.setFont (juce::Font (juce::FontOptions (9.0f)));
            g.drawText (juce::String (number), rows.number, juce::Justification::centred);
        }

        // highest level so far; click it (or the meter) to reset
        const auto pb = peakBox.toFloat();
        g.setColour (juce::Colour (0xff11151a));
        g.fillRoundedRectangle (pb, 4.0f);
        g.setColour (juce::Colour (0xff0d1014));
        g.drawRoundedRectangle (pb.reduced (0.5f), 4.0f, 1.0f);
        const bool silent = peakMax <= -59.5f;
        g.setColour (clipped || peakMax > 0.0f ? theme::rec
                                               : silent ? theme::dim : juce::Colour (0xff45d6c4));
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText (silent ? juce::String ("-inf") : juce::String (peakMax, 1), peakBox, juce::Justification::centred);

        // dB scale and the segmented meter, both on the fader's own scale
        auto yOf = [this] (float db)
        {
            return fader.getY() + juce::roundToInt (fader.getPositionOfValue (juce::jlimit (-60.0f, 6.0f, db)));
        };
        const int top = yOf (6.0f), bottom = yOf (-60.0f);
        if (bottom - top < 12) return;

        static const std::pair<float, const char*> ticks[] {
            { 6.0f, "6" }, { 3.0f, "3" }, { 0.0f, "0" }, { -3.0f, "3" }, { -6.0f, "6" }, { -10.0f, "10" },
            { -15.0f, "15" }, { -20.0f, "20" }, { -30.0f, "30" }, { -40.0f, "40" }, { -60.0f, "60" } };
        g.setFont (juce::Font (juce::FontOptions (7.5f)));
        for (auto& [db, text] : ticks)
        {
            const int ty = yOf (db);
            g.setColour (db == 0.0f ? juce::Colour (0xffd2d2d2) : juce::Colour (0xff8a8a8a));
            g.drawText (text, scale.getX(), ty - 5, scale.getWidth() - 4, 10, juce::Justification::centredRight);
            g.fillRect (scale.getRight() - 2, ty, 2, 1);
        }

        auto colourAt = [] (float db)
        {
            return db <= -12.0f ? juce::Colour (0xff2fc4b2) : db <= -3.0f ? theme::accent : theme::rec;
        };

        for (int s = 0; s < 2; ++s)
        {
            const int x = meter.getX() + s * 6;
            g.setColour (juce::Colour (0xff0d1014));
            g.fillRect (x, top, 5, bottom - top);

            for (int yy = bottom - 2; yy >= top; yy -= 3) // 2 px segments with 1 px between
            {
                const float db = (float) fader.proportionOfLengthToValue ((float) (bottom - yy - 1) / (float) (bottom - top));
                if (db > level[s]) break;
                g.setColour (colourAt (db));
                g.fillRect (x, yy, 5, 2);
            }

            if (hold[s] > -59.0f)
            {
                g.setColour (colourAt (hold[s]));
                g.fillRect (x, yOf (hold[s]) - 1, 5, 2);
            }
        }

        if (clipped)
        {
            g.setColour (juce::Colour (0xffe5534b));
            g.fillRect (meter.getX(), top - 5, 11, 3);
        }
    }

    void resized() override
    {
        rows = layoutRows (getWidth(), getHeight());
        title.setBounds (rows.name);

        auto in = rows.input;
        if (! master) mono.setBounds (in.removeFromLeft (17).withTrimmedRight (1));
        input.setBounds (in);
        output.setBounds (rows.output);
        group.setBounds (rows.group);
        autoBtn.setBounds (rows.automation); // the master keeps the space so faders line up

        auto ic = rows.icon;
        invert.setBounds (ic.removeFromRight (24).withSizeKeepingCentre (22, 16));

        for (int i = 0; i < slots.size(); ++i)
            slots[i]->setBounds (rows.fx.getX(), rows.fx.getY() + i * slotH, rows.fx.getWidth(), slotH - 1);
        for (int i = 0; i < sends.size(); ++i)
            sends[i]->setBounds (rows.sends.getX(), rows.sends.getY() + i * slotH, rows.sends.getWidth(), slotH - 1);

        pan.setBounds (rows.pan.withSizeKeepingCentre (30, 30));

        auto d = rows.db;
        dbBox.setBounds (d.removeFromLeft (d.getWidth() / 2 - 1));
        peakBox = d.withTrimmedLeft (2);

        auto ms = rows.ms;
        if (track)
        {
            const int third = ms.getWidth() / 3;
            mute.setBounds (ms.removeFromLeft (third).reduced (1, 0));
            solo.setBounds (ms.removeFromLeft (third).reduced (1, 0));
            arm.setBounds (ms.reduced (1, 0));
        }
        else
        {
            mute.setBounds (master ? ms : ms.removeFromLeft (ms.getWidth() / 2).reduced (1, 0));
            solo.setBounds (ms.reduced (1, 0));
        }

        auto z = rows.fader;
        scale = z.removeFromLeft (20);
        fader.setBounds (z.removeFromLeft (32));
        const int top = fader.getY() + juce::roundToInt (fader.getPositionOfValue (6.0));
        const int bottom = fader.getY() + juce::roundToInt (fader.getPositionOfValue (-60.0));
        meter = juce::Rectangle<int>::leftTopRightBottom (fader.getRight() + 6, top, fader.getRight() + 17, bottom);
    }

private:
    static double dbOf (const Channel& c) { return juce::Decibels::gainToDecibels (c.gain.load(), -60.0f); }

    Insert* eqInsert() const // the first Channel EQ of this channel, or nullptr
    {
        for (auto& slot : channel.inserts)
            if (slot != nullptr && dynamic_cast<ChannelEq*> (slot->plugin.get()) != nullptr)
                return slot.get();
        return nullptr;
    }

    // as in Logic: opens the channel's EQ, first putting one in the first free slot if there is none
    void openEq()
    {
        if (eqInsert() == nullptr)
        {
            int free = 0;
            while (free < Channel::numInserts && channel.inserts[free] != nullptr) ++free;

            juce::String error ("No free insert slot");
            auto made = free < Channel::numInserts
                            ? engine.makeInsert (library.format, ChannelEq::describe(), error) : nullptr;
            if (made == nullptr)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Channel EQ", error);
                return;
            }
            doc.replaceInsert (engine, channel, free, std::move (made));
            repaint();
        }
        openPluginWindow (*eqInsert(), doc, channel.name);
    }

    // this channel first, then the rest of its group, with the levels they start from
    void startGesture()
    {
        gesture = { { &channel, dbOf (channel) } };
        if (channel.group == 0) return;
        for (auto* list : { &engine.tracks, &engine.buses })
            for (auto& c : *list)
                if (c.get() != &channel && c->group == channel.group)
                    gesture.emplace_back (c.get(), dbOf (*c));
    }

    // one undo step for every level the gesture changed
    void pushLevels()
    {
        std::vector<std::tuple<Channel*, float, float>> moved;
        for (auto& [ch, db] : gesture)
        {
            const float before = juce::Decibels::decibelsToGain ((float) db, -60.0f), after = ch->gain;
            if (std::abs (before - after) > 1.0e-6f) moved.emplace_back (ch, before, after);
        }
        if (moved.empty()) return;
        auto set = [moved] (bool redo) { for (auto& [ch, a, b] : moved) ch->gain = redo ? b : a; };
        doc.push ([set] { set (false); }, [set] { set (true); });
    }

    void showGroup()
    {
        group.setButtonText (channel.group == 0 ? juce::String() : "Group " + juce::String (channel.group));
    }

    void showGroupMenu()
    {
        juce::PopupMenu menu;
        for (int i = 0; i <= 8; ++i)
            menu.addItem (i == 0 ? juce::String ("No Group") : "Group " + juce::String (i), true, channel.group == i,
                          [this, i] { channel.group = i; showGroup(); doc.touch(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (group));
    }

    static juce::String monoText (bool mono)
    {
        return juce::String::fromUTF8 (mono ? "\xe2\x97\x8b" : "\xe2\x88\x9e"); // circle = mono, infinity = stereo
    }

    void updateDb()
    {
        const double v = fader.getValue();
        dbBox.setText (v <= -59.95 ? juce::String ("-inf") : juce::String (v, 1), juce::dontSendNotification);
    }

    // the change is already made; this records it for undo (the strip is rebuilt after an undo)
    void flag (std::atomic<bool>& f, bool after) { doc.flag (f, after); }

    // one undo step per drag, double-click or wheel gesture; apply must not capture the strip.
    // `touch` is raised while the control is held, which is what Touch and Latch automation listen to
    void trackUndo (juce::Slider& s, std::function<void (double)> apply, std::atomic<bool>* touch = nullptr)
    {
        auto start = std::make_shared<double> (0.0);
        s.onDragStart = [&s, start, touch]
        {
            *start = s.getValue();
            if (touch != nullptr) *touch = true;
        };
        s.onDragEnd = [this, &s, start, apply, touch]
        {
            if (touch != nullptr) *touch = false;
            const double before = *start, after = s.getValue();
            if (before != after)
                doc.push ([apply, before] { apply (before); }, [apply, after] { apply (after); });
        };
    }

    void showOutputMenu()
    {
        if (master) return;
        juce::PopupMenu menu;
        menu.addItem ("Master", true, channel.output == nullptr,
                      [this] { doc.route (engine, channel.output, nullptr); onChanged(); });
        addBusItems (menu, engine, channel, channel.output,
                     [this] (Channel* bus) { doc.route (engine, channel.output, bus); onChanged(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (output));
    }

    void showChannelMenu()
    {
        static const std::pair<const char*, juce::uint32> colours[] {
            { "Red", 0xffe5534b }, { "Orange", 0xffe8833a }, { "Yellow", 0xffe6d34a }, { "Green", 0xff57c05a },
            { "Teal", 0xff2ec4a6 }, { "Blue", 0xff4a90e2 }, { "Purple", 0xff9b6ddf }, { "Pink", 0xffe56ba8 } };

        juce::PopupMenu colourMenu;
        for (auto& [name, argb] : colours)
            colourMenu.addItem (name, [this, value = argb] { channel.colour = juce::Colour (value); onChanged(); });

        juce::PopupMenu menu;
        menu.addItem ("Rename", [this] { title.showEditor(); });
        menu.addSubMenu ("Color", colourMenu);
        menu.addSeparator();
        menu.addItem ("Delete Channel", [this] { confirmDelete(); });
        menu.showMenuAsync (juce::PopupMenu::Options());
    }

    void confirmDelete()
    {
        juce::Component::SafePointer<Strip> safe (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete Channel",
                                            "Delete " + channel.name + "? There is no undo.", "Delete", "Cancel",
                                            this, juce::ModalCallbackFunction::create ([safe] (int ok)
                                            {
                                                if (ok != 0 && safe != nullptr) safe->onDelete();
                                            }));
    }

    void showInputMenu()
    {
        juce::PopupMenu menu;
        for (int i = 0; i < 3; ++i)
            menu.addItem (inputNames[i], true, channel.inputSel == i, [this, i]
            {
                channel.inputSel = i;
                input.setButtonText (inputNames[i]);
                doc.touch();
            });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (input));
    }

    void showAuto()
    {
        const int m = channel.autoMode;
        autoBtn.setButtonText (autoName (m));
        autoBtn.setColour (juce::TextButton::buttonColourId, autoColour (m));
    }

    static constexpr const char* inputNames[3] { "In 1", "In 2", "In 1+2" };

    Channel& channel;
    Engine& engine;
    PluginLibrary& library;
    const bool master, track;
    Doc& doc;
    juce::Label title;
    juce::TextButton input, output, mono, invert, mute { "M" }, solo { "S" }, arm { "R" }, autoBtn { "Off" }, group;
    std::vector<std::pair<Channel*, double>> gesture;
    bool dragging = false;
    juce::OwnedArray<SlotView> slots;
    juce::OwnedArray<SendView> sends;
    juce::Slider pan, fader;
    juce::Label dbBox;
    Rows rows;
    juce::Rectangle<int> scale, peakBox, meter;
    float level[2] { -60.0f, -60.0f }, hold[2] { -60.0f, -60.0f }, peakMax = -60.0f;
    int age[2] { 0, 0 };
    bool clipped = false;
};

// offline render of the master output to a WAV file, on a background thread with a progress window
struct Bounce : juce::ThreadWithProgressWindow
{
    Bounce (Engine& e, juce::File f, int b, double r, double t, std::function<void (juce::String)> d)
        : ThreadWithProgressWindow ("Bounce", true, true), engine (e), file (std::move (f)), bits (b), rate (r),
          tail (t), done (std::move (d)) {}

    ~Bounce() override { stopThread (5000); }

    void run() override
    {
        file.deleteFile(); // the output stream would append to an existing file
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer;
        if (stream != nullptr)
            writer.reset (wav.createWriterFor (stream.get(), rate, 2, bits, {}, 0)); // 32 bit = float
        if (writer == nullptr)
        {
            error = "Cannot write " + file.getFullPathName();
            return;
        }
        stream.release(); // the writer owns it now

        const auto total = (juce::int64) std::ceil (juce::jmax (engine.lengthSeconds() + tail, engine.fxEndSeconds()) * rate);
        juce::AudioBuffer<float> block (2, 512);
        for (juce::int64 pos = 0; pos < total && ! threadShouldExit(); pos += 512)
        {
            const int n = (int) juce::jmin<juce::int64> (512, total - pos);
            engine.renderOffline (block, n);
            writer->writeFromAudioSampleBuffer (block, 0, n);
            setProgress ((double) pos / (double) total);
        }
    }

    void threadComplete (bool cancelled) override
    {
        if (cancelled) file.deleteFile();
        done (cancelled ? juce::String() : error);
    }

    Engine& engine;
    juce::File file;
    int bits;
    double rate, tail;
    std::function<void (juce::String)> done;
    juce::String error;
};

// the row names on the left of the mixer, lined up with the strips
struct LabelColumn : juce::Component
{
    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (getWidth() - 1, 0, 1, getHeight());

        const auto r = Strip::layoutRows (80, getHeight());
        g.setFont (juce::Font (juce::FontOptions (8.5f)));
        g.setColour (theme::dim);
        auto row = [&] (juce::Rectangle<int> a, const char* text, bool top = false)
        {
            g.drawText (text, 0, a.getY() + (top ? 2 : 0), getWidth() - 5, top ? 10 : a.getHeight(),
                        juce::Justification::centredRight);
        };
        row (r.setting, "Setting");
        row (r.eq, "EQ", true);
        row (r.input, "Input");
        row (r.fx, "Audio FX", true);
        row (r.sends, "Sends", true);
        row (r.output, "Output");
        row (r.group, "Group");
        row (r.automation, "Automation");
        row (r.icon, "Track Icon");
        row (r.pan, "Pan");
        row (r.db, "dB");
        row (r.ms, "Mute / Solo");
        row (r.name, "Name");
    }
};

// audio device settings and the plug-in list controls
struct SettingsPanel : juce::Component
{
    SettingsPanel (juce::AudioDeviceManager& dm, PluginLibrary& lib)
        : selector (dm, 0, 2, 2, 2, false, false, true, false)
    {
        rescan.setTooltip ("Forget the cache and the blacklist and scan every plug-in again");
        rescan.onClick = [&lib] { lib.scan (true); };
        folder.onClick = [&lib] { lib.addFolder(); };
        addAndMakeVisible (selector);
        addAndMakeVisible (rescan);
        addAndMakeVisible (folder);
        setSize (500, 440);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromBottom (44).reduced (8);
        rescan.setBounds (bar.removeFromLeft (160));
        folder.setBounds (bar.removeFromLeft (168).withTrimmedLeft (8));
        selector.setBounds (r);
    }

    juce::AudioDeviceSelectorComponent selector;
    juce::TextButton rescan { "Rescan plug-ins" }, folder { "Add VST3 folder..." };
};

class Mixer : public juce::Component, public juce::MenuBarModel, private juce::Timer
{
public:
    Mixer()
    {
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (false, true);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);

        play.onClick = [this] { engine.play(); };
        stop.onClick = [this] { stopPressed(); };
        record.onClick = [this] { recordPressed(); };
        audio.onClick = [this] { showAudioSettings(); };
        addTrack.onClick = [this] { engine.add (false); doc.touch(); rebuild(); };
        addBus.onClick = [this] { engine.add (true); doc.touch(); rebuild(); };
        tracksBtn.onClick = [this] { tracksView = true; rebuild(); };
        mixerBtn.onClick = [this] { tracksView = false; rebuild(); };
        pointerBtn.onClick = [this] { setTool (Timeline::pointer); };
        cutBtn.onClick = [this] { setTool (Timeline::scissors); };
        metro.setClickingTogglesState (true);
        metro.onClick = [this] { engine.metronome = metro.getToggleState(); };
        play.setColour (juce::TextButton::buttonOnColourId, theme::accent);
        record.setColour (juce::TextButton::buttonOnColourId, theme::rec);
        for (auto* b : { &tracksBtn, &mixerBtn, &pointerBtn, &cutBtn, &metro })
            b->setColour (juce::TextButton::buttonOnColourId, theme::accent);
        time.setJustificationType (juce::Justification::centred);
        time.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 17.0f, juce::Font::plain)));
        time.setColour (juce::Label::backgroundColourId, juce::Colour (0xff101010));
        time.setColour (juce::Label::outlineColourId, juce::Colour (0xff050505));
        time.setColour (juce::Label::textColourId, juce::Colour (0xfff0f0f0));

        tracksBtn.setConnectedEdges (juce::Button::ConnectedOnRight); // segmented groups, as in Logic
        mixerBtn.setConnectedEdges (juce::Button::ConnectedOnLeft);
        play.setConnectedEdges (juce::Button::ConnectedOnRight);
        stop.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
        record.setConnectedEdges (juce::Button::ConnectedOnLeft);
        pointerBtn.setConnectedEdges (juce::Button::ConnectedOnRight);
        cutBtn.setConnectedEdges (juce::Button::ConnectedOnLeft);

        tempo.setSliderStyle (juce::Slider::LinearBar);
        tempo.setRange (20.0, 300.0, 0.1);
        tempo.setTextValueSuffix (" BPM");
        tempo.setTooltip ("Tempo: drag, or click to type a value");
        tempo.onValueChange = [this] { engine.bpm = tempo.getValue(); doc.touch(); };

        for (int i = 0; i < numSigs; ++i)
            timeSig.addItem (juce::String (sigs[i][0]) + "/" + juce::String (sigs[i][1]), i + 1);
        timeSig.setTooltip ("Time signature");
        timeSig.onChange = [this]
        {
            const int i = timeSig.getSelectedId() - 1;
            if (i < 0 || i >= numSigs) return;
            engine.beats = sigs[i][0];
            engine.unit = sigs[i][1];
            doc.touch();
        };

        snapBox.addItemList ({ "Snap: Off", "Snap: Bar", "Snap: 1/4", "Snap: 1/8", "Snap: 1/16", "Snap: 1/32" }, 1);
        snapBox.setSelectedId (3, juce::dontSendNotification);
        snapBox.onChange = [this]
        {
            static const int divisions[] { 0, 0, -1, 4, 8, 16, 32 }; // by item id
            timeline.setSnap (divisions[juce::jlimit (1, 6, snapBox.getSelectedId())]);
        };

        zoom.setSliderStyle (juce::Slider::LinearHorizontal);
        zoom.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        zoom.setRange (4.0, 800.0);
        zoom.setSkewFactorFromMidPoint (80.0);
        zoom.setTooltip ("Zoom (Ctrl+wheel on the timeline)");
        zoom.setValue (timeline.getZoom(), juce::dontSendNotification);
        zoom.onValueChange = [this] { timeline.setZoom (zoom.getValue()); };
        timeline.onZoom = [this] (double v) { zoom.setValue (v, juce::dontSendNotification); };
        timeline.onSnap = [this] (int id) { snapBox.setSelectedId (id); };
        timeline.library = &library;
        setTool (Timeline::pointer);

        for (auto* c : std::initializer_list<juce::Component*> { &tracksBtn, &mixerBtn, &play, &stop, &record, &time, &audio,
                                                                  &addTrack, &addBus, &metro, &tempo, &timeSig, &snapBox,
                                                                  &pointerBtn, &cutBtn, &zoom, &cpu })
        {
            c->setWantsKeyboardFocus (false); // so Space and the other shortcuts stay with the window
            addAndMakeVisible (c);
        }
        addChildComponent (timeline);
        addChildComponent (labels);
        scanBar.setPercentageDisplay (false);
        scanBar.setTextToDisplay ("Scanning plug-ins...");
        addChildComponent (scanBar);

        library.load();
        engine.vstFormat = &library.format; // where Event FX chains get their plug-ins
        recent.setMaxNumberOfItems (8);
        recent.restoreFromString (appFile ("recent.txt").loadFileAsString());
        const auto saved = juce::parseXML (settingsFile());
        devices.initialise (2, 2, saved.get(), true);
        devices.addAudioCallback (&engine);

        setWantsKeyboardFocus (true);
        addMouseListener (this, true); // so a click anywhere gives the shortcuts a focus to bubble from
        setSize (940, 720);
        rebuild();
        startTimerHz (30);
        later ([this] { grabKeyboardFocus(); });
    }

    ~Mixer() override
    {
        dialog.deleteAndZero(); // the dialog uses `devices`
        devices.removeAudioCallback (&engine);

        if (auto xml = devices.createStateXml())
        {
            settingsFile().getParentDirectory().createDirectory();
            xml->writeTo (settingsFile());
        }
    }

    // runs `proceed` now, or after the person decided what to do with unsaved changes
    void guard (std::function<void()> proceed)
    {
        if (! doc.dirty) { proceed(); return; }

        juce::Component::SafePointer<Mixer> safe (this);
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Unsaved changes",
                                               "Save changes to the project first?", "Save", "Don't Save", "Cancel",
                                               this, juce::ModalCallbackFunction::create ([safe, proceed] (int r)
        {
            if (safe == nullptr) return;
            if (r == 1) safe->save (false, proceed);
            else if (r == 2) proceed();
        }));
    }

    juce::StringArray getMenuBarNames() override { return { "File", "Edit" }; }

    juce::PopupMenu getMenuForIndex (int index, const juce::String&) override
    {
        juce::PopupMenu m;
        auto add = [&m] (const juce::String& text, int id, const juce::String& keys, bool enabled = true)
        {
            juce::PopupMenu::Item item (text);
            item.setID (id).setEnabled (enabled);
            item.shortcutKeyDescription = keys;
            m.addItem (item);
        };

        if (index == 0)
        {
            add ("New", cmdNew, "Ctrl+N");
            add ("Open...", cmdOpen, "Ctrl+O");
            juce::PopupMenu recents;
            recent.createPopupMenuItems (recents, recentBase, false, true);
            m.addSubMenu ("Open Recent", recents, recent.getNumFiles() > 0);
            m.addSeparator();
            add ("Save", cmdSave, "Ctrl+S");
            add ("Save As...", cmdSaveAs, "Ctrl+Shift+S");
            m.addSeparator();
            add ("Import Audio...", cmdImport, "Ctrl+I");
            add ("Bounce...", cmdBounce, "Ctrl+E");
            m.addSeparator();
            add ("Quit", cmdQuit, {});
        }
        else
        {
            add ("Undo", cmdUndo, "Ctrl+Z", ! doc.done.empty());
            add ("Redo", cmdRedo, "Ctrl+Y", ! doc.undone.empty());
        }
        return m;
    }

    void menuItemSelected (int id, int) override
    {
        if (id >= recentBase) openFile (recent.getFile (id - recentBase));
        else perform (id);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        static constexpr int cmd = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier;
        static const struct { char key; int mods, id; } keys[] {
            { 'z', cmd, cmdUndo }, { 'y', cmd, cmdRedo }, { 'z', cmd | shift, cmdRedo },
            { 's', cmd, cmdSave }, { 's', cmd | shift, cmdSaveAs }, { 'o', cmd, cmdOpen },
            { 'n', cmd, cmdNew }, { 'e', cmd, cmdBounce }, { 'i', cmd, cmdImport },
            { ' ', 0, cmdPlay }, { 'r', 0, cmdRecord }, { 'x', 0, cmdView } };

        for (auto& e : keys)
            if (k == juce::KeyPress (e.key, e.mods, 0))
            {
                later ([this, id = e.id] { perform (id); }); // not inside the strip that has the focus
                return true;
            }
        return tracksView && timeline.handleKey (k);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        if (juce::Component::getCurrentlyFocusedComponent() == nullptr) grabKeyboardFocus();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        const int w = getWidth();
        g.setColour (theme::panel.brighter (0.08f));
        g.fillRect (0, 0, w, 44);
        g.setColour (theme::panel);
        g.fillRect (0, 44, w, toolbarBottom - 44);
        g.setColour (juce::Colours::white.withAlpha (0.09f));
        g.fillRect (0, 44, w, 1);
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (0, 43, w, 1);
        g.fillRect (0, toolbarBottom - 1, w, 1);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        auto bar = r.removeFromTop (38).withTrimmedBottom (6);
        auto fit = [] (juce::Rectangle<int> a, int h = 24) { return a.withSizeKeepingCentre (a.getWidth(), h); };
        tracksBtn.setBounds (fit (bar.removeFromLeft (64)));
        mixerBtn.setBounds (fit (bar.removeFromLeft (64)));
        addTrack.setBounds (fit (bar.removeFromLeft (80).withTrimmedLeft (8)));
        addBus.setBounds (fit (bar.removeFromLeft (64).withTrimmedLeft (4)));
        audio.setBounds (fit (bar.removeFromRight (90)));
        cpu.setBounds (fit (bar.removeFromRight (72)));
        auto centre = getLocalBounds().withSizeKeepingCentre (340, 0).withY (bar.getY()).withHeight (bar.getHeight());
        play.setBounds (fit (centre.removeFromLeft (50)));
        stop.setBounds (fit (centre.removeFromLeft (50)));
        record.setBounds (fit (centre.removeFromLeft (50)));
        time.setBounds (fit (centre.reduced (8, 0), 26));

        auto tools = r.removeFromTop (30).withTrimmedBottom (4);
        metro.setBounds (fit (tools.removeFromLeft (64), 22));
        tempo.setBounds (fit (tools.removeFromLeft (112).reduced (4, 0), 22));
        timeSig.setBounds (fit (tools.removeFromLeft (68).reduced (2, 0), 22));
        snapBox.setBounds (fit (tools.removeFromLeft (112).reduced (2, 0), 22));
        pointerBtn.setBounds (fit (tools.removeFromLeft (62), 22));
        cutBtn.setBounds (fit (tools.removeFromLeft (50), 22));
        zoom.setBounds (tools.removeFromRight (180));
        scanBar.setBounds (tools.removeFromRight (200).reduced (4, 3));

        toolbarBottom = r.getY();
        r = getLocalBounds().withTrimmedTop (toolbarBottom); // below the toolbar the views run edge to edge
        timeline.setBounds (r);
        if (strips.isEmpty()) return;

        const int w = stripWidth;
        strips.getLast()->setBounds (r.removeFromRight (w).withTrimmedBottom (10)); // the master stays at the right
        labels.setBounds (r.removeFromLeft (labelWidth).withTrimmedBottom (10));
        viewport.setBounds (r);

        const int height = viewport.getHeight() - 10;
        content.setSize (w * (strips.size() - 1), height);
        for (int i = 0; i < strips.size() - 1; ++i)
            strips[i]->setBounds (i * w, 0, w, height); // the others run to the right and scroll
    }

private:
    enum Command { cmdNew = 1, cmdOpen, cmdSave, cmdSaveAs, cmdBounce, cmdQuit, cmdUndo, cmdRedo,
                   cmdImport, cmdPlay, cmdRecord, cmdView, recentBase = 100 };

    void later (std::function<void()> f)
    {
        juce::Component::SafePointer<Mixer> safe (this);
        juce::MessageManager::callAsync ([safe, f] { if (safe != nullptr) f(); });
    }

    void perform (int id)
    {
        switch (id)
        {
            case cmdNew:    guard ([this] { newProject(); }); break;
            case cmdOpen:   chooseProject(); break;
            case cmdSave:   save (false); break;
            case cmdSaveAs: save (true); break;
            case cmdBounce: askBounce(); break;
            case cmdQuit:   juce::JUCEApplication::getInstance()->systemRequestedQuit(); break;
            case cmdUndo:   if (doc.undo()) rebuild(); break;
            case cmdRedo:   if (doc.redo()) rebuild(); break;
            case cmdImport: timeline.importDialog(); break;
            case cmdPlay:   if (engine.playing) stopPressed(); else engine.play(); break;
            case cmdRecord: recordPressed(); break;
            case cmdView:   tracksView = ! tracksView; rebuild(); break;
            default: break;
        }
    }

    void newProject()
    {
        dropViews();
        doc.clear();
        engine.clear();
        for (int i = 0; i < 8; ++i) engine.add (false);
        projectFile = juce::File();
        doc.dirty = false;
        rebuild();
    }

    void chooseProject()
    {
        chooser = std::make_unique<juce::FileChooser> ("Open project", startFolder(), "*.mixdesk");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult().existsAsFile()) openFile (fc.getResult());
                              });
    }

    void openFile (const juce::File& f)
    {
        guard ([this, f]
        {
            const auto v = juce::JSON::parse (f);
            if (v["format"].toString() != "MixDesk")
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                        "Open failed", f.getFullPathName());
                return;
            }

            dropViews(); // views go before the channels they point to
            doc.clear();
            const auto problems = project::load (engine, library.format, v, f.getParentDirectory());
            projectFile = f;
            doc.dirty = false;
            remember (f);
            rebuild();

            if (problems.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                        "Opened with problems", problems);
        });
    }

    void save (bool saveAs, std::function<void()> then = {})
    {
        if (saveAs || projectFile == juce::File())
        {
            chooser = std::make_unique<juce::FileChooser> ("Save project", projectFile == juce::File() ? startFolder() : projectFile,
                                                           "*.mixdesk");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [this, then] (const juce::FileChooser& fc)
                                  {
                                      const auto f = fc.getResult();
                                      if (f != juce::File() && write (f.withFileExtension ("mixdesk")) && then) then();
                                  });
        }
        else if (write (projectFile) && then)
            then();
    }

    bool write (const juce::File& f)
    {
        if (! f.replaceWithText (juce::JSON::toString (project::save (engine, f.getParentDirectory()))))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Save failed", f.getFullPathName());
            return false;
        }
        projectFile = f;
        doc.dirty = false;
        remember (f);
        return true;
    }

    void remember (const juce::File& f)
    {
        recent.addFile (f);
        appFile ("").createDirectory();
        appFile ("recent.txt").replaceWithText (recent.toString());
    }

    juce::File startFolder() const
    {
        return projectFile == juce::File() ? juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                           : projectFile.getParentDirectory();
    }

    void askBounce()
    {
        if (engine.lengthSeconds() <= 0.0)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bounce",
                                                    "Load audio on a channel first.");
            return;
        }

        auto* device = devices.getCurrentAudioDevice();
        const double deviceRate = device != nullptr ? device->getCurrentSampleRate() : 48000.0;
        int rateIndex = 1;
        for (int i = 0; i < 4; ++i)
            if (rates[i] == deviceRate) rateIndex = i;

        auto* w = new juce::AlertWindow ("Bounce", "Master output to WAV", juce::MessageBoxIconType::NoIcon, this);
        w->addComboBox ("bits", { "24-bit", "32-bit float" }, "Bit depth");
        w->addComboBox ("rate", { "44100", "48000", "88200", "96000" }, "Sample rate (Hz)");
        w->addComboBox ("tail", { "0 s", "2 s", "5 s", "10 s" }, "Tail after the last audio");
        w->getComboBoxComponent ("bits")->setSelectedItemIndex (0);
        w->getComboBoxComponent ("rate")->setSelectedItemIndex (rateIndex);
        w->getComboBoxComponent ("tail")->setSelectedItemIndex (1);
        w->addButton ("Bounce", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
        {
            if (r != 1) return;
            static const double tails[] { 0.0, 2.0, 5.0, 10.0 };
            const int bits = w->getComboBoxComponent ("bits")->getSelectedItemIndex() == 1 ? 32 : 24;
            const double rate = rates[juce::jlimit (0, 3, w->getComboBoxComponent ("rate")->getSelectedItemIndex())];
            const double tail = tails[juce::jlimit (0, 3, w->getComboBoxComponent ("tail")->getSelectedItemIndex())];
            chooseBounceFile (bits, rate, tail);
        }), true);
    }

    void chooseBounceFile (int bits, double rate, double tail)
    {
        const auto name = projectFile == juce::File() ? juce::String ("Mixdown") : projectFile.getFileNameWithoutExtension();
        chooser = std::make_unique<juce::FileChooser> ("Bounce to WAV", startFolder().getChildFile (name + ".wav"), "*.wav");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, bits, rate, tail] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult() != juce::File())
                                      runBounce (fc.getResult().withFileExtension ("wav"), bits, rate, tail);
                              });
    }

    void runBounce (const juce::File& file, int bits, double rate, double tail)
    {
        devices.removeAudioCallback (&engine); // the render runs offline, at the chosen rate
        engine.prepare (rate, 512);
        engine.startOffline();

        bounce = std::make_unique<Bounce> (engine, file, bits, rate, tail, [this] (juce::String error)
        {
            engine.playing = false;
            devices.addAudioCallback (&engine); // prepares the engine for the device again
            engine.stopOrRewind();
            if (error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Bounce failed", error);
        });
        bounce->launchThread();
    }

    void rebuild()
    {
        strips.clear();
        for (auto& c : engine.tracks) addStrip (*c, content);
        for (auto& c : engine.buses)  addStrip (*c, content);
        addStrip (engine.master, *this);
        for (int i = 0; i < (int) engine.tracks.size(); ++i)
            strips[i]->number = i + 1; // tracks come first; buses and the master have no number
        timeline.rebuild();
        syncTransport();
        applyView();
        resized();
    }

    void addStrip (Channel& c, juce::Component& parent)
    {
        auto* s = strips.add (new Strip (c, engine, library, doc));
        juce::Component::SafePointer<Mixer> safe (this);

        // deferred: these are called from inside the strip that gets destroyed
        s->onChanged = [safe]
        {
            juce::MessageManager::callAsync ([safe]
            {
                if (safe == nullptr) return;
                safe->doc.touch();
                safe->rebuild();
            });
        };
        s->onDelete = [safe, channel = &c]
        {
            juce::MessageManager::callAsync ([safe, channel]
            {
                if (safe == nullptr) return;
                safe->doc.clear(); // undo steps point at the channel
                safe->dropViews(); // views go before the channel they point to
                safe->engine.remove (*channel);
                safe->doc.touch();
                safe->rebuild();
            });
        };
        s->onClearSolo = [this] { clearSolos(); };
        s->onGroupMoved = [this] { for (auto* x : strips) x->syncFader(); };
        parent.addAndMakeVisible (s);
    }

    void clearSolos()
    {
        std::vector<Channel*> soloed;
        for (auto& c : engine.tracks) if (c->solo) soloed.push_back (c.get());
        for (auto& c : engine.buses)  if (c->solo) soloed.push_back (c.get());

        auto set = [soloed] (bool on) { for (auto* c : soloed) c->solo = on; };
        set (false);
        for (auto* s : strips) s->clearSolo();
        if (! soloed.empty())
            doc.push ([set] { set (true); }, [set] { set (false); });
    }

    void dropViews()
    {
        strips.clear();
        timeline.clear();
    }

    void applyView()
    {
        timeline.setVisible (tracksView);
        viewport.setVisible (! tracksView);
        labels.setVisible (! tracksView);
        if (! strips.isEmpty()) strips.getLast()->setVisible (! tracksView); // the master
        tracksBtn.setToggleState (tracksView, juce::dontSendNotification);
        mixerBtn.setToggleState (! tracksView, juce::dontSendNotification);
    }

    void setTool (Timeline::Tool t)
    {
        timeline.setTool (t);
        pointerBtn.setToggleState (t == Timeline::pointer, juce::dontSendNotification);
        cutBtn.setToggleState (t == Timeline::scissors, juce::dontSendNotification);
    }

    // tempo, signature and metronome come from the engine (after New or Open)
    void syncTransport()
    {
        tempo.setValue (engine.bpm, juce::dontSendNotification);
        timeSig.setText (juce::String (engine.beats.load()) + "/" + juce::String (engine.unit.load()), juce::dontSendNotification);
        metro.setToggleState (engine.metronome, juce::dontSendNotification);
    }

    void stopPressed()
    {
        if (engine.recording) finishRecord();
        else engine.stopOrRewind();
    }

    void recordPressed()
    {
        if (engine.recording) { finishRecord(); return; }

        auto info = [] (const juce::String& text)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Record", text);
        };

        bool armed = false;
        for (auto& c : engine.tracks) armed = armed || c->armed;
        if (! armed)
        {
            info ("Arm a track first: press R on its header or its strip.");
            return;
        }

        auto* device = devices.getCurrentAudioDevice();
        if (device == nullptr || device->getActiveInputChannels().isZero())
        {
            info ("No audio input is active. Pick an input device and its channels in Audio...");
            return;
        }

        const auto folder = projectFile == juce::File()
                                ? juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("MixDesk/Recordings")
                                : projectFile.getParentDirectory().getChildFile ("Recordings");
        if (! engine.startRecord (folder))
            info ("Cannot create the recording file in " + folder.getFullPathName());
    }

    // stops, then puts every take on its track as a region (one undo step)
    void finishRecord()
    {
        const auto takes = engine.endRecord();

        // what was recorded arrived late by the device latency, so the regions move earlier by that much
        auto* device = devices.getCurrentAudioDevice();
        const double lag = device != nullptr ? (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()
                                                    + engine.latency.load())
                                                   / device->getCurrentSampleRate()
                                             : 0.0;

        Doc::Lists lists;
        for (auto& take : takes)
        {
            auto src = engine.readSource (take.file);
            if (src == nullptr) continue;

            auto clip = engine.makeClip (src, take.start - lag);
            if (clip.start < 0.0)
            {
                clip.offset = -clip.start;
                clip.length -= clip.offset;
                clip.start = 0.0;
            }
            if (clip.length <= 0.0) continue;

            auto list = engine.getClips (*take.channel);
            list.push_back (clip);
            lists.emplace_back (take.channel, std::move (list));
        }

        if (! lists.empty()) doc.setClipLists (engine, std::move (lists));
        timeline.reloadClips();
    }

    static juce::File settingsFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("MixDesk/audio.xml");
    }

    void showAudioSettings()
    {
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (new SettingsPanel (devices, library));
        o.dialogTitle = "Audio";
        o.dialogBackgroundColour = theme::panel;
        o.resizable = false;
        dialog = o.launchAsync();
    }

    void timerCallback() override
    {
        for (auto* s : strips) s->tick();
        if (engine.takeEdited()) doc.touch(); // changes made in a plug-in's own window
        if (++ticks % 15 == 0 && engine.refreshFx()) // twice a second: Event FX changes into their regions
        {
            doc.touch();
            timeline.reloadClips();
        }
        if (! engine.fxProblems.isEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Event FX",
                                                    engine.fxProblems.joinIntoString ("\n"));
            engine.fxProblems.clear();
        }

        const int load = juce::roundToInt (devices.getCpuUsage() * 100.0);
        cpu.setText ("CPU " + juce::String (load) + "%", juce::dontSendNotification);
        cpu.setColour (juce::Label::textColourId, load > 80 ? theme::rec : load > 50 ? theme::accent : theme::dim);

        if (const auto name = engine.takeCrashed(); name.isNotEmpty())
        {
            for (auto* s : strips) s->repaint();
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Plug-in bypassed",
                                                    name + " failed and was switched off. Save and restart soon.");
        }

        timeline.tick();
        scanBar.setVisible (library.scanning());
        const double pos = engine.position;
        const auto ms = (juce::int64) (pos * 1000.0);
        const int beats = engine.beats;
        const double beat = pos / engine.beatSeconds();
        time.setText (juce::String::formatted ("%d|%d  %02d:%02d.%03d", (int) (beat / beats) + 1,
                                               (int) std::fmod (beat, (double) beats) + 1, (int) (ms / 60000),
                                               (int) (ms / 1000 % 60), (int) (ms % 1000)),
                      juce::dontSendNotification);
        play.setToggleState (engine.playing, juce::dontSendNotification);
        record.setToggleState (engine.recording, juce::dontSendNotification);

        const auto title = "MixDesk - " + (projectFile == juce::File() ? juce::String ("Untitled")
                                                                       : projectFile.getFileNameWithoutExtension())
                           + (doc.dirty ? " *" : "");
        if (title != shownTitle)
        {
            shownTitle = title;
            if (auto* window = getTopLevelComponent()) window->setName (title);
        }
    }

    static constexpr double rates[] { 44100.0, 48000.0, 88200.0, 96000.0 };
    static constexpr int stripWidth = 80, labelWidth = 56;
    static constexpr int numSigs = 15;
    static constexpr int sigs[numSigs][2] { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 }, { 3, 8 }, { 5, 8 },
                                            { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 }, { 2, 2 }, { 3, 2 }, { 4, 2 } };

    PluginLibrary library;              // before engine: the plugin format outlives its instances
    Engine engine;                      // before devices and strips: destroyed after them
    Doc doc;                            // holds plug-ins for undo: destroyed before the library
    juce::AudioDeviceManager devices;
    juce::Component content;            // before viewport and strips: destroyed after them
    LabelColumn labels;
    int toolbarBottom = 74;
    juce::Viewport viewport;
    Timeline timeline { engine, doc };  // after engine and doc, which its views point to
    juce::OwnedArray<Strip> strips;
    juce::TextButton play { "Play" }, stop { "Stop" }, record { "Rec" }, audio { "Audio..." },
        addTrack { "+ Kanal" }, addBus { "+ Aux" }, tracksBtn { "Tracks" }, mixerBtn { "Mixer" },
        metro { "Metro" }, pointerBtn { "Select" }, cutBtn { "Cut" };
    juce::Slider tempo, zoom;
    juce::ProgressBar scanBar { library.progress }; // plug-in scan, shown only while it runs
    juce::ComboBox timeSig, snapBox;
    juce::Label time, cpu;
    bool tracksView = true;
    int ticks = 0;
    juce::Component::SafePointer<juce::DialogWindow> dialog;
    juce::TooltipWindow tooltips { this };
    juce::File projectFile;
    juce::RecentlyOpenedFilesList recent;
    juce::String shownTitle;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<Bounce> bounce;     // last: stops its thread before anything it uses goes away
};
