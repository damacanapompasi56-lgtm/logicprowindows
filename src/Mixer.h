#pragma once
#include "Inserts.h"
#include "Project.h"
#include "Timeline.h"
#include "Look.h"
#include "Lcd.h"
#include "Perf.h"
#include "StartPage.h"
#include "About.h"
#include "Library.h"
#include "Voice.h"
#include "Export.h"

inline void addBusItems (juce::PopupMenu& menu, Engine& engine, Channel& channel, Channel* current,
                         std::function<void (Channel*)> pick)
{
    for (auto* bus : engine.targetsFor (channel))
        menu.addItem (bus->name, true, bus == current, [pick, bus] { pick (bus); });
    menu.addItem (tr ("Yeni bus"), [&engine, pick] { pick (&engine.add (true)); });
}

// empty: click for the bus menu. filled: drag = level, double-click = 0 dB, right-click = menu
class SendView : public juce::Slider
{
public:
    SendView (Engine& e, Channel& c, Send& s, Doc& d, std::function<void()> onChange)
        : engine (e), channel (c), send (s), changed (std::move (onChange)), doc (d)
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

    void refresh()
    {
        setValue (send.target != nullptr ? juce::Decibels::gainToDecibels (send.gain.load(), -60.0f) : -60.0f,
                  juce::dontSendNotification);
        updateText();
    }

private:
    void showMenu()
    {
        juce::PopupMenu menu;
        if (send.target != nullptr)
        {
            menu.addItem ("Pre Fader", true, send.pre, [this] { doc.flag (send.pre, true); changed(); });
            menu.addItem ("Post Fader", true, ! send.pre, [this] { doc.flag (send.pre, false); changed(); });
            menu.addItem (tr ("Send yok"), [this] { doc.route (engine, send.target, nullptr); changed(); });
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
    std::function<void()> onClearSolo, onChanged, onGroupMoved;
    ChannelActions* actions = nullptr; // channel menu: rename, colour, copy, delete, presets
    int number = 0; // shown above the name bar; 0 = none

    static constexpr int slotH = 13;

    struct Rows
    {
        juce::Rectangle<int> setting, eq, input, fx, sends, output, group, automation, icon, pan, db, fader, ms, number, name;
    };

    // top to bottom as in Logic; the fader takes what is left. the label column on the left uses the same rows.
    // fxRows / sendRows: slot rows the mixer shows (the most any strip needs, so all strips line up)
    static Rows layoutRows (int w, int h, int fxRows, int sendRows)
    {
        auto r = juce::Rectangle<int> (0, 0, w, h).reduced (3, 4);
        auto take = [&r] (int height, int gap) { auto a = r.removeFromTop (height); r.removeFromTop (gap); return a; };

        // a short mixer (split view) drops rows in this order so the fader keeps at least ~150 px
        const int fxH = juce::jmax (1, fxRows) * slotH + 3, sendH = juce::jmax (1, sendRows) * slotH + 3;
        const int core = 18 + fxH + sendH + 17 + 19 + 32 + 19 + 20 + 12 + 20 + 3;
        int spare = r.getHeight() - core - 150;
        auto keep = [&spare] (int height) { if (spare < height) return false; spare -= height; return true; };
        const bool showEq = keep (37), showIcon = keep (24), showGroup = keep (17), showSetting = keep (17);

        Rows s;
        s.setting    = showSetting ? take (15, 2) : juce::Rectangle<int>();
        s.eq         = showEq ? take (34, 3) : juce::Rectangle<int>();
        s.input      = take (15, 3);
        s.fx         = take (juce::jmax (1, fxRows) * slotH, 3);
        s.sends      = take (juce::jmax (1, sendRows) * slotH, 3);
        s.output     = take (15, 2);
        s.group      = showGroup ? take (15, 2) : juce::Rectangle<int>();
        s.automation = take (15, 4);
        s.icon       = showIcon ? take (22, 2) : juce::Rectangle<int>();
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
        title.setFont (Fonts::medium (10.5f));
        title.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack); // the plate is in the background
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
        if (c.kind == ChannelKind::instrument) // the input row holds the instrument: click = list, double-click = its window
        {
            input.setButtonText (instrumentName());
            input.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2f7a3a));
            input.setTooltip (tr ("Enstrüman: tıkla = seç, sağ tık = penceresi"));
            input.onClick = [this]
            {
                if (actions == nullptr) return;
                if (juce::ModifierKeys::currentModifiers.isPopupMenu() && actions->showInstrument) actions->showInstrument (channel);
                else if (actions->chooseInstrument) actions->chooseInstrument (channel, input);
            };
        }
        output.setButtonText (master ? juce::String (tr ("Aygıt"))
                                     : c.output != nullptr ? c.output->name : juce::String ("Master"));
        output.onClick = [this] { showOutputMenu(); };

        syncSlots();
        syncSends();

        // the channel's insert bypass (all its plug-ins dry at once; each keeps its own switch): the bar left of the slots
        fxPower.setClickingTogglesState (true);
        fxPower.setToggleState (c.fxBypass, juce::dontSendNotification);
        fxPower.setTooltip (tr ("Bu kanalın tüm insert'lerini bypass et / geri al"));
        fxPower.setWantsKeyboardFocus (false);
        fxPower.onClick = [this]
        {
            flag (channel.fxBypass, fxPower.getToggleState());
            for (auto* s : slots) s->repaint();
        };
        addAndMakeVisible (fxPower);

