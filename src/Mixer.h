#pragma once
#include "Inserts.h"
#include "Project.h"
#include "Timeline.h"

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
            menu.addItem ("Pre Fader", true, send.pre, [this] { send.pre = true; changed(); });
            menu.addItem ("Post Fader", true, ! send.pre, [this] { send.pre = false; changed(); });
            menu.addItem ("No Send", [this] { engine.route (send.target, nullptr); changed(); });
            menu.addSeparator();
        }
        addBusItems (menu, engine, channel, send.target, [this] (Channel* bus)
        {
            if (send.target == nullptr) send.gain = juce::Decibels::decibelsToGain (-12.0f);
            engine.route (send.target, bus);
            changed();
        });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
    }

    Engine& engine;
    Channel& channel;
    Send& send;
    std::function<void()> changed;
    Doc& doc;
};

class Strip : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    std::function<void()> onClearSolo, onChanged, onDelete;

    Strip (Channel& c, Engine& e, PluginLibrary& library, Doc& d)
        : channel (c), engine (e), master (&c == &e.master), track (! master && ! c.isBus), doc (d)
    {
        title.setText (c.name, juce::dontSendNotification);
        title.setJustificationType (juce::Justification::centred);
        title.setEditable (false, ! master); // double-click renames
        title.setColour (juce::Label::backgroundColourId, c.colour.withAlpha (0.3f));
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
        mono.setButtonText (c.mono ? "Mono" : "Stereo");
        mono.onClick = [this]
        {
            flag (channel.mono, mono.getToggleState());
            mono.setButtonText (channel.mono ? "Mono" : "Stereo");
        };
        invert.setButtonText (juce::String::fromUTF8 ("\xc3\x98"));
        invert.setTooltip ("Phase invert");
        invert.setClickingTogglesState (true);
        invert.setToggleState (c.invert, juce::dontSendNotification);
        invert.setColour (juce::TextButton::buttonOnColourId, theme::accent);
        invert.onClick = [this] { flag (channel.invert, invert.getToggleState()); };

        pan.setSliderStyle (juce::Slider::LinearHorizontal);
        pan.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        pan.setRange (-1.0, 1.0, 0.01);
        pan.setValue (c.pan, juce::dontSendNotification);
        pan.setDoubleClickReturnValue (true, 0.0);
        pan.setTitle (c.name + " pan");
        pan.onValueChange = [this] { channel.pan = (float) pan.getValue(); };
        trackUndo (pan, [ch = &c] (double v) { ch->pan = (float) v; }, &c.touchPan);

        fader.setSliderStyle (juce::Slider::LinearVertical);
        fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 20);
        fader.setRange (-60.0, 6.0, 0.1);
        fader.setSkewFactorFromMidPoint (-12.0);
        fader.setValue (juce::Decibels::gainToDecibels (c.gain.load(), -60.0f), juce::dontSendNotification);
        fader.setDoubleClickReturnValue (true, 0.0);
        fader.setTextValueSuffix (" dB");
        fader.setTitle (c.name + " level");
        fader.onValueChange = [this]
        {
            channel.gain = juce::Decibels::decibelsToGain ((float) fader.getValue(), -60.0f);
        };
        trackUndo (fader, [ch = &c] (double db) { ch->gain = juce::Decibels::decibelsToGain ((float) db, -60.0f); },
                   &c.touchGain);

        mute.setClickingTogglesState (true);
        solo.setClickingTogglesState (true);
        mute.setToggleState (c.mute, juce::dontSendNotification);
        solo.setToggleState (c.solo, juce::dontSendNotification);
        mute.setColour (juce::TextButton::buttonOnColourId, theme::mute);
        solo.setColour (juce::TextButton::buttonOnColourId, theme::solo);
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

        for (auto* comp : std::initializer_list<juce::Component*> { &title, &input, &output, &pan, &mute, &fader })
            addAndMakeVisible (comp);
        input.setVisible (! master);
        if (! master)
            for (auto* comp : std::initializer_list<juce::Component*> { &autoBtn, &solo, &mono, &invert })
                addAndMakeVisible (comp);
        if (track) addAndMakeVisible (arm);
        for (auto* b : std::initializer_list<juce::Button*> { &input, &output, &autoBtn, &arm, &mute, &solo, &mono, &invert })
            b->setWantsKeyboardFocus (false); // so Space and the other shortcuts stay with the window
        showAuto();
    }

    void clearSolo()
    {
        solo.setToggleState (false, juce::dontSendNotification);
        channel.solo = false;
    }

    void tick() // 30 Hz: instant attack, 30 dB/s fall, latched clip light
    {
        if (channel.autoMode != autoOff) // the engine moves the controls; a held control is the person's
        {
            if (! fader.isMouseButtonDown())
                fader.setValue (juce::Decibels::gainToDecibels (channel.gain.load(), -60.0f), juce::dontSendNotification);
            if (! pan.isMouseButtonDown())
                pan.setValue (channel.pan, juce::dontSendNotification);
        }

        for (int s = 0; s < 2; ++s)
        {
            const float db = juce::Decibels::gainToDecibels (channel.peak[s].exchange (0.0f), -60.0f);
            level[s] = juce::jmax (db, level[s] - 1.0f);
            clipped = clipped || db > 0.0f;
        }
        repaint (meter);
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
        else if (e.eventComponent == this && meter.contains (e.getPosition()))
            clipped = false;
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
        g.setColour (channel.colour);
        g.fillRoundedRectangle (8.0f, 4.0f, (float) getWidth() - 16.0f, 3.0f, 1.5f);

        g.setColour (theme::dim);
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText ("INSERTS", insertsLabel, juce::Justification::centred);
        if (! master)
            g.drawText ("SENDS", sendsLabel, juce::Justification::centred);

        g.setColour (theme::bg);
        g.fillRect (meter);

        auto y = [this] (float db)
        {
            const auto p = fader.valueToProportionOfLength (juce::jlimit (-60.0f, 6.0f, db));
            return meter.getBottom() - juce::roundToInt (p * meter.getHeight());
        };

        for (int s = 0; s < 2; ++s)
        {
            const int x = meter.getX() + 1 + s * 7;
            auto band = [&] (float from, float to, juce::Colour colour)
            {
                if (level[s] <= from) return;
                g.setColour (colour);
                g.fillRect (juce::Rectangle<int>::leftTopRightBottom (x, y (juce::jmin (level[s], to)), x + 5, y (from)));
            };
            band (-60.0f, -12.0f, juce::Colours::limegreen);
            band (-12.0f,  -3.0f, juce::Colours::yellow);
            band ( -3.0f,   6.0f, juce::Colours::orangered);
        }

        if (clipped)
        {
            g.setColour (juce::Colours::red);
            g.fillRect (meter.withHeight (5));
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        title.setBounds (r.removeFromTop (30).withTrimmedTop (4));

        auto row = [&r] { return r.removeFromTop (20).reduced (0, 1); };
        input.setBounds (row());
        output.setBounds (row());
        autoBtn.setBounds (row()); // the master keeps the space so faders line up
        insertsLabel = r.removeFromTop (16);
        for (auto* v : slots) v->setBounds (row());
        sendsLabel = r.removeFromTop (16);
        for (int i = 0; i < Channel::numSends; ++i)
        {
            const auto area = row(); // the master keeps the space so faders line up
            if (i < sends.size()) sends[i]->setBounds (area);
        }

        auto format = row();
        invert.setBounds (format.removeFromRight (24));
        mono.setBounds (format.withTrimmedRight (2));

        pan.setBounds (r.removeFromTop (28));
        auto ms = r.removeFromTop (26).reduced (0, 2);
        if (track)
        {
            const int third = ms.getWidth() / 3;
            arm.setBounds (ms.removeFromLeft (third).reduced (2, 0));
            mute.setBounds (ms.removeFromLeft (third).reduced (2, 0));
            solo.setBounds (ms.reduced (2, 0));
        }
        else
        {
            mute.setBounds (master ? ms : ms.removeFromLeft (ms.getWidth() / 2).reduced (2, 0));
            solo.setBounds (ms.reduced (2, 0));
        }

        r.removeFromTop (4);
        meter = r.removeFromLeft (14).withTrimmedBottom (22);
        fader.setBounds (r);
    }

private:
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
                      [this] { engine.route (channel.output, nullptr); onChanged(); });
        addBusItems (menu, engine, channel, channel.output,
                     [this] (Channel* bus) { engine.route (channel.output, bus); onChanged(); });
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
    const bool master, track;
    Doc& doc;
    juce::Label title;
    juce::TextButton input, output, mono, invert, mute { "M" }, solo { "S" }, arm { "R" }, autoBtn { "Off" };
    juce::OwnedArray<SlotView> slots;
    juce::OwnedArray<SendView> sends;
    juce::Slider pan, fader;
    juce::Rectangle<int> insertsLabel, sendsLabel, meter;
    float level[2] { -60.0f, -60.0f };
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

        const auto total = (juce::int64) std::ceil ((engine.lengthSeconds() + tail) * rate);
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
        time.setFont (juce::Font (juce::FontOptions (18.0f)));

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
        setTool (Timeline::pointer);

        for (auto* c : std::initializer_list<juce::Component*> { &tracksBtn, &mixerBtn, &play, &stop, &record, &time, &audio,
                                                                  &addTrack, &addBus, &metro, &tempo, &timeSig, &snapBox,
                                                                  &pointerBtn, &cutBtn, &zoom })
        {
            c->setWantsKeyboardFocus (false); // so Space and the other shortcuts stay with the window
            addAndMakeVisible (c);
        }
        addChildComponent (timeline);

        library.load();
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

    void paint (juce::Graphics& g) override { g.fillAll (theme::bg); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        auto bar = r.removeFromTop (38).withTrimmedBottom (6);
        tracksBtn.setBounds (bar.removeFromLeft (64));
        mixerBtn.setBounds (bar.removeFromLeft (64).withTrimmedLeft (2));
        addTrack.setBounds (bar.removeFromLeft (80).withTrimmedLeft (8));
        addBus.setBounds (bar.removeFromLeft (64).withTrimmedLeft (4));
        audio.setBounds (bar.removeFromRight (90));
        auto centre = getLocalBounds().withSizeKeepingCentre (340, 0).withY (bar.getY()).withHeight (bar.getHeight());
        play.setBounds (centre.removeFromLeft (50).reduced (2, 0));
        stop.setBounds (centre.removeFromLeft (50).reduced (2, 0));
        record.setBounds (centre.removeFromLeft (50).reduced (2, 0));
        time.setBounds (centre);

        auto tools = r.removeFromTop (30).withTrimmedBottom (4);
        metro.setBounds (tools.removeFromLeft (64));
        tempo.setBounds (tools.removeFromLeft (112).reduced (4, 0));
        timeSig.setBounds (tools.removeFromLeft (68).reduced (2, 0));
        snapBox.setBounds (tools.removeFromLeft (112).reduced (2, 0));
        pointerBtn.setBounds (tools.removeFromLeft (62).reduced (2, 0));
        cutBtn.setBounds (tools.removeFromLeft (50).reduced (2, 0));
        zoom.setBounds (tools.removeFromRight (180));

        timeline.setBounds (r);
        if (strips.isEmpty()) return;
        strips.getLast()->setBounds (r.removeFromRight (100).withTrimmedBottom (10).reduced (2, 0));
        viewport.setBounds (r.withTrimmedRight (8));

        const int w = 98, height = viewport.getHeight() - 10;
        content.setSize (w * (strips.size() - 1), height);
        for (int i = 0; i < strips.size() - 1; ++i)
            strips[i]->setBounds (i * w, 0, w - 4, height);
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

        const auto* device = devices.getCurrentAudioDevice();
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
        const auto* device = devices.getCurrentAudioDevice();
        const double lag = device != nullptr ? (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples())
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
        auto* selector = new juce::AudioDeviceSelectorComponent (devices, 0, 2, 2, 2, false, false, true, false);
        selector->setSize (500, 400);

        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (selector);
        o.dialogTitle = "Audio";
        o.dialogBackgroundColour = theme::panel;
        o.resizable = false;
        dialog = o.launchAsync();
    }

    void timerCallback() override
    {
        for (auto* s : strips) s->tick();
        timeline.tick();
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
    static constexpr int numSigs = 15;
    static constexpr int sigs[numSigs][2] { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 }, { 3, 8 }, { 5, 8 },
                                            { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 }, { 2, 2 }, { 3, 2 }, { 4, 2 } };

    PluginLibrary library;              // before engine: the plugin format outlives its instances
    Engine engine;                      // before devices and strips: destroyed after them
    Doc doc;                            // holds plug-ins for undo: destroyed before the library
    juce::AudioDeviceManager devices;
    juce::Component content;            // before viewport and strips: destroyed after them
    juce::Viewport viewport;
    Timeline timeline { engine, doc };  // after engine and doc, which its views point to
    juce::OwnedArray<Strip> strips;
    juce::TextButton play { "Play" }, stop { "Stop" }, record { "Rec" }, audio { "Audio..." },
        addTrack { "+ Kanal" }, addBus { "+ Bus" }, tracksBtn { "Tracks" }, mixerBtn { "Mixer" },
        metro { "Metro" }, pointerBtn { "Select" }, cutBtn { "Cut" };
    juce::Slider tempo, zoom;
    juce::ComboBox timeSig, snapBox;
    juce::Label time;
    bool tracksView = true;
    juce::Component::SafePointer<juce::DialogWindow> dialog;
    juce::TooltipWindow tooltips { this };
    juce::File projectFile;
    juce::RecentlyOpenedFilesList recent;
    juce::String shownTitle;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<Bounce> bounce;     // last: stops its thread before anything it uses goes away
};