        mono.setClickingTogglesState (true);
        mono.setToggleState (c.mono, juce::dontSendNotification);
        mono.setIcon (icons::stereo (c.mono));
        mono.setIconScale (0.8f);
        mono.setTooltip ("Mono / Stereo");
        mono.onClick = [this]
        {
            flag (channel.mono, mono.getToggleState());
            mono.setIcon (icons::stereo (channel.mono));
        };
        invert.setButtonText (juce::String::fromUTF8 ("\xc3\x98"));
        invert.setTooltip (tr ("Fazı çevir"));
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
        group.setTooltip (tr ("Fader grubu"));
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
        dbBox.setFont (Fonts::regular (10.0f));
        dbBox.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack); // the well is in the background
        dbBox.setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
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
        arm.setTooltip (tr ("Kayda hazırla"));
        arm.onClick = [this] { channel.armed = arm.getToggleState(); };
        monitor.setClickingTogglesState (true);
        monitor.setToggleState (c.monitor, juce::dontSendNotification);
        monitor.setColour (juce::TextButton::buttonOnColourId, theme::amber);
        monitor.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1c1c1c));
        monitor.setTooltip (tr ("Girişi dinle (input monitoring)"));
        monitor.onClick = [this] { channel.monitor = monitor.getToggleState(); };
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
        if (track && channel.kind == ChannelKind::audio) addAndMakeVisible (monitor);
        for (auto* b : std::initializer_list<juce::Button*> { &input, &output, &arm, &monitor, &mute, &solo, &mono, &invert, &group })
            b->setWantsKeyboardFocus (false); // so Space and the other shortcuts stay with the window
        updateDb();
    }

    std::function<void()> onSlotsChanged; // a plug-in came or went: the mixer lines the slot rows up again
    int fxRows = 2, sendRows = 1;

    int slotsWanted() const { return slotsUsed (channel.inserts) + 1; } // the filled ones and one empty below
    int sendsWanted() const { return master ? 0 : Engine::sendsUsed (channel) + 1; } // the same for sends

    // one SendView per connected send plus one empty "+" below
    void syncSends()
    {
        const int want = sendsWanted();
        if (sends.size() == want) return;
        while (sends.size() > want) sends.removeLast();
        while (sends.size() < want)
        {
            const int i = sends.size();
            auto* v = sends.add (new SendView (engine, channel, engine.ensureSend (channel, i), doc, [this]
            {
                syncSends();
                if (onSlotsChanged) onSlotsChanged();
                onChanged();
            }));
            addAndMakeVisible (v);
        }
        resized();
    }

    // one SlotView per filled slot plus one empty; kept when the count is right
    void syncSlots()
    {
        const int want = slotsWanted();
        if (slots.size() == want) return;
        while (slots.size() > want) slots.removeLast();
        while (slots.size() < want)
        {
            auto* s = slots.add (new SlotView (engine, library, channel, slots.size(), doc));
            s->onChange = [this] { syncSlots(); if (onSlotsChanged) onSlotsChanged(); };
            addAndMakeVisible (s);
        }
        resized();
    }

    void setRowCounts (int fx, int sendCount)
    {
        if (fx == fxRows && sendCount == sendRows) return;
        fxRows = fx;
        sendRows = sendCount;
        resized();
        repaint();
    }

    // brings every control in line with the channel (after undo, a load, or a change made elsewhere)
    void refresh()
    {
        title.setText (channel.name, juce::dontSendNotification);
        bgCache = {};
        if (channel.kind == ChannelKind::instrument) input.setButtonText (instrumentName());
        else if (track) input.setButtonText (inputNames[juce::jlimit (0, 2, channel.inputSel.load())]);
        output.setButtonText (master ? juce::String (tr ("Aygıt"))
                                     : channel.output != nullptr ? channel.output->name : juce::String ("Master"));
        mono.setToggleState (channel.mono, juce::dontSendNotification);
        mono.setIcon (icons::stereo (channel.mono));
        fxPower.setToggleState (channel.fxBypass, juce::dontSendNotification);
        invert.setToggleState (channel.invert, juce::dontSendNotification);
        mute.setToggleState (channel.mute, juce::dontSendNotification);
        solo.setToggleState (channel.solo, juce::dontSendNotification);
        arm.setToggleState (channel.armed, juce::dontSendNotification);
        monitor.setToggleState (channel.monitor, juce::dontSendNotification);
        if (! fader.isMouseButtonDown()) fader.setValue (dbOf (channel), juce::dontSendNotification);
        if (! pan.isMouseButtonDown()) pan.setValue (channel.pan, juce::dontSendNotification);
        showGroup();
        autoBtn.repaint();
        updateDb();
        syncSlots();
        syncSends();
        for (auto* s : sends) s->refresh();
        repaint();
    }

    Channel& getChannel() const { return channel; }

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
        // only what changed is repainted: meters when they move, the EQ curve when its bands change, a slot when its
        // plug-in or bypass changes (a plug-in window can switch it)
        const auto meterKey = std::make_tuple (juce::roundToInt (level[0] * 4.0f), juce::roundToInt (level[1] * 4.0f),
                                               juce::roundToInt (hold[0] * 4.0f), juce::roundToInt (hold[1] * 4.0f), clipped);
        if (meterKey != shownMeter) { shownMeter = meterKey; repaint (meter.expanded (0, 6)); }
        const int peakKey = juce::roundToInt (peakMax * 10.0f);
        if (peakKey != shownPeak) { shownPeak = peakKey; repaint (peakBox); }
        const auto eqKey = eqSignature();
        if (eqKey != shownEq) { shownEq = eqKey; repaint (rows.eq); }
        if (slotsWanted() != slots.size()) { syncSlots(); if (onSlotsChanged) onSlotsChanged(); }
        if (sendsWanted() != sends.size()) { syncSends(); if (onSlotsChanged) onSlotsChanged(); }
        if (fxPower.getToggleState() != channel.fxBypass.load()) fxPower.setToggleState (channel.fxBypass, juce::dontSendNotification);
        for (int i = 0; i < slots.size(); ++i)
        {
            const auto st = slots[i]->stateKey(); // a number, not a string: no allocation 30 times a second per slot
            if ((int) slotStates.size() <= i) slotStates.resize ((size_t) i + 1, -1);
            if (st != slotStates[(size_t) i]) { slotStates[(size_t) i] = st; slots[i]->repaint(); }
        }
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
        if (e.mods.isPopupMenu() && ! master && actions != nullptr)
        {
            juce::Component::SafePointer<Strip> safe (this);
            showChannelMenu (channel, *actions, [safe] { if (safe != nullptr) safe->title.showEditor(); }, *this);
        }
        else if (e.eventComponent == this && rows.eq.contains (e.getPosition()))
            openEq();
        else if (e.eventComponent == this && (meter.contains (e.getPosition()) || peakBox.contains (e.getPosition())))
        {
            clipped = false;
            peakMax = -60.0f;
            repaint();
        }
    }

    // Logic-style strip. everything that does not move (background, frames, scale, meter wells, icon) is drawn once into
    // an image and reused; per frame only the EQ curve, the peak value and the meters are drawn on top. the cache is kept
    // at the screen's real pixel size (sharp at 125-200 %) and is drawn 1:1 - never stretched: when the strip size
    // changes the cache is regenerated at the new size before it is painted.
    void paint (juce::Graphics& g) override
    {
        const prof::Scope p ("Strip::paint");
        const float pixelScale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const bool sizeChanged = bgSize != getLocalBounds().getBottomRight() || ! juce::approximatelyEqual (bgScale, pixelScale);
        if (bgCache.isNull() || bgColour != channel.colour || sizeChanged)
            renderBackground (pixelScale);
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImage (bgCache, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);

        // most repaints are a meter: the EQ curve and the peak value are drawn only when their area is in the clip, and
        // the curve is computed again only when the bands (or its area) change
        if (! rows.eq.isEmpty() && g.clipRegionIntersects (rows.eq)) // the EQ curve, as the Channel EQ window has it
        {
            const auto eq = rows.eq.toFloat().reduced (3.0f);
            if (auto* insert = eqInsert())
            {
                const auto key = eqSignature();
                if (key != eqPathKey || eq != eqPathArea)
                {
                    eqPath = static_cast<ChannelEq*> (insert->plugin.get())->curve (eq);
                    eqPathKey = key;
                    eqPathArea = eq;
                }
                g.setColour (insert->bypass ? theme::dim : juce::Colour (0xff59b8ff));
                g.strokePath (eqPath, juce::PathStrokeType (1.3f));
            }
            else
            {
                g.setColour (theme::dim.withAlpha (0.55f));
                g.fillRect (eq.getX(), eq.getCentreY(), eq.getWidth(), 1.0f);
            }
        }

        // highest level so far; click it (or the meter) to reset
        if (g.clipRegionIntersects (peakBox))
        {
            const bool silent = peakMax <= -59.5f;
            g.setColour (clipped || peakMax > 0.0f ? juce::Colour (0xffff5a4a) : silent ? theme::dim : juce::Colour (0xff6fe08a));
            Fonts::drawTabular (g, silent ? juce::String ("-inf") : juce::String (peakMax, 1), peakBox.toFloat(),
                                juce::Justification::centred, Fonts::medium (10.0f));
        }

        // segmented LED meter on the fader's own scale: green up to -12, yellow to -3, red above; unlit segments stay dark
        const int top = meterTop(), bottom = meterBottom();
        if (bottom - top < 12 || ! g.clipRegionIntersects (meter.expanded (0, 6))) return;
        auto colourAt = [] (float db)
        {
            return db <= -12.0f ? juce::Colour (0xff3fcf5f) : db <= -3.0f ? juce::Colour (0xffe6d02a) : juce::Colour (0xffe8432f);
        };
        const int barW = juce::jmax (3, (meter.getWidth() - 1) / 2);
        for (int side = 0; side < 2; ++side)
        {
            const int x = meter.getX() + side * (barW + 1);
            for (size_t k = 0; k < segmentDb.size(); ++k) // 2 px segments with 1 px between; their levels come from resized()
            {
                const float db = segmentDb[k];
                if (db > level[side]) break;
                g.setColour (colourAt (db));
                g.fillRect (x, bottom - 2 - 3 * (int) k, barW, 2);
            }
            if (hold[side] > -59.0f)
            {
                g.setColour (colourAt (hold[side]).brighter (0.2f));
                g.fillRect (x, yOf (hold[side]) - 1, barW, 2);
            }
        }

        if (clipped)
        {
            g.setColour (juce::Colour (0xffff4a3a));
            g.fillRoundedRectangle ((float) meter.getX(), (float) top - 6.0f, (float) meter.getWidth(), 4.0f, 1.0f);
        }
    }

    void resized() override
    {
        rows = layoutRows (getWidth(), getHeight(), fxRows, sendRows);
        title.setBounds (rows.name);

        auto in = rows.input;
        if (! master) mono.setBounds (in.removeFromLeft (20).withTrimmedRight (2));
        input.setBounds (in);
        output.setBounds (rows.output);
        group.setBounds (rows.group);
        autoBtn.setBounds (rows.automation); // the master keeps the space so faders line up

        auto ic = rows.icon;
        invert.setBounds (ic.removeFromRight (24).withSizeKeepingCentre (22, 16));

        fxPower.setBounds (rows.fx.getX(), rows.fx.getY(), 12, juce::jmax (slotH - 1, rows.fx.getHeight() - 1));
        for (int i = 0; i < slots.size(); ++i)
            slots[i]->setBounds (rows.fx.getX() + 13, rows.fx.getY() + i * slotH, rows.fx.getWidth() - 13, slotH - 1);
        for (int i = 0; i < sends.size(); ++i)
            sends[i]->setBounds (rows.sends.getX(), rows.sends.getY() + i * slotH, rows.sends.getWidth(), slotH - 1);

        pan.setBounds (rows.pan.withSizeKeepingCentre (30, 30));

        auto d = rows.db;
        dbBox.setBounds (d.removeFromLeft (d.getWidth() / 2 - 1));
        peakBox = d.withTrimmedLeft (2);

        auto ms = rows.ms;
        if (track) // M S I R as in Logic (instrument tracks: M S R)
        {
            // joined into one bar (no gaps, inner edges square) so four letters fit even in a narrow strip
            const bool withI = monitor.isVisible();
            juce::Array<juce::TextButton*> row { &mute, &solo };
            if (withI) row.add (&monitor);
            row.add (&arm);
            const int n = row.size();
            for (int i = 0; i < n; ++i)
            {
                const int x0 = ms.getX() + ms.getWidth() * i / n, x1 = ms.getX() + ms.getWidth() * (i + 1) / n;
                row[i]->setBounds (x0, ms.getY(), x1 - x0, ms.getHeight());
                row[i]->setConnectedEdges ((i > 0 ? juce::Button::ConnectedOnLeft : 0) | (i < n - 1 ? juce::Button::ConnectedOnRight : 0));
            }
        }
        else
        {
            mute.setBounds (master ? ms : ms.removeFromLeft (ms.getWidth() / 2).reduced (1, 0));
            solo.setBounds (ms.reduced (1, 0));
        }

        auto z = rows.fader;
        const int spare = juce::jmax (0, z.getWidth() - (20 + 32 + 4 + meterW));
        z.removeFromLeft (spare / 2);
        scale = z.removeFromLeft (20);
        fader.setBounds (z.removeFromLeft (32));
        const int top = fader.getY() + juce::roundToInt (fader.getPositionOfValue (6.0));
        const int bottom = fader.getY() + juce::roundToInt (fader.getPositionOfValue (-60.0));
        meter = juce::Rectangle<int>::leftTopRightBottom (fader.getRight() + 4, top, fader.getRight() + 4 + meterW, bottom);
        segmentDb.clear(); // the level of every meter segment, worked out once per layout instead of every frame
        for (int yy = bottom - 2; yy >= top && bottom > top; yy -= 3)
            segmentDb.push_back ((float) fader.proportionOfLengthToValue ((float) (bottom - yy - 1) / (float) (bottom - top)));
    }

private:
    int yOf (float db) const { return fader.getY() + juce::roundToInt (fader.getPositionOfValue (juce::jlimit (-60.0f, 6.0f, db))); }
    int meterTop() const { return yOf (6.0f); }
    int meterBottom() const { return yOf (-60.0f); }

    // a dark recessed box (EQ display, value boxes, meter wells)
    static void well (juce::Graphics& g, juce::Rectangle<float> r, float corner = 3.0f)
    {
        g.setColour (juce::Colour (0xff15181b));
        g.fillRoundedRectangle (r, corner);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.drawHorizontalLine ((int) r.getBottom(), r.getX() + corner, r.getRight() - corner);
    }

    void renderBackground (float pixelScale)
    {
        bgColour = channel.colour;
        bgScale = pixelScale;
        bgSize = getLocalBounds().getBottomRight();
        bgCache = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * pixelScale)),
                               juce::jmax (1, juce::roundToInt ((float) getHeight() * pixelScale)), true);
        juce::Graphics g (bgCache);
        g.addTransform (juce::AffineTransform::scale (pixelScale));
        const auto b = getLocalBounds();

        // body: graphite with a soft vertical gradient, a light left edge and a dark seam on the right
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff353a41), 0.0f, 0.0f, juce::Colour (0xff272a2f), 0.0f,
                                                 (float) b.getHeight(), false));
        g.fillRect (b);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRect (0, 0, 1, b.getHeight());
        g.setColour (theme::seam);
        g.fillRect (b.getRight() - 1, 0, 1, b.getHeight());
        if (master) g.fillRect (0, 0, 2, b.getHeight());

        if (! rows.setting.isEmpty())
        {
            const auto f = rows.setting.toFloat();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff474d56), 0.0f, f.getY(), juce::Colour (0xff393e46), 0.0f,
                                                     f.getBottom(), false));
            g.fillRoundedRectangle (f, 3.0f);
            g.setColour (theme::seam);
            g.drawRoundedRectangle (f.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (9.5f));
            g.drawText ("Setting", rows.setting, juce::Justification::centred);
        }
        if (! rows.eq.isEmpty())
        {
            const auto eq = rows.eq.toFloat();
            well (g, eq);
            g.setColour (juce::Colours::white.withAlpha (0.05f)); // faint grid: 100 Hz, 1 kHz, 10 kHz and 0 dB
            for (double hz : { 100.0, 1000.0, 10000.0 })
                g.fillRect (eq.getX() + 3.0f + (float) (std::log10 (hz / 20.0) / 3.0) * (eq.getWidth() - 6.0f), eq.getY() + 2.0f, 1.0f,
                            eq.getHeight() - 4.0f);
            g.fillRect (eq.getX() + 2.0f, eq.getCentreY(), eq.getWidth() - 4.0f, 1.0f);
        }

        if (! rows.icon.isEmpty())
        {
            const auto icon = (master ? rows.icon : rows.icon.withTrimmedRight (24)).toFloat().withSizeKeepingCentre (18.0f, 18.0f);
            g.setGradientFill (juce::ColourGradient (channel.colour.brighter (0.35f), 0.0f, icon.getY(),
                                                     channel.colour.darker (0.45f), 0.0f, icon.getBottom(), false));
            g.fillEllipse (icon);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawEllipse (icon, 1.0f);
        }

        if (number > 0)
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (9.5f));
            g.drawText (juce::String (number), rows.number, juce::Justification::centred);
        }

        // name plate in the channel colour
        {
            const auto plate = rows.name.toFloat();
            g.setGradientFill (juce::ColourGradient (channel.colour.brighter (0.12f), 0.0f, plate.getY(), channel.colour.darker (0.3f),
                                                     0.0f, plate.getBottom(), false));
            g.fillRoundedRectangle (plate, 3.0f);
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.drawRoundedRectangle (plate.reduced (0.5f), 3.0f, 1.0f);
        }

        well (g, peakBox.toFloat());
        well (g, dbBox.getBounds().toFloat());

        // dB scale left of the fader and the meter wells
        const int top = meterTop(), bottom = meterBottom();
        if (bottom - top >= 12)
        {
            static const std::pair<float, const char*> ticks[] {
                { 6.0f, "6" }, { 3.0f, "3" }, { 0.0f, "0" }, { -3.0f, "3" }, { -6.0f, "6" }, { -10.0f, "10" },
                { -15.0f, "15" }, { -20.0f, "20" }, { -30.0f, "30" }, { -40.0f, "40" }, { -60.0f, "60" } };
            g.setFont (Fonts::regular (8.0f));
            int lastY = -100;
            for (auto& [db, text] : ticks)
            {
                const int ty = yOf (db);
                if (ty - lastY < 9 && db != -60.0f) continue; // a short fader shows fewer marks
                lastY = ty;
                g.setColour (db == 0.0f ? juce::Colour (0xffe2e6ea) : juce::Colour (0xff8a9099));
                g.drawText (text, scale.getX(), ty - 5, scale.getWidth() - 5, 10, juce::Justification::centredRight);
                g.fillRect (scale.getRight() - 3, ty, 3, 1);
            }
            const int barW = juce::jmax (3, (meter.getWidth() - 1) / 2);
            for (int side = 0; side < 2; ++side)
            {
                const int x = meter.getX() + side * (barW + 1);
                g.setColour (juce::Colour (0xff101214));
                g.fillRect (x, top, barW, bottom - top);
                g.setColour (juce::Colour (0xff1d2024)); // unlit LED segments
                for (int yy = bottom - 2; yy >= top; yy -= 3) g.fillRect (x, yy, barW, 2);
            }
        }
    }

    juce::String instrumentName() const
    {
        return channel.instrument != nullptr && channel.instrument->plugin != nullptr ? channel.instrument->plugin->getName()
                                                                                       : tr ("Enstrüman…");
    }

    static double dbOf (const Channel& c) { return juce::Decibels::gainToDecibels (c.gain.load(), -60.0f); }

    Insert* eqInsert() const // the first Channel EQ of this channel, or nullptr
    {
        for (auto& slot : channel.inserts)
            if (slot != nullptr && dynamic_cast<ChannelEq*> (slot->plugin.get()) != nullptr)
                return slot.get();
        return nullptr;
    }

    // changes whenever the EQ curve would look different
    juce::int64 eqSignature() const
    {
        auto* in = eqInsert();
        if (in == nullptr) return 0;
        auto& eq = *static_cast<ChannelEq*> (in->plugin.get());
        juce::int64 h = in->bypass ? 7 : 3;
        for (auto& b : eq.band)
            h = h * 1000003 + juce::roundToInt (b.freq.load()) * 31 + juce::roundToInt (b.gain.load() * 10.0f) * 7
                + juce::roundToInt (b.q.load() * 100.0f) + (b.on ? 1 : 0);
        return h;
    }

    // as in Logic: opens the channel's EQ, first putting one in the first free slot if there is none
    void openEq()
    {
        if (eqInsert() == nullptr)
        {
            int free = 0;
            while (slotAt (channel.inserts, free) != nullptr) ++free;

            juce::String error;
            auto made = engine.makeInsert (library.format, ChannelEq::describe(), error);
            if (made == nullptr)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Channel EQ", error);
                return;
            }
            doc.replaceInsert (engine, channel, free, std::move (made));
            syncSlots();
            if (onSlotsChanged) onSlotsChanged();
            repaint();
        }
        if (auto* eq = eqInsert()) openPluginWindow (*eq, doc, channel.name, &engine, &channel);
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
        group.setButtonText (channel.group == 0 ? juce::String() : "Grup " + juce::String (channel.group));
    }

    void showGroupMenu()
    {
        juce::PopupMenu menu;
        for (int i = 0; i <= 8; ++i)
            menu.addItem (i == 0 ? juce::String (tr ("Grup yok")) : "Grup " + juce::String (i), true, channel.group == i,
                          [this, i] { channel.group = i; showGroup(); doc.touch(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (group));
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

    static constexpr const char* inputNames[3] { "In 1", "In 2", "In 1+2" };

    Channel& channel;
    Engine& engine;
    PluginLibrary& library;
    const bool master, track;
    Doc& doc;
    juce::Label title;
    juce::TextButton input, output, invert, mute { "M" }, solo { "S" }, monitor { "I" }, arm { "R" }, group;
    IconButton mono { "Mono / Stereo", icons::stereo (false), juce::Colour (0xfff0a030) };
    IconButton fxPower { "FX Bypass", icons::power(), juce::Colour (0xfff0a030) }; // lit = this channel's inserts bypassed
    AutoButton autoBtn { engine, doc, channel };
    std::vector<std::pair<Channel*, double>> gesture;
    bool dragging = false;
    juce::OwnedArray<SlotView> slots;
    juce::OwnedArray<SendView> sends;
    juce::Slider pan, fader;
    juce::Label dbBox;
    Rows rows;
    juce::Rectangle<int> scale, peakBox, meter;
    float level[2] { -60.0f, -60.0f }, hold[2] { -60.0f, -60.0f }, peakMax = -60.0f;
    std::tuple<int, int, int, int, bool> shownMeter;
    juce::Image bgCache;   // the strip without its moving parts, at physical pixel size
    juce::Colour bgColour;
    juce::Point<int> bgSize;
    float bgScale = 1.0f;

    static constexpr int meterW = 11;
    int shownPeak = 0;
    juce::int64 shownEq = -1;
    std::vector<juce::int64> slotStates;
    std::vector<float> segmentDb;          // meter segment levels, bottom up
    juce::Path eqPath;                     // the EQ curve as last computed
    juce::int64 eqPathKey = -2;
    juce::Rectangle<float> eqPathArea;
    int age[2] { 0, 0 };
    bool clipped = false;
};

// the row names on the left of the mixer, lined up with the strips
struct LabelColumn : juce::Component
{
    int fxRows = 2, sendRows = 1;

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (getWidth() - 1, 0, 1, getHeight());

        const auto r = Strip::layoutRows (80, getHeight(), fxRows, sendRows);
        g.setFont (Fonts::regular (8.5f));
        g.setColour (theme::dim);
        auto row = [&] (juce::Rectangle<int> a, const char* text, bool top = false)
        {
            if (a.isEmpty()) return; // dropped in a short mixer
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

// the mixer: row names on the left, the channel strips (they scroll sideways), the master fixed on the right.
// strips are kept between rebuilds; only channels that came or went change. Alt+wheel (or the width buttons) makes all
// strips narrower or wider; right-click on an empty part adds a channel
class MixerPanel : public juce::Component
{
public:
    MixerPanel (Engine& e, PluginLibrary& l, Doc& d) : engine (e), library (l), doc (d)
    {
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (false, false, false, true); // scrolled with the wheel, no bars
        addAndMakeVisible (viewport);
        addAndMakeVisible (labels);
        content.owner = this;
        narrower.onClick = [this] { setStripWidth (stripWidth - 12); };
        wider.onClick = [this] { setStripWidth (stripWidth + 12); };
        for (auto* b : { &narrower, &wider })
        {
            b->setFlat (true);
            addAndMakeVisible (b);
        }
        narrower.setTooltip (tr ("Strip'leri daralt (Alt+tekerlek)"));
        wider.setTooltip (tr ("Strip'leri genişlet (Alt+tekerlek)"));
    }

    std::function<void (Channel&)> onChannelGone; // a strip asked for its channel to be deleted
    ChannelActions* actions = nullptr;
    std::function<void()> onChanged; // routing or names changed in a strip: the owner refreshes everything

    int getStripWidth() const { return stripWidth; }

    void setStripWidth (int w)
    {
        w = juce::jlimit (64, 160, w);
        if (w == stripWidth) return;
        stripWidth = w;
        resized();
    }

    void clear() { strips.clear(); }

    // brings the strips in line with the engine's channels: strips of channels that are still there are kept and
    // refreshed, new channels get a strip, removed ones lose theirs. nothing is rebuilt from scratch
    void rebuild()
    {
        std::vector<Channel*> want;
        for (auto& c : engine.tracks) want.push_back (c.get());
        for (auto& c : engine.buses)  want.push_back (c.get());
        want.push_back (&engine.master);

        juce::OwnedArray<Strip> next;
        for (auto* c : want)
        {
            Strip* found = nullptr;
            for (int i = 0; i < strips.size(); ++i)
                if (&strips[i]->getChannel() == c) { found = strips.removeAndReturn (i); break; }
            if (found != nullptr) { next.add (found); found->refresh(); }
            else next.add (makeStrip (*c, c == &engine.master ? static_cast<juce::Component&> (*this) : content));
        }
        strips.clear(); // channels that went away
        strips.swapWith (next);

        for (int i = 0; i < strips.size(); ++i)
            strips[i]->number = i < (int) engine.tracks.size() ? i + 1 : 0; // tracks come first
        lineUpRows();
        resized();
    }

    void tick()
    {
        if (! isShowing()) return;
        for (auto* s : strips) s->tick();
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

    void refreshAll() { for (auto* s : strips) s->refresh(); }

    void paintPanel (juce::Graphics& g)
    {
        g.fillAll (theme::bg);
        g.setGradientFill (juce::ColourGradient (theme::panel.brighter (0.05f), 0.0f, 0.0f, theme::panel.darker (0.05f), 0.0f,
                                                 (float) headerH, false));
        g.fillRect (0, 0, getWidth(), headerH);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillRect (0, headerH - 1, getWidth(), 1);
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (11.5f));
        g.drawText ("Mixer", 10, 0, 100, headerH, juce::Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.0f));
        g.drawText (juce::String ((int) engine.tracks.size()) + " iz, " + juce::String ((int) engine.buses.size()) + " aux/bus",
                    64, 0, 200, headerH, juce::Justification::centredLeft);
    }

    // pencere kenarı veya split bar ile boyutlandırılırken bir anlık görüntü alıp esnemesin:
    // her seferinde gerçek layout'u canlı hesapla (strip konumları ve boyutları), strip arka planı
    // yalnızca boyutu değiştiğinde yeniden oluşturulur ve hiçbir yerde ölçeklenmiş bitmap yoktur.
    // sürüklemede güncelleme en fazla 30 fps'te sınırlıdır.
    void resized() override
    {
        const bool dragging = juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
        const auto now = juce::Time::getMillisecondCounter();
        if (dragging && now - lastResize < 33) return; // sürüklerken en fazla 30 fps
        if (dragging) lastResize = now;
        layoutNow();
    }

    void paint (juce::Graphics& g) override { paintPanel (g); }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const float d = w.deltaY != 0.0f ? w.deltaY : w.deltaX;
        if (e.mods.isAltDown()) { setStripWidth (stripWidth + (d > 0.0f ? 8 : -8)); return; }
        auto pos = viewport.getViewPosition();
        pos.x = juce::jlimit (0, juce::jmax (0, content.getWidth() - viewport.getWidth()), pos.x - (int) (d * 300.0f));
        viewport.setViewPosition (pos);
    }

    static constexpr int headerH = 24, labelWidth = 60;

private:
    void layoutNow()
    {
        const prof::Scope p ("MixerPanel::layout");
        auto r = getLocalBounds();
        auto head = r.removeFromTop (headerH).reduced (6, 3);
        wider.setBounds (head.removeFromRight (22));
        narrower.setBounds (head.removeFromRight (22));
        if (strips.isEmpty()) return;

        const int w = stripWidth;
        strips.getLast()->setBounds (r.removeFromRight (w + 4).withTrimmedLeft (4)); // the master stays at the right
        labels.setBounds (r.removeFromLeft (labelWidth));
        viewport.setBounds (r);

        const int height = viewport.getHeight();
        content.setSize (juce::jmax (viewport.getWidth(), w * (strips.size() - 1) + 80), height);
        for (int i = 0; i < strips.size() - 1; ++i)
            strips[i]->setBounds (i * w, 0, w, height); // the others run to the right and scroll
    }


    // the strips' parent; right-click on the empty part right of the last strip adds a channel
    struct StripArea : juce::Component
    {
        MixerPanel* owner = nullptr;
        void paint (juce::Graphics& g) override { g.fillAll (theme::bg.darker (0.1f)); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() || owner == nullptr || owner->actions == nullptr) return;
            juce::PopupMenu m;
            addChannelItems (m, *owner->actions, nullptr);
            m.showMenuAsync (juce::PopupMenu::Options());
        }
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (owner != nullptr) owner->mouseWheelMove (e.getEventRelativeTo (owner), w);
        }
    };

    // every strip shows as many slot rows as the busiest one needs, so all strips line up
    void lineUpRows()
    {
        int fx = 1, sends = 1;
        for (auto* s : strips) { fx = juce::jmax (fx, s->slotsWanted()); sends = juce::jmax (sends, s->sendsWanted()); }
        for (auto* s : strips) s->setRowCounts (fx, sends);
        if (labels.fxRows != fx || labels.sendRows != sends)
        {
            labels.fxRows = fx;
            labels.sendRows = sends;
            labels.repaint();
        }
    }

    Strip* makeStrip (Channel& c, juce::Component& parent)
    {
        auto* s = new Strip (c, engine, library, doc);
        juce::Component::SafePointer<MixerPanel> safe (this);
        s->actions = actions;
        s->onChanged = [safe] // deferred: called from inside the strip
        {
            juce::MessageManager::callAsync ([safe]
            {
                if (safe == nullptr) return;
                safe->doc.touch();
                if (safe->onChanged) safe->onChanged();
            });
        };
        s->onClearSolo = [this] { clearSolos(); };
        s->onGroupMoved = [this] { for (auto* x : strips) x->syncFader(); };
        s->onSlotsChanged = [safe] { if (safe != nullptr) { safe->lineUpRows(); safe->doc.touch(); } };
        parent.addAndMakeVisible (s);
        return s;
    }

    Engine& engine;
    PluginLibrary& library;
    Doc& doc;
    StripArea content;                // before viewport and strips: destroyed after them
    LabelColumn labels;
    juce::Viewport viewport;
    juce::OwnedArray<Strip> strips;
    IconButton narrower { tr ("Daralt"), icons::chevron (false) }, wider { tr ("Genişlet"), icons::chevron (true) };
    int stripWidth = 84;
    juce::uint32 lastResize = 0;       // sürüklemede layout'ı en fazla 30 fps'te günceller
};

// the split bar between Tracks and Mixer: drag to size the mixer
struct SplitBar : juce::Component
{
    std::function<void (int)> onDrag; // new y of the bar in the parent
    SplitBar() { setMouseCursor (juce::MouseCursor::UpDownResizeCursor); }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff121518));
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRect (0, 1, getWidth(), 1);
        g.setColour (theme::dim.withAlpha (0.5f));
        const int cx = getWidth() / 2;
        for (int i = -1; i <= 1; ++i) g.fillEllipse ((float) (cx + i * 8) - 1.5f, (float) getHeight() * 0.5f - 1.5f, 3.0f, 3.0f);
    }
    void mouseDown (const juce::MouseEvent& e) override { grab = e.y; }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (onDrag) onDrag (getY() + e.y - grab);
    }
    int grab = 0;
};

// the main window's content: menu bar model, control bar (views, tools, transport, LCD), the Tracks area and the
// mixer (alone or split, Studio One style), and the status bar
class Mixer : public juce::Component, public juce::MenuBarModel, public juce::DragAndDropContainer, private juce::Timer
{
public:
    Mixer()
    {
        play.onClick = [this] { if (engine.playing) stopPressed(); else engine.play(); };
        stop.onClick = [this] { stopPressed(); };
        record.onClick = [this] { recordPressed(); };
        // metronome: click = on/off, right-click = menu with Tap Tempo (and the click on/off)
        metro.onClick = [this]
        {
            if (juce::ModifierKeys::currentModifiers.isPopupMenu()) { showMetroMenu(); return; }
            engine.metronome = ! engine.metronome;
            metro.setToggleState (engine.metronome, juce::dontSendNotification);
        };
        // "Hepsini bypass": every insert and Event FX of the project dry at once, again = back as it was (Studio One)
        bypassAllBtn.setClickingTogglesState (false);
        bypassAllBtn.setTooltip (tr ("Hepsini bypass: tüm insert'ler tek tıkla kapalı / tekrar tıkla geri al"));
        bypassAllBtn.onClick = [this]
        {
            engine.bypassAll = ! engine.bypassAll;
            bypassAllBtn.setToggleState (engine.bypassAll, juce::dontSendNotification);
            crash::step (juce::String ("Hepsini bypass: ") + (engine.bypassAll ? "acik" : "kapali"));
            mixerPanel.refreshAll();
        };
        mixerBtn.onClick = [this] { perform (cmdToggleMixer); };
        tracksBtn.onClick = [this] { perform (cmdToggleTracks); };
        // Kütüphane: the sample browser slides in from the right as a floating panel (the window keeps its layout)
        libraryBtn.setButtonText (tr ("Kütüphane"));
        libraryBtn.setClickingTogglesState (false);
        libraryBtn.setColour (juce::TextButton::buttonOnColourId, theme::accent);
        libraryBtn.setTooltip (tr ("Sample kütüphanesi: arama, klasörler, önizleme, sürükle-bırak"));
        libraryBtn.onClick = [this] { libraryDrawer.show (! libraryDrawer.isOpen()); };
        libraryDrawer.onMoved = [this] { placeLibrary(); };
        libraryDrawer.onToggled = [this] (bool on) { libraryBtn.setToggleState (on, juce::dontSendNotification); };
        browserPanel.onPreview = [this] (const juce::File& f)
        {
            if (auto src = engine.readSource (f))
                engine.playPreview (std::make_shared<juce::AudioBuffer<float>> (src->audio), src->rate);
        };
        pointerBtn.onClick = [this] { setTool (Timeline::pointer); };
        cutBtn.onClick = [this] { setTool (Timeline::scissors); };

        cycleBtn.setTooltip (tr ("Cycle: aralığı tekrar çal (Shift+C). Aralık: cetvelin üst şeridinde sürükleyin"));
        cycleBtn.onClick = [this] { timeline.toggleCycle(); };
        timeline.onCycle = [this] { cycleBtn.setToggleState (engine.cycle, juce::dontSendNotification); };
        metro.setTooltip (tr ("Metronom (sağ tık: Tap Tempo)"));
        tracksBtn.setTooltip ("Tracks");
        mixerBtn.setTooltip ("Mixer");
        play.setTooltip (tr ("Çal / Durdur (Space)"));
        stop.setTooltip (tr ("Durdur, ikinci basış başa sarar"));
        record.setTooltip (tr ("Kayıt (R)"));
        updateToolTips();

        tracksBtn.setConnectedEdges (juce::Button::ConnectedOnRight);
        mixerBtn.setConnectedEdges (juce::Button::ConnectedOnLeft);
        pointerBtn.setConnectedEdges (juce::Button::ConnectedOnRight);
        cutBtn.setConnectedEdges (juce::Button::ConnectedOnLeft);
        play.setConnectedEdges (juce::Button::ConnectedOnRight);
        stop.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
        record.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);
        metro.setConnectedEdges (juce::Button::ConnectedOnLeft);

        time.onTempo = [this] (double v) { setTempo (v); };
        timeline.onTempo = [this] (double v) { setTempo (v); };
        time.onMenu = [this] (juce::Component& c) { showLcdMenu (c); };

        timeline.onSnap = [this] (int id) { setSnapId (id); };
        timeline.onToolShown = [this] (Timeline::Tool t)
        {
            pointerBtn.setToggleState (t == Timeline::pointer, juce::dontSendNotification);
            cutBtn.setToggleState (t == Timeline::scissors, juce::dontSendNotification);
        };
        timeline.library = &library;
        timeline.actions = &actions;
        timeline.shortcuts = &shortcuts;
        mixerPanel.actions = &actions;
        mixerPanel.onChanged = [this] { refreshViews(); };
        setupActions();
        setTool (Timeline::pointer);

        for (auto* c : std::initializer_list<juce::Component*> { &libraryBtn, &tracksBtn, &mixerBtn, &pointerBtn, &cutBtn, &play, &stop,
                                                                  &record, &metro, &cycleBtn, &bypassAllBtn, &time, &micBtn, &perf, &scanBar })
        {
            c->setWantsKeyboardFocus (false); // so Space and the other shortcuts stay with the window
            addAndMakeVisible (c);
        }
        addAndMakeVisible (timeline);
        addAndMakeVisible (mixerPanel);
        addAndMakeVisible (split);
        addChildComponent (libraryDrawer); // over the tracks and the mixer, hidden until Kütüphane is pressed
        split.onDrag = [this] (int y)
        {
            const auto area = mainArea();
            mixerShare = juce::jlimit (0.15, 0.85, 1.0 - (double) (y - area.getY()) / (double) juce::jmax (1, area.getHeight()));
            resized();
        };
        scanBar.setPercentageDisplay (false);
        scanBar.setVisible (false);

        library.load();
        engine.vstFormat = &library.format; // where Event FX chains get their plug-ins
        PluginPicker::builtinInstruments = [] { return std::vector<juce::PluginDescription> { DrumRack::describe() }; };
        recent.setMaxNumberOfItems (10);
        recent.restoreFromString (appFile ("recent.txt").loadFileAsString());
        const auto saved = juce::parseXML (settingsFile());
        devices.initialise (2, 2, saved.get(), true);
        devices.addAudioCallback (&engine);
        for (auto& in : juce::MidiInput::getAvailableDevices()) // every MIDI keyboard plays the selected instrument track
            devices.setMidiInputDeviceEnabled (in.identifier, true);
        devices.addMidiInputDeviceCallback ({}, &engine.liveMidi);

        if (const auto view = juce::SystemStats::getEnvironmentVariable ("MIXDESK_VIEW", {}); view.isNotEmpty())
            setViews (view.contains ("tracks"), view.contains ("mixer")); // for screenshots of a given layout

        // the program's own settings
        juce::Desktop::getInstance().setGlobalScaleFactor ((float) juce::jlimit (50, 200, prefs.uiScale()) / 100.0f);
        setSnapId (prefs.defaultSnap());
        mixerPanel.setStripWidth (prefs.stripWidth());
        engine.sandboxed = prefs.sandboxPlugins();
        voice::customFolder() = prefs.voiceFolder();
        voice::languagePref() = prefs.voiceLanguage();
        crash::step (crash::u8 ("Ayarlar: korumalı mod ") + (engine.sandboxed ? "acik" : "kapali") + "  |  " + voice::describe()
                     + "  |  debug.log: " + crash::debugLogFile().getFullPathName());
        applySignature();
        Toasts::get().host = this; // short notices at the bottom of the window
        setupVoice();
        tooltips.setOpaque (false); // glass tooltips with round corners

        // the start page covers everything until a project is chosen
        startPage.onNew = [this] (const juce::String& t) { newProject (t); hideStartPage(); };
        startPage.onOpen = [this] { chooseProject(); };
        startPage.onRecent = [this] (const juce::File& f) { openFile (f); };
        startPage.onSettings = [this] { showSettings(); };
        addChildComponent (startPage);
        const bool scripted = juce::SystemStats::getEnvironmentVariable ("MIXDESK_TEMPLATE", {}).isNotEmpty()
                           || juce::SystemStats::getEnvironmentVariable ("MIXDESK_VIEW", {}).isNotEmpty();
        if (prefs.startPage() && ! scripted) showStartPage();
        if (const auto demo = juce::SystemStats::getEnvironmentVariable ("MIXDESK_DEMO", {}); demo.isNotEmpty())
            later ([this, demo] { timeline.demo (demo); }); // for screenshots: a generated region and a dialog
        if (const auto page = juce::SystemStats::getEnvironmentVariable ("MIXDESK_SETTINGS", {}); page.isNotEmpty())
            later ([this, p = page.getIntValue()] { showSettings (p); }); // for screenshots
        if (juce::SystemStats::getEnvironmentVariable ("MIXDESK_EXPORT", {}).isNotEmpty())
            juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<Mixer> (this)] { if (safe != nullptr) safe->askBounce(); }); // for screenshots

        setWantsKeyboardFocus (true);
        addMouseListener (this, true); // so a click anywhere gives the shortcuts a focus to bubble from
        setSize (1280, 800);
        if (const auto t = juce::SystemStats::getEnvironmentVariable ("MIXDESK_TEMPLATE", {}); t.isNotEmpty())
            applyTemplate (t); // for screenshots
        rebuild();
        startTimerHz (30);
        later ([this] { grabKeyboardFocus(); });
        if (crash::takePending()) // the last session ended in a crash: say where the report is
            later ([] { toast (tr ("Önceki oturum beklenmedik şekilde kapandı. Ayrıntılar: ") + crash::logFile().getFullPathName(),
                               Toasts::warning); });
    }

    ~Mixer() override
    {
        Toasts::get().clear();
        if (exportWindow != nullptr) delete exportWindow.getComponent(); // stops a running export before the engine goes
        devices.removeMidiInputDeviceCallback ({}, &engine.liveMidi);
        settingsWindow.reset(); // its pages use `devices`, the library and the shortcuts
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
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, tr ("Kaydedilmemiş değişiklikler"),
                                               tr ("Önce projedeki değişiklikler kaydedilsin mi?"), tr ("Kaydet"),
                                               tr ("Kaydetme"), tr ("Vazgeç"),
                                               this, juce::ModalCallbackFunction::create ([safe, proceed] (int r)
        {
            if (safe == nullptr) return;
            if (r == 1) safe->save (false, proceed);
            else if (r == 2) proceed();
        }));
    }

    // --- menu bar: the app's own menu first (logo + name), then File, Edit, View ---

    juce::StringArray getMenuBarNames() override { return { APP_NAME, tr ("Dosya"), tr ("Düzen"), tr ("Görünüm") }; }

    juce::PopupMenu getMenuForIndex (int index, const juce::String&) override
    {
        juce::PopupMenu m;
        auto add = [this, &m] (const juce::String& text, int id, bool enabled = true, bool ticked = false)
        {
            juce::PopupMenu::Item item (text);
            item.setID (id).setEnabled (enabled).setTicked (ticked);
            item.shortcutKeyDescription = shortcuts.keyText (id);
            m.addItem (item);
        };

        if (index == 0)
        {
            add (juce::String (APP_NAME) + tr (" hakkında"), cmdAbout);
            m.addSeparator();
            add (tr ("Ayarlar…"), cmdSettings);
            m.addSeparator();
            add (tr ("Başlangıç ekranı"), cmdStartPage);
            m.addSeparator();
            add (tr ("Çıkış"), cmdQuit);
        }
        else if (index == 1)
        {
            add (tr ("Yeni proje"), cmdNew);
            add (tr ("Aç…"), cmdOpen);
            juce::PopupMenu recents;
            recent.createPopupMenuItems (recents, recentBase, false, true);
            m.addSubMenu (tr ("Son projeler"), recents, recent.getNumFiles() > 0);
            m.addSeparator();
            add (tr ("Kaydet"), cmdSave);
            add (tr ("Farklı kaydet…"), cmdSaveAs);
            m.addSeparator();
            add (tr ("Ses içe aktar…"), cmdImport);
            add (tr ("Export…"), cmdBounce);
        }
        else if (index == 2)
        {
            add (tr ("Geri al"), cmdUndo, ! doc.done.empty());
            add (tr ("Yinele"), cmdRedo, ! doc.undone.empty());
            m.addSeparator();
            add (tr ("Kopyala"), cmdCopy);
            add (tr ("Yapıştır"), cmdPaste);
            add (tr ("Çoğalt"), cmdDuplicate);
            add (tr ("Sil"), cmdDelete);
            add (tr ("Tümünü seç"), cmdSelectAll);
            m.addSeparator();
            juce::PopupMenu addMenu;
            addChannelItems (addMenu, actions, nullptr);
            m.addSubMenu (tr ("Kanal ekle"), addMenu);
        }
        else
        {
            add ("Tracks", cmdToggleTracks, true, showTracks);
            add ("Mixer", cmdToggleMixer, true, showMixer);
            m.addSeparator();
            add (tr ("Seçim aracı"), cmdToolSelect, true, timeline.getTool() == Timeline::pointer);
            add (tr ("Kesme aracı"), cmdToolCut, true, timeline.getTool() == Timeline::scissors);
            add ("Metronom", cmdMetronome, true, engine.metronome);
        }
        return m;
    }

    void menuItemSelected (int id, int) override
    {
        if (id >= recentBase) openFile (recent.getFile (id - recentBase));
        else perform (id);
    }

    // push-to-talk: F9 held
    bool keyStateChanged (bool) override
    {
        if (prefs.voicePushToTalk() && voice.running())
        {
            const bool down = juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::F9Key);
            if (down != pttKey) { pttKey = down; voice.talk (down); micBtn.setToggleState (down || voice.running(), juce::dontSendNotification); }
        }
        return false;
    }

    // --- voice commands (Bölüm 9) ---
    void setupVoice()
    {
        micBtn.setClickingTogglesState (false);
        micBtn.onClick = [this]
        {
            if (voice.state() == VoiceControl::State::loading) return;
            if (prefs.voicePushToTalk() && voice.running()) return; // held = talk, see onStateChange
            prefs.set ("voiceEnabled", ! voice.running());
            applyVoice();
        };
        micBtn.onStateChange = [this]
        {
            if (prefs.voicePushToTalk() && voice.running()) voice.talk (micBtn.isDown());
        };
        voice.onStateChange = [this] { updateMic(); };
        voice.onWake = [this] { cue (false); toast (tr ("Dinliyorum…")); };
        voice.onCommand = [this] (const voice::Command& c, const juce::String& heard) { runVoice (c, heard); };
        applyVoice();
    }

    void applyVoice()
    {
        if (prefs.voiceEnabled()) voice.start(); else voice.stop();
        updateMic();
        if (prefs.voiceEnabled() && ! voice.running()) toast (tr ("Sesli komut: ") + voice.stateText(), Toasts::error);
    }

    void updateMic()
    {
        micBtn.setToggleState (voice.state() == VoiceControl::State::listening, juce::dontSendNotification);
        micBtn.setTooltip (tr ("Sesli komut — ") + voice.stateText()
                           + (prefs.voicePushToTalk() ? tr ("\nBas-konuş: butonu ya da F9'u basılı tutun") : juce::String()));
    }

    // a short two-tone beep through the preview voice: rising = heard, falling = done
    void cue (bool done)
    {
        const double rate = 44100.0;
        auto b = std::make_shared<juce::AudioBuffer<float>> (2, (int) (rate * 0.16));
        for (int i = 0; i < b->getNumSamples(); ++i)
        {
            const bool second = i > b->getNumSamples() / 2;
            const double f = (second != done) ? 1320.0 : 880.0;
            const float env = 0.18f * std::sin (juce::MathConstants<float>::pi * (float) (i % (b->getNumSamples() / 2)) / (float) (b->getNumSamples() / 2));
            const float v = env * (float) std::sin (2.0 * juce::MathConstants<double>::pi * f * i / rate);
            b->setSample (0, i, v);
            b->setSample (1, i, v);
        }
        engine.playPreview (b, rate);
    }

    void runVoice (const voice::Command& c, const juce::String& heard)
    {
        using K = voice::Command;
        juce::ignoreUnused (heard);
        const double pos = engine.position.load();
        switch (c.kind)
        {
            case K::recordStart:   if (! engine.recording) recordPressed(); break;
            case K::recordStop:    if (engine.recording) finishRecord(); break;
            case K::play:          if (! engine.playing) engine.play(); break;
            case K::stop:          if (engine.recording) finishRecord(); else if (engine.playing) engine.stopOrRewind(); break;
            case K::home:          engine.locate (0.0); break;
            case K::back:          engine.locate (juce::jmax (0.0, pos - c.seconds)); break;
            case K::forward:       engine.locate (pos + c.seconds); break;
            case K::backAndRecord:
                if (engine.recording) finishRecord();
                if (engine.playing) engine.stopOrRewind();
                engine.locate (juce::jmax (0.0, pos - c.seconds));
                recordPressed();
                break;
            case K::rerecord:
            {
                if (engine.recording) finishRecord();
                if (engine.playing) engine.stopOrRewind();
                if (! lastTakes.empty())
                {
                    Doc::Lists lists;
                    for (auto& [ch, id] : lastTakes)
                    {
                        bool live = false;
                        for (auto& t : engine.tracks) live = live || t.get() == ch;
                        if (! live) continue;
                        auto list = engine.getClips (*ch);
                        const auto before = list.size();
                        list.erase (std::remove_if (list.begin(), list.end(), [id = id] (const Clip& x) { return x.id == id; }), list.end());
                        if (list.size() != before) lists.emplace_back (ch, std::move (list));
                    }
                    lastTakes.clear();
                    if (! lists.empty()) { doc.setClipLists (engine, std::move (lists)); timeline.reloadClips(); }
                    if (lastRecordStart >= 0.0) engine.locate (lastRecordStart);
                }
                recordPressed();
                break;
            }
            case K::deleteLast:
            {
                if (engine.recording) finishRecord();
                Doc::Lists lists;
                for (auto& [ch, id] : lastTakes)
                {
                    bool live = false;
                    for (auto& t : engine.tracks) live = live || t.get() == ch;
                    if (! live) continue;
                    auto list = engine.getClips (*ch);
                    const auto before = list.size();
                    list.erase (std::remove_if (list.begin(), list.end(), [id = id] (const Clip& x) { return x.id == id; }), list.end());
                    if (list.size() != before) lists.emplace_back (ch, std::move (list));
                }
                lastTakes.clear();
                lastRecordStart = -1.0;
                if (lists.empty()) { toast (tr ("Silinecek kayıt yok")); return; }
                doc.setClipLists (engine, std::move (lists));
                timeline.reloadClips();
                break;
            }
            case K::metroOn:
            case K::metroOff:
                engine.metronome = c.kind == K::metroOn;
                metro.setToggleState (engine.metronome, juce::dontSendNotification);
                break;
            case K::volumeDown:
            case K::volumeUp:
                engine.master.gain = juce::jlimit (0.0f, 4.0f, engine.master.gain.load() * juce::Decibels::decibelsToGain (c.kind == K::volumeUp ? 3.0f : -3.0f));
                refreshViews();
                break;
            case K::mute:
                if (auto* ch = timeline.focusedChannel()) { ch->mute = true; refreshViews(); }
                else { toast (tr ("Susturulacak kanal seçili değil")); return; }
                break;
            case K::undo:          perform (cmdUndo); break;
            case K::none:          return;
        }
        cue (true);
        toast (tr ("Sesli komut: ") + voice::describe (c));
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (const int id = shortcuts.commandFor (k); id != 0)
        {
            later ([this, id] { perform (id); }); // not inside the strip that has the focus
            return true;
        }
        return false;
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        if (juce::Component::getCurrentlyFocusedComponent() == nullptr) grabKeyboardFocus();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        const int w = getWidth();

        // control bar: graphite with a soft top light and a dark seam
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff30353d), 0.0f, 0.0f, juce::Colour (0xff23272d), 0.0f,
                                                 (float) barH, false));
        g.fillRect (0, 0, w, barH);
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRect (0, 0, w, 1);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillRect (0, barH - 1, w, 1);

        // status bar along the bottom
        const int sy = getHeight() - statusH;
        g.setColour (theme::panel.darker (0.1f));
        g.fillRect (0, sy, w, statusH);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillRect (0, sy, w, 1);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (barH).reduced (8, 8);
        auto status = r.removeFromBottom (statusH);

        const int bh = 30;
        auto fit = [bh] (juce::Rectangle<int> a) { return a.withSizeKeepingCentre (a.getWidth(), bh); };
        libraryBtn.setBounds (fit (bar.removeFromLeft (92)));
        bar.removeFromLeft (8);
        tracksBtn.setBounds (fit (bar.removeFromLeft (38)));
        mixerBtn.setBounds (fit (bar.removeFromLeft (38)));
        bar.removeFromLeft (12);
        pointerBtn.setBounds (fit (bar.removeFromLeft (38)));
        cutBtn.setBounds (fit (bar.removeFromLeft (38)));

        auto centre = juce::Rectangle<int> (0, bar.getY(), 5 * 40 + 6 + 34 + 12 + 380 + 8 + 34, bar.getHeight())
                          .withCentre ({ getWidth() / 2, bar.getCentreY() });
        play.setBounds (fit (centre.removeFromLeft (40)));
        stop.setBounds (fit (centre.removeFromLeft (40)));
        record.setBounds (fit (centre.removeFromLeft (40)));
        metro.setBounds (fit (centre.removeFromLeft (40)));
        cycleBtn.setBounds (fit (centre.removeFromLeft (40)));
        centre.removeFromLeft (6);
        bypassAllBtn.setBounds (fit (centre.removeFromLeft (34)));
        centre.removeFromLeft (12);
        time.setBounds (centre.removeFromLeft (380).withSizeKeepingCentre (380, 40));
        centre.removeFromLeft (8);
        micBtn.setBounds (fit (centre.removeFromLeft (34)));

        perf.setBounds (status.reduced (6, 3).removeFromLeft (400));
        scanBar.setBounds (status.reduced (6, 5).removeFromRight (520));
        startPage.setBounds (getLocalBounds());

        // Tracks on top, the mixer below (Studio One style); the Kütüphane panel floats over them on the right
        auto area = r;
        timeline.setVisible (showTracks);
        mixerPanel.setVisible (showMixer);
        split.setVisible (showTracks && showMixer);
        if (showTracks && showMixer)
        {
            const int mixH = juce::jlimit (240, juce::jmax (240, area.getHeight() - 160), (int) (area.getHeight() * mixerShare));
            mixerPanel.setBounds (area.removeFromBottom (mixH));
            split.setBounds (area.removeFromBottom (6));
            timeline.setBounds (area);
        }
        else if (showMixer) mixerPanel.setBounds (area);
        else timeline.setBounds (area);
        placeLibrary();
    }

    // the floating Kütüphane panel: right edge of the work area, slid in by its animation
    void placeLibrary()
    {
        const auto area = mainArea();
        const int w = juce::jlimit (320, 440, getWidth() / 4) + LibraryDrawer::shadowW;
        const int x = area.getRight() - juce::roundToInt ((float) w * libraryDrawer.shown());
        libraryDrawer.setBounds (x, area.getY(), w, area.getHeight());
        if (libraryDrawer.isVisible()) libraryDrawer.toFront (false);
    }

    // right-click on the metronome: Tap Tempo (a small panel: every click on TAP sets the tempo), and the click itself
    void showMetroMenu()
    {
        juce::PopupMenu m;
        m.addItem ("Tap Tempo", [this] { showTapPanel(); });
        m.addItem (tr ("Metronom"), true, engine.metronome, [this]
        {
            engine.metronome = ! engine.metronome;
            metro.setToggleState (engine.metronome, juce::dontSendNotification);
        });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (metro));
    }

    struct TapPanel : juce::Component, private juce::Timer
    {
        TapPanel (Lcd& l, Engine& e) : lcd (l), engine (e)
        {
            tap.setButtonText ("TAP");
            tap.setWantsKeyboardFocus (false);
            tap.setTriggeredOnMouseDown (true); // the beat is the press, not the release
            tap.onClick = [this] { lcd.tap(); taps++; repaint(); };
            addAndMakeVisible (tap);
            setSize (220, 112);
            startTimerHz (10);
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (theme::text);
            Fonts::drawTabular (g, juce::String (engine.bpm.load(), 1) + " BPM", getLocalBounds().removeFromTop (40).toFloat(),
                                juce::Justification::centred, Fonts::medium (22.0f));
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (11.0f));
            g.drawText (taps < 2 ? tr ("Ritimde tıklayın (Space de olur)") : tr ("Tempo güncellendi"),
                        getLocalBounds().removeFromBottom (18), juce::Justification::centred);
        }
        void resized() override { tap.setBounds (getLocalBounds().reduced (12, 0).withTrimmedTop (42).withTrimmedBottom (22)); }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress (' ')) { tap.triggerClick(); return true; }
            return false;
        }
        void timerCallback() override
        {
            const double b = engine.bpm.load();
            if (! juce::approximatelyEqual (b, shownBpm)) { shownBpm = b; repaint (getLocalBounds().removeFromTop (40)); }
        }
        Lcd& lcd;
        Engine& engine;
        juce::TextButton tap;
        int taps = 0;
        double shownBpm = -1.0;
    };

    void showTapPanel()
    {
        auto panel = std::make_unique<TapPanel> (time, engine);
        panel->setWantsKeyboardFocus (true);
        juce::CallOutBox::launchAsynchronously (std::move (panel), metro.getScreenBounds(), nullptr);
    }

private:
    enum { recentBase = 1000 };
    static constexpr int barH = 52, statusH = 26;

    juce::Rectangle<int> mainArea() const { return getLocalBounds().withTrimmedTop (barH).withTrimmedBottom (statusH); }

    void later (std::function<void()> f)
    {
        juce::Component::SafePointer<Mixer> safe (this);
        juce::MessageManager::callAsync ([safe, f] { if (safe != nullptr) f(); });
    }

    void perform (int id)
    {
        switch (id)
        {
            case cmdNew:          guard ([this] { newProject(); }); break;
            case cmdOpen:         chooseProject(); break;
            case cmdSave:         save (false); break;
            case cmdSaveAs:       save (true); break;
            case cmdBounce:       askBounce(); break;
            case cmdQuit:         juce::JUCEApplication::getInstance()->systemRequestedQuit(); break;
            case cmdUndo:         if (doc.undo()) rebuild(); break;
            case cmdRedo:         if (doc.redo()) rebuild(); break;
            case cmdImport:       timeline.importDialog(); break;
            case cmdPlay:         if (engine.playing) stopPressed(); else engine.play(); break;
            case cmdRecord:       recordPressed(); break;
            case cmdHome:         engine.locate (0.0); break;
            case cmdToggleMixer:  setViews (showMixer ? true : showTracks, ! showMixer); break;
            case cmdToggleTracks: setViews (! showTracks, showTracks ? true : showMixer); break;
            case cmdToolSelect:   setTool (Timeline::pointer); break;
            case cmdToolCut:      setTool (Timeline::scissors); break;
            case cmdTap:          time.tap(); break;
            case cmdMetronome:    metro.triggerClick(); break;
            case cmdCycle:        timeline.toggleCycle(); break;
            case cmdSettings:     showSettings(); break;
            case cmdAbout:        showAbout(); break;
            case cmdStartPage:    guard ([this] { showStartPage(); }); break;
            default:              if (showTracks) timeline.command (id); break;
        }
    }

public:
    // --- project ---

    void newProject (const juce::String& templateName = {})
    {
        dropViews();
        doc.clear();
        engine.clear();
        engine.cycle = false;
        engine.cycleStart = engine.cycleEnd = 0.0;
        applySignature();
        applyTemplate (templateName);
        for (auto& c : engine.tracks) c->height = prefs.trackHeight();
        projectFile = juce::File();
        doc.dirty = false;
        rebuild();
    }

    void openFile (const juce::File& f)
    {
        guard ([this, f]
        {
            const auto v = juce::JSON::parse (f);
            if (v["format"].toString() != PROJECT_FORMAT)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Açılamadı"),
                                                        f.getFullPathName());
                return;
            }

            dropViews(); // views go before the channels they point to
            doc.clear();
            const auto problems = project::load (engine, library.format, v, f.getParentDirectory());
            projectFile = f;
            doc.dirty = false;
            remember (f);
            rebuild();
            hideStartPage();

            if (problems.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Sorunlarla açıldı"),
                                                        problems);
        });
    }

    void chooseProject()
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Proje aç"), startFolder(), "*.mixdesk");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult().existsAsFile()) openFile (fc.getResult());
                              });
    }

    juce::RecentlyOpenedFilesList& recentFiles() { return recent; }
    Engine& getEngine() { return engine; }
    PluginLibrary& getLibrary() { return library; }
    juce::AudioDeviceManager& getDevices() { return devices; }
    Shortcuts& getShortcuts() { return shortcuts; }

private:
    void showStartPage()
    {
        startPage.refresh();
        startPage.setVisible (true);
        startPage.toFront (false);
        resized();
    }

    void hideStartPage()
    {
        startPage.setVisible (false);
        grabKeyboardFocus();
    }

    void applySignature() // the default time signature from the settings
    {
        const auto sig = juce::StringArray::fromTokens (prefs.sig(), "/", "");
        if (sig.size() == 2 && sig[0].getIntValue() > 0 && sig[1].getIntValue() > 0)
        {
            engine.beats = sig[0].getIntValue();
            engine.unit = sig[1].getIntValue();
        }
    }

    // starting layouts for a new project
    void applyTemplate (const juce::String& name)
    {
        auto audio = [this] (const char* n) { engine.add (ChannelKind::audio).name = tr (n); };
        if (name == "vocal")
        {
            audio ("Vokal");
            audio ("Vokal 2");
            audio ("Beat");
            engine.add (ChannelKind::aux).name = "Reverb";
            engine.add (ChannelKind::aux).name = "Delay";
        }
        else if (name == "mix")
        {
            for (int i = 0; i < 8; ++i) engine.add (ChannelKind::audio);
            engine.add (ChannelKind::aux).name = "Reverb";
            engine.add (ChannelKind::aux).name = "Delay";
        }
        else if (name == "beat")
        {
            engine.add (ChannelKind::instrument).name = "Drums";
            engine.add (ChannelKind::instrument).name = "Bass";
            engine.add (ChannelKind::instrument).name = "Keys";
            audio ("Vokal");
        }
        else if (name == "record")
        {
            for (int i = 0; i < 4; ++i) engine.add (ChannelKind::audio).armed = i == 0;
        }
    }

    // --- channel actions (menus of the Tracks area and the mixer) ---

    void setupActions()
    {
        actions.add = [this] (ChannelKind kind, Channel* after)
        {
            auto& c = engine.add (kind, after != nullptr && after->isBus == (kind == ChannelKind::aux || kind == ChannelKind::bus)
                                             ? after : nullptr);
            c.height = prefs.trackHeight();
            doc.touch();
            rebuild();
        };
        actions.remove = [this] (Channel& c)
        {
            juce::Component::SafePointer<Mixer> safe (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, tr ("Kanalı sil"),
                                                c.name + tr (" silinsin mi? Bu işlem geri alınamaz."), tr ("Sil"), tr ("Vazgeç"),
                                                this, juce::ModalCallbackFunction::create ([safe, ch = &c] (int ok)
            {
                if (ok == 0 || safe == nullptr || ! safe->engine.owns (ch)) return;
                crash::step (crash::u8 ("Kanal siliniyor: ") + ch->name);
                safe->doc.clear(); // undo steps point at the channel
                safe->closeRetired (true); // replaced instruments: their hidden windows point at the channel too
                safe->dropViews(); // views go before the channel they point to
                safe->engine.remove (*ch);
                safe->doc.touch();
                safe->rebuild();
            }));
        };
        actions.duplicate = [this] (Channel& c) { duplicateChannel (c); };
        actions.addDrums = [this] (Channel* after)
        {
            auto& c = engine.add (ChannelKind::instrument, after != nullptr && ! after->isBus ? after : nullptr);
            c.name = "Drums";
            c.height = prefs.trackHeight();
            juce::String error;
            if (auto rack = engine.makeInsert (library.format, DrumRack::describe(), error)) engine.setInstrument (c, std::move (rack));
            doc.touch();
            rebuild();
            timeline.newDrumPattern (c);
        };
        actions.chooseInstrument = [this] (Channel& c, juce::Component& target)
        {
            try
            {
                juce::Component::SafePointer<Mixer> safe (this);
                crash::step (crash::u8 ("Enstrüman seçici açılıyor: ") + c.name);
                showPluginPicker (library, target, c.instrument != nullptr, true, [safe, ch = &c] (const juce::PluginDescription& d)
                {
                    try
                    {
                        if (safe == nullptr || ! safe->engine.owns (ch)) return;
                        crash::step (crash::u8 ("Enstrüman seçildi: ") + d.name + " -> " + ch->name);
                        safe->engine.loadInsertAsync (safe->library.format, d, [safe, ch, name = d.name] (std::unique_ptr<Insert> made, const juce::String& error)
                        {
                            try
                            {
                                if (safe == nullptr || ! safe->engine.owns (ch)) return;
                                crash::step (crash::u8 ("Enstrüman yükleme tamamlandı: ") + name + (made != nullptr ? " (ok)" : " (hata: " + error + ")"));
                                if (made == nullptr)
                                {
                                    toast (name + tr (" yüklenemedi: ") + error, Toasts::error); // the channel keeps what it had
                                    return;
                                }
                                crash::note (tr ("Enstrüman takılıyor: ") + name + tr (" → ") + ch->name);
                                safe->retire (safe->engine.setInstrument (*ch, std::move (made)));
                                safe->doc.touch();
                                safe->refreshViews();
                                // editör kararı ve pencere açma eklenti kodu çalıştırıyor: her adım korumalı ve debug.log'a yazılır
                                juce::MessageManager::callAsync ([safe, ch]
                                {
                                    try
                                    {
                                        if (safe == nullptr || ! safe->engine.owns (ch)) return;
                                        auto& i = ch->instrument;
                                        if (i == nullptr || i->plugin == nullptr || i->crashed) return;
                                        crash::step (crash::u8 ("Enstrüman editörü denetleniyor: ") + i->plugin->getName()
                                                     + (i->sandbox != nullptr ? " [korumali]" : " [program icinde]"));
                                        if (i->sandbox != nullptr && i->sandbox->failed()) return; // its process is gone: nothing to show
                                        bool editor = false;
                                        crash::guarded (tr ("Plug-in editörü var mı: ") + i->plugin->getName(),
                                                        [&] { editor = i->plugin->hasEditor(); });
                                        if (editor)
                                        {
                                            crash::step (crash::u8 ("Enstrüman penceresi açılıyor: ") + ch->name);
                                            safe->actions.showInstrument (*ch);
                                            crash::step (crash::u8 ("Enstrüman penceresi açık: ") + ch->name);
                                        }
                                    }
                                    catch (const std::exception& e)
                                    {
                                        crash::step (crash::u8 ("Enstrüman editörü hatası: ") + juce::String::fromUTF8 (e.what()));
                                    }
                                    catch (...)
                                    {
                                        crash::step (crash::u8 ("Enstrüman editörü bilinmeyen bir hatayla karşılaştı"));
                                    }
                                });
                            }
                            catch (const std::exception& e)
                            {
                                crash::step (crash::u8 ("Enstrüman yüklenirken hata: ") + juce::String::fromUTF8 (e.what()));
                            }
                            catch (...)
                            {
                                crash::step (crash::u8 ("Enstrüman yüklenirken bilinmeyen bir hata oluştu"));
                            }
                        });
                    }
                    catch (const std::exception& e)
                    {
                        crash::step (crash::u8 ("Enstruman secilirken hata: ") + juce::String::fromUTF8 (e.what()));
                    }
                    catch (...)
                    {
                    }
                },
                [safe, ch = &c]
                {
                    try
                    {
                        if (safe == nullptr) return;
                        safe->retire (safe->engine.setInstrument (*ch, nullptr));
                        safe->doc.touch();
                        safe->refreshViews();
                    }
                    catch (...)
                    {
                    }
                });
            }
            catch (const std::exception& e)
            {
                crash::step (crash::u8 ("Enstrüman seçici hata: ") + juce::String::fromUTF8 (e.what()));
            }
            catch (...)
            {
                crash::step (crash::u8 ("Enstrüman seçici bilinmeyen bir hatayla karşılaştı"));
            }
        };
        actions.showInstrument = [this] (Channel& c)
        {
            if (c.instrument == nullptr) return;
            if (dynamic_cast<DrumRack*> (c.instrument->plugin.get()) != nullptr) { timeline.openDrumEditor (c); return; }
            openPluginWindow (*c.instrument, doc, c.name, &engine, &c);
        };
        actions.changed = [this] (Channel&) { doc.touch(); later ([this] { refreshViews(); }); };
        actions.savePreset = [this] (Channel& c) { preset::askSave (c, this); };
        actions.presetItems = [this] (Channel& c, juce::PopupMenu& m)
        {
            preset::addLoadItems (m, engine, doc, library.format, c, [this] { later ([this] { rebuild(); }); });
        };
    }

    // a copy right after the original: settings, plug-ins (with their state), sends, regions and automation
    void duplicateChannel (Channel& c)
    {
        auto& d = engine.add (c.kind, &c);
        d.name = c.name + tr (" kopya");
        d.colour = c.colour;
        d.gain = c.gain.load();
        d.pan = c.pan.load();
        d.mute = c.mute.load();
        d.mono = c.mono.load();
        d.invert = c.invert.load();
        d.group = c.group;
        d.height = c.height;
        d.inputSel = c.inputSel.load();
        engine.route (d.output, c.output);

        juce::StringArray problems;
        for (int i = 0; i < (int) c.inserts.size(); ++i)
            if (auto* in = slotAt (c.inserts, i); in != nullptr && in->plugin != nullptr)
            {
                juce::MemoryBlock state;
                in->plugin->getStateInformation (state);
                juce::String error;
                auto copy = engine.makeInsert (library.format, in->plugin->getPluginDescription(), error, &state);
                if (copy == nullptr) { problems.add (in->plugin->getName() + ": " + error); continue; }
                copy->bypass = in->bypass.load();
                engine.swapInsert (d, i, copy);
            }
        for (int i = 0; i < (int) c.sends.size(); ++i)
        {
            auto& s = engine.ensureSend (d, i);
            engine.route (s.target, c.sends[(size_t) i]->target);
            s.gain = c.sends[(size_t) i]->gain.load();
            s.pre = c.sends[(size_t) i]->pre.load();
        }

        auto clips = engine.getClips (c);
        for (auto& clip : clips)
        {
            clip.id = engine.nextId();
            if (clip.run != nullptr) clip.fx = engine.snapshotFx (*clip.run);
            clip.run = nullptr;
        }
        engine.setClips (d, std::move (clips));
        for (auto& lane : engine.getLanes (c))
            engine.setPoints (d, lane.key, lane.pts, lane.name);
        engine.setAutoMode (d, c.autoMode);

        doc.touch();
        rebuild();
        if (! problems.isEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Çoğalt"), problems.joinIntoString ("\n"));
    }

    // --- views ---

    void setViews (bool tracks, bool mix)
    {
        if (! tracks && ! mix) tracks = true; // one of them is always there
        showTracks = tracks;
        showMixer = mix;
        tracksBtn.setToggleState (showTracks, juce::dontSendNotification);
        mixerBtn.setToggleState (showMixer, juce::dontSendNotification);
        resized();
    }

    void refreshViews()
    {
        mixerPanel.rebuild();
        timeline.rebuild();
        repaint();
    }

    void setTool (Timeline::Tool t)
    {
        timeline.setTool (t);
        pointerBtn.setToggleState (t == Timeline::pointer, juce::dontSendNotification);
        cutBtn.setToggleState (t == Timeline::scissors, juce::dontSendNotification);
    }

    void updateToolTips()
    {
        pointerBtn.setTooltip (tr ("Seçim aracı (") + shortcuts.keyText (cmdToolSelect) + ")");
        static const char* mods[] { "", "Ctrl", "Alt", "Shift" };
        cutBtn.setTooltip (tr ("Kesme aracı (") + shortcuts.keyText (cmdToolCut) + ")"
                           + (shortcuts.tempCutModifier > 0 ? tr (". ") + mods[shortcuts.tempCutModifier] + tr (" basılıyken geçici") : juce::String()));
    }

    void setTempo (double v)
    {
        engine.bpm = juce::jlimit (20.0, 300.0, v);
        doc.touch();
        time.repaint();
    }

    void setSnapId (int id) // 1 = Off ... 6 = 1/32
    {
        static const int divisions[] { 0, 0, -1, 4, 8, 16, 32 };
        timeline.setSnap (divisions[juce::jlimit (1, 6, id)]);
    }

    // right-click on the LCD: Tap Tempo, time signature, snap
    void showLcdMenu (juce::Component& target)
    {
        juce::PopupMenu m, sig, snap;
        m.addItem ("Tap Tempo", [this] { time.tap(); });
        m.addItem (tr ("Tempoyu yaz…"), [this]
        {
            auto* w = new juce::AlertWindow ("Tempo", {}, juce::MessageBoxIconType::NoIcon, this);
            w->addTextEditor ("bpm", juce::String (engine.bpm.load(), 1), "BPM");
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton (tr ("Vazgeç"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
            {
                const double v = w->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue();
                if (r == 1 && v >= 20.0 && v <= 300.0) setTempo (v);
            }), true);
        });
        for (int i = 0; i < numSigs; ++i)
            sig.addItem (juce::String (sigs[i][0]) + "/" + juce::String (sigs[i][1]), true,
                         engine.beats == sigs[i][0] && engine.unit == sigs[i][1], [this, i]
                         {
                             engine.beats = sigs[i][0];
                             engine.unit = sigs[i][1];
                             doc.touch();
                             timeline.repaint();
                         });
        static const std::pair<const char*, int> grids[] { { "Off", 0 }, { "Bar", -1 }, { "1/4", 4 }, { "1/8", 8 },
                                                           { "1/16", 16 }, { "1/32", 32 } };
        for (int i = 0; i < 6; ++i)
            snap.addItem (grids[i].first, true, timeline.getSnap() == grids[i].second, [this, i] { setSnapId (i + 1); });
        m.addSubMenu (tr ("Ölçü (zaman işareti)"), sig);
        m.addSubMenu ("Snap", snap);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void showAbout() { AboutView::show (this); }

    // --- saving, export, recording ---

    void save (bool saveAs, std::function<void()> then = {})
    {
        if (saveAs || projectFile == juce::File())
        {
            chooser = std::make_unique<juce::FileChooser> (tr ("Projeyi kaydet"), projectFile == juce::File() ? startFolder() : projectFile,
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
        engine.flushSwaps();
        if (! f.replaceWithText (juce::JSON::toString (project::save (engine, f.getParentDirectory()))))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    tr ("Kaydedilemedi"), f.getFullPathName());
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

    // File > Export…: the Export window; the render runs offline at the chosen rate, then the device takes over again
    void askBounce()
    {
        if (engine.lengthSeconds() <= 0.0)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Export", tr ("Önce bir kanala ses yükleyin."));
            return;
        }
        if (exportWindow != nullptr) { exportWindow->toFront (true); return; }

        auto* device = devices.getCurrentAudioDevice();
        ExportView::Ranges r;
        r.projectEnd = juce::jmax (engine.lengthSeconds(), engine.fxEndSeconds());
        r.sel = timeline.selectionSpan (r.selStart, r.selEnd);
        r.cycle = engine.cycleValid();
        r.cycleStart = engine.cycleStart;
        r.cycleEnd = engine.cycleEnd;
        const auto name = projectFile == juce::File() ? juce::String ("Mixdown") : projectFile.getFileNameWithoutExtension();
        auto* view = new ExportView (name, startFolder(), device != nullptr ? device->getCurrentSampleRate() : 48000.0, r);
        juce::Component::SafePointer<ExportView> safeView (view);
        view->onStart = [this, safeView] (const exporter::Settings& s)
        {
            if (safeView == nullptr || exporting) return;
            if (engine.playing) engine.stopOrRewind();
            exporting = true;
            engine.flushSwaps();
            devices.removeAudioCallback (&engine); // the render runs offline, at the chosen rate
            engine.prepare (s.rate, 512);
            engine.startOffline (s.start);
            safeView->run (engine, s, [this] (juce::String) { endExport(); });
        };
        view->onCancel = [this] { endExport(); };
        exportWindow = new ToolWindow ("Export", view);
    }

    void endExport()
    {
        if (! exporting) return;
        exporting = false;
        engine.playing = false;
        devices.addAudioCallback (&engine); // prepares the engine for the device again
        engine.stopOrRewind();
    }

public:
    void rebuild()
    {
        mixerPanel.rebuild();
        timeline.rebuild();
        syncTransport();
        resized();
        repaint();
    }

private:
    void dropViews()
    {
        mixerPanel.clear();
        timeline.clear();
    }

    // tempo, signature and metronome come from the engine (after New or Open)
    void syncTransport()
    {
        metro.setToggleState (engine.metronome, juce::dontSendNotification);
        time.repaint();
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
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, tr ("Kayıt"), text);
        };

        bool armed = false;
        for (auto& c : engine.tracks) armed = armed || (c->armed && c->kind == ChannelKind::audio);
        if (! armed)
        {
            info (tr ("Önce bir izi kayda hazırlayın: iz başlığında ya da strip'te R."));
            return;
        }

        auto* device = devices.getCurrentAudioDevice();
        if (device == nullptr || device->getActiveInputChannels().isZero())
        {
            info (tr ("Açık bir ses girişi yok. Ayarlar > Ses sayfasından giriş aygıtını ve kanallarını seçin."));
            return;
        }

        const auto folder = prefs.recordFolder().isNotEmpty() ? juce::File (prefs.recordFolder()) // Ayarlar > Dosyalar
                          : projectFile == juce::File()
                                ? documentsFolder().getChildFile ("Recordings")
                                : projectFile.getParentDirectory().getChildFile ("Recordings");
        const double startPos = engine.position.load();
        if (! engine.startRecord (folder))
            info (tr ("Kayıt dosyası oluşturulamadı: ") + folder.getFullPathName());
        else
            lastRecordStart = startPos;
    }

    // stops, then puts every take on its track as a region (one undo step)
    void finishRecord()
    {
        const auto takes = engine.endRecord();
        lastTakes.clear();
        if (! takes.empty()) lastRecordStart = takes.front().start;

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
            lastTakes.emplace_back (take.channel, clip.id); // "son kaydı sil"
            lists.emplace_back (take.channel, std::move (list));
        }

        if (! lists.empty()) doc.setClipLists (engine, std::move (lists));
        timeline.reloadClips();
    }

    static juce::File settingsFile() { return appFile ("audio.xml"); }

    void showSettings (int page = -1)
    {
        if (settingsWindow == nullptr)
            settingsWindow = std::make_unique<SettingsWindow> (new SettingsView (devices, library, shortcuts, prefs, [this]
            {
                later ([this]
                {
                    updateToolTips();
                    setSnapId (prefs.defaultSnap());
                    mixerPanel.setStripWidth (prefs.stripWidth());
                    engine.sandboxed = prefs.sandboxPlugins();
                    if (const auto folders = prefs.libraryFolders().joinIntoString ("|"); folders != shownFolders)
                    {
                        shownFolders = folders;
                        browserPanel.refresh();
                    }
                    if (const auto v = voiceConfig(); v != shownVoice) { shownVoice = v; applyVoice(); }
                    voice.setSensitivity (prefs.voiceSensitivity());
                });
            }));
        static_cast<SettingsView*> (settingsWindow->getContentComponent())->setVoiceControl (&voice);
        if (page >= 0) static_cast<SettingsView*> (settingsWindow->getContentComponent())->show (page);
        settingsWindow->setVisible (true);
        settingsWindow->toFront (true);
    }

    void timerCallback() override
    {
        const prof::Scope whole ("Mixer::timer (toplam)");
        ++ticks;
        {
            const prof::Scope p ("Mixer: strip tick (meter)");
            mixerPanel.tick();
        }
        engine.service(); // plug-ins that were taken out: swapped once they have faded
        if (! retired.empty()) closeRetired();
        // the checks below walk every insert (dynamic_cast, atomics): 10 times a second is plenty
        if (ticks % 3 == 0)
            if (engine.takeEdited()) doc.touch(); // changes made in a plug-in's own window
        if (ticks % 15 == 0 && engine.refreshFx()) // twice a second: Event FX changes into their regions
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

        if (const auto name = ticks % 3 == 0 ? engine.takeCrashed() : juce::String(); name.isNotEmpty())
        {
            mixerPanel.refreshAll();
            crash::note (tr ("Plug-in kapatıldı: ") + name);
            toast (name + (engine.sandboxed ? tr (" yanıt vermiyor; plug-in kapatıldı, program çalışmaya devam ediyor.")
                                            : tr (" hata verdi ve kapatıldı. Projeyi kaydedip programı yeniden başlatın.")),
                   Toasts::error);
        }

        if (showTracks)
        {
            const prof::Scope p ("Mixer: timeline tick");
            timeline.tick();
        }
        play.setToggleState (engine.playing, juce::dontSendNotification);
        record.setToggleState (engine.recording, juce::dontSendNotification);
        metro.setToggleState (engine.metronome, juce::dontSendNotification);
        cycleBtn.setToggleState (engine.cycle, juce::dontSendNotification);

        if (ticks % 10 == 0) // the scan status and the window title: 3 times a second (strings, no hurry)
        {
            const bool scanning = library.scanning();
            if (scanBar.isVisible() != scanning) scanBar.setVisible (scanning);
            if (scanning) scanBar.setTextToDisplay (tr ("Plug-in taranıyor: ") + library.scanStatus());

            const auto title = juce::String (APP_NAME) + " - " + (projectFile == juce::File() ? tr ("Adsız")
                                                                                               : projectFile.getFileNameWithoutExtension())
                               + (doc.dirty ? " *" : "");
            if (title != shownTitle)
            {
                shownTitle = title;
                if (auto* window = getTopLevelComponent()) window->setName (title);
            }
        }
        if (prof::enabled()) prof::report();
    }

    static constexpr int numSigs = 15;
    static constexpr int sigs[numSigs][2] { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 }, { 3, 8 }, { 5, 8 },
                                            { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 }, { 2, 2 }, { 3, 2 }, { 4, 2 } };

    PluginLibrary library;              // before engine: the plugin format outlives its instances
    Engine engine;                      // before devices and views: destroyed after them
    Doc doc;                            // holds plug-ins for undo: destroyed before the library
    juce::AudioDeviceManager devices;
    Shortcuts shortcuts;
    ChannelActions actions;
    Timeline timeline { engine, doc };  // after engine and doc, which its views point to
    MixerPanel mixerPanel { engine, library, doc };
    SplitBar split;
    IconButton tracksBtn { "Tracks", icons::tracks(), juce::Colour (0xff5aa8ff) },
        mixerBtn { "Mixer", icons::mixer(), juce::Colour (0xff5aa8ff) },
        pointerBtn { tr ("Seçim"), icons::pointer(), juce::Colour (0xff5aa8ff) },
        cutBtn { tr ("Kes"), icons::scissors(), juce::Colour (0xff5aa8ff) },
        play { tr ("Çal"), icons::play(), juce::Colour (0xff3fcf6a) },
        stop { tr ("Durdur"), icons::stop(), juce::Colour (0xffd8dde3) },
        record { tr ("Kayıt"), icons::record(), juce::Colour (0xffe8484a) },
        metro { "Metronom", icons::metronome(), juce::Colour (0xfff0a030) },
        cycleBtn { "Cycle", icons::cycle(), juce::Colour (0xfff0b030) },
        bypassAllBtn { tr ("Hepsini bypass"), icons::power(), juce::Colour (0xfff0a030) }; // lit = every insert bypassed
    Lcd time { engine };
    PerfPanel perf { engine, devices };
    juce::ProgressBar scanBar { library.progress }; // plug-in scan, shown only while it runs
    bool showTracks = true, showMixer = false;
    double mixerShare = 0.45;
    int ticks = 0;
    juce::RecentlyOpenedFilesList recent; // before the start page, which lists it
    Prefs prefs;
    SoundBrowser browserPanel { prefs };
    juce::String shownFolders { prefs.libraryFolders().joinIntoString ("|") };
    LibraryDrawer libraryDrawer { browserPanel }; // after browserPanel, which it shows
    juce::TextButton libraryBtn;
    IconButton micBtn { tr ("Sesli komut"), icons::mic(), juce::Colour (0xff4cd07d) };
    VoiceControl voice { prefs };
    std::vector<std::pair<Channel*, int>> lastTakes; // the regions of the last recording
    double lastRecordStart = -1.0;
    bool pttKey = false;
    juce::String voiceConfig() const
    {
        return juce::String ((int) prefs.voiceEnabled()) + "|" + prefs.voiceWake() + "|" + prefs.voiceMic() + "|" + juce::String ((int) prefs.voicePushToTalk())
             + "|" + prefs.voiceLanguage();
    }
    juce::String shownVoice { voiceConfig() };
    class StartPage startPage { recent, devices }; // "class": windows.h also has a GDI function named StartPage
    std::unique_ptr<SettingsWindow> settingsWindow;
    juce::TooltipWindow tooltips { this };
    juce::File projectFile;
    juce::String shownTitle;
    std::unique_ptr<juce::FileChooser> chooser;
    // instruments that were replaced: kept a few seconds (a window or callback may still point at them), then closed.
    // in protected mode closing one also ends its process
    struct Retired { juce::uint32 since; std::unique_ptr<Insert> insert; };
    std::vector<Retired> retired;

    void retire (std::unique_ptr<Insert> old)
    {
        if (old != nullptr) retired.push_back ({ juce::Time::getMillisecondCounter(), std::move (old) });
    }

    void closeRetired (bool all = false)
    {
        const auto now = juce::Time::getMillisecondCounter();
        for (size_t i = 0; i < retired.size();)
        {
            if (! all && now - retired[i].since < 3000) { ++i; continue; }
            auto old = std::move (retired[i].insert);
            retired.erase (retired.begin() + (std::ptrdiff_t) i);
            if (old->sandbox == nullptr && ! crash::guarded (tr ("Eski enstrüman kapatılıyor"), [&] { old->window.reset(); old->plugin.reset(); }))
                crash::abandon (old->plugin); // its own teardown crashed: leave what is left alone
        }
    }
    juce::Component::SafePointer<ToolWindow> exportWindow; // its job stops when it closes (see ~Mixer)
    bool exporting = false;
};
