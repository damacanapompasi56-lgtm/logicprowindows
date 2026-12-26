#pragma once
#include <set>
#include "Doc.h"
#include "RevDialog.h"
#include "EventFx.h"
#include "Shortcuts.h"
#include "ChannelPreset.h"
#include "RegionDialogs.h"
#include "GateDialog.h"
#include "AnalysisDialog.h"
#include "Melodyne.h"
#include "StepSeq.h"

// what the Tracks area and the mixer ask the main window to do with channels (add, remove, copy, presets)
struct ChannelActions
{
    std::function<void (ChannelKind, Channel*)> add; // kind, after this channel (nullptr = at the end)
    std::function<void (Channel*)> addDrums;          // an instrument channel with the Drum Rack and a one-bar pattern
    std::function<void (Channel&, juce::Component&)> chooseInstrument; // the instrument list for an instrument channel
    std::function<void (Channel&)> showInstrument;    // the instrument's own window
    std::function<void (Channel&)> remove, duplicate, changed, savePreset;
    std::function<void (Channel&, juce::PopupMenu&)> presetItems; // "Preset Yükle" entries
};

// the four "add channel" entries used by every empty-area menu
inline void addChannelItems (juce::PopupMenu& m, ChannelActions& a, Channel* after)
{
    if (! a.add) return;
    // the drum channel first and marked: it is the quickest way to a beat (Drum Rack + step sequencer)
    if (a.addDrums)
    {
        juce::PopupMenu::Item drums (tr ("Davul kanalı ekle (Beat: Drum Rack + step sequencer)"));
        drums.action = [&a, after] { a.addDrums (after); };
        drums.colour = juce::Colour (0xfff0a030);
        m.addItem (std::move (drums));
        m.addSeparator();
    }
    m.addItem (tr ("Audio kanalı ekle"), [&a, after] { a.add (ChannelKind::audio, after); });
    m.addItem (tr ("Instrument kanalı ekle"), [&a, after] { a.add (ChannelKind::instrument, after); });
    m.addItem (tr ("Aux (FX) kanalı ekle"), [&a, after] { a.add (ChannelKind::aux, after); });
    m.addItem (tr ("Bus kanalı ekle"), [&a, after] { a.add (ChannelKind::bus, after); });
}

// the right-click menu of a channel (track header or mixer strip)
inline void showChannelMenu (Channel& c, ChannelActions& a, std::function<void()> rename, juce::Component& target)
{
    juce::PopupMenu m, presets;
    m.addItem (tr ("Yeniden adlandır"), rename);
    if (c.kind == ChannelKind::instrument)
    {
        if (a.chooseInstrument)
            m.addItem (tr ("Enstrüman seç…"), [&c, &a, t = juce::Component::SafePointer<juce::Component> (&target)]
                       { if (t != nullptr) a.chooseInstrument (c, *t); });
        if (a.showInstrument) m.addItem (tr ("Enstrüman penceresi"), c.instrument != nullptr, false, [&c, &a] { a.showInstrument (c); });
        juce::PopupMenu chans;
        for (int i = 1; i <= 16; ++i)
            chans.addItem (juce::String (i), true, c.midiChannel == i, [&c, &a, i] { c.midiChannel = i; if (a.changed) a.changed (c); });
        m.addSubMenu (tr ("MIDI kanalı"), chans);
    }
    m.addItem (tr ("Renk…"), [&c, &a, t = juce::Component::SafePointer<juce::Component> (&target)]
    {
        if (t != nullptr)
            showColourPalette (*t, c.colour, [&c, &a] (juce::Colour col) { c.colour = col; if (a.changed) a.changed (c); });
    });
    m.addSeparator();
    if (a.duplicate) m.addItem (tr ("Çoğalt"), [&a, &c] { a.duplicate (c); });
    if (a.remove) m.addItem (tr ("Kanalı sil"), [&a, &c] { a.remove (c); });
    m.addSeparator();
    if (a.savePreset) m.addItem (tr ("Preset kaydet…"), [&a, &c] { a.savePreset (c); });
    if (a.presetItems) { a.presetItems (c, presets); m.addSubMenu (tr ("Preset yükle"), presets); }
    m.addSeparator();
    juce::PopupMenu add;
    addChannelItems (add, a, &c);
    m.addSubMenu (tr ("Kanal ekle"), add);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

// the Tracks area: one row per track with its regions, an optional automation lane under each row.
// regions: click = select (Shift adds, drag on empty space = box), drag = move, Alt-drag = copy, right-click = region menu.
// Cut tool: press, drag to the spot (Shift = fine, Alt flips snap), release to cut. holding Ctrl (settable) gives the
// Cut tool for as long as it is held. keys: see Shortcuts.h. all region editing lives in RegionOps.h.
// view: no scroll bars. wheel = scroll, Shift+wheel = sideways, Ctrl+wheel = zoom, Alt+wheel = track height, middle-drag =
// pan; in the ruler: click = playhead, drag up/down = zoom, sideways = scroll.
// lane: click = add a point, drag = move it, right-click = delete it, Shift-drag = draw a curve
class Timeline : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    enum Tool { pointer, scissors };
    std::function<void (double)> onZoom; // pixels per second changed from inside (Ctrl+wheel)
    std::function<void (double)> onTempo; // "BPM ve Key Bul" > Projeye uygula
    std::function<void()> onCycle;        // the Cycle changed (transport button)
    Channel* focusedChannel() const { return focus; } // the track voice commands ("kanalı sustur") act on
    std::function<void (int)> onSnap;    // the region menu picked a grid: 1 = Off ... 6 = 1/32
    std::function<void (Tool)> onToolShown; // the tool in use changed (also while Ctrl is held), for the toolbar

    PluginLibrary* library = nullptr; // VST3 list for the Reverse Reverb window; set by the owner
    ChannelActions* actions = nullptr; // set by the owner
    const Shortcuts* shortcuts = nullptr; // which modifier holds the Cut tool; set by the owner

    Timeline (Engine& e, Doc& d) : engine (e), doc (d)
    {
        addAndMakeVisible (headers);
        setWantsKeyboardFocus (false);
    }

    double getZoom() const { return pps; }

    void setZoom (double v)
    {
        pps = juce::jlimit (4.0, 1200.0, v);
        updateScroll();
        repaint();
        if (onZoom) onZoom (pps);
    }

    void setSnap (int division) { snapDiv = division; } // 0 off, -1 bar, else 1/division note
    int getSnap() const { return snapDiv; }

    void setTool (Tool t)
    {
        tool = t;
        showTool();
    }

    Tool getTool() const { return tool; }

    // the tool in effect: the chosen one, or Cut while the temporary modifier is held
    Tool activeTool() const
    {
        if (tool == pointer && shortcuts != nullptr && shortcuts->tempCutHeld (juce::ModifierKeys::currentModifiers))
            return scissors;
        return tool;
    }

    void modifierKeysChanged (const juce::ModifierKeys&) override { showTool(); }

    // drop the views before the channels they point to go away
    void clear()
    {
        midiEditor.reset();
        drag = {};
        rows.clear();
        picked.clear();
        focus = nullptr;
    }

    void rebuild()
    {
        // the same tracks in the same order (a plug-in came or went, a name changed): keep the rows and headers
        bool same = rows.size() == (int) engine.tracks.size();
        for (int i = 0; same && i < rows.size(); ++i)
            same = rows[i]->ch == engine.tracks[(size_t) i].get();
        if (same)
        {
            for (auto* r : rows) { r->clips = engine.getClips (*r->ch); r->header->sync(); }
            layoutRows();
            reloadPoints();
            repaint();
            return;
        }

        struct View { bool open; LaneKey lane; juce::String name; };
        std::map<Channel*, View> old;
        for (auto* r : rows) old.emplace (r->ch, View { r->open, r->lane, r->laneName });

        drag = {};
        rows.clear();

        for (auto& c : engine.tracks)
        {
            auto* r = rows.add (new Row());
            r->ch = c.get();
            r->clips = engine.getClips (*r->ch);

            const auto it = old.find (r->ch);
            if (it != old.end())
            {
                r->open = it->second.open;
                r->lane = it->second.lane;
                r->laneName = it->second.name;
            }

            r->header = std::make_unique<Header> (*this, *r->ch);
            headers.addAndMakeVisible (r->header.get());
        }

        prune();
        if (rowFor (focus) == nullptr) focus = rows.isEmpty() ? nullptr : rows[0]->ch;

        layoutRows();
        reloadPoints();
        for (auto* row : rows) row->header->sync();
        repaint();
    }

    void reloadClips()
    {
        for (auto* r : rows) r->clips = engine.getClips (*r->ch);
        updateScroll();
        repaint();
    }

    void tick()
    {
        if (engine.autoChanged.exchange (false)) // a lane is being written
        {
            doc.touch();
            reloadPoints();
            repaint();
        }

        const double pos = engine.position;
        const int px = xOf (pos);
        if (engine.playing && drag.kind == Drag::none && (px > headW + areaW() - 24 || px < headW))
        {
            viewStart = juce::jmax (0.0, pos - 0.5);
            updateScroll();
            repaint();
            return;
        }

        if (px != lastPlayX)
        {
            repaint (lastPlayX - 6, 0, 13, getHeight());
            repaint (px - 6, 0, 13, getHeight());
            lastPlayX = px;
        }
    }

    bool handleKey (const juce::KeyPress& k);

    // for screenshots and manual checks: a generated region on the first track, selected, plus an optional dialog
    void demo (const juce::String& what)
    {
        if (rows.isEmpty()) return;
        auto src = std::make_shared<Source>();
        src->rate = 44100.0;
        src->name = "Demo";
        src->audio.setSize (2, 44100 * 6);
        src->audio.clear();
        juce::Random rnd (3);
        for (double at : { 0.3, 1.4, 1.9, 3.6, 4.4 })
            for (int i = 0; i < 22050; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    src->audio.setSample (ch, (int) (at * 44100) + i, (rnd.nextFloat() - 0.5f) * 0.8f * std::exp (-i / 9000.0f));
        auto c = engine.makeClip (src, 1.0);
        c.fadeIn = 0.4;
        c.fadeOut = 0.8;
        c.speedOut = what.contains ("tape");
        c.gainDb = -3.0f;
        engine.setClips (*rows[0]->ch, { c });
        reloadClips();
        picked = { c.id };
        hover = c.id;
        if (what.contains ("silence")) silenceDialog();
        if (what.contains ("transpose")) transposeDialog();
        if (what.contains ("gate")) gateDialog();
        if (what.contains ("analyse")) analyseDialog (c);
        if (what.contains ("reverse")) openReverse (c);
        if (what.contains ("eventfx")) openEventFx (c.id);
        if (what.contains ("steps") || what.contains ("piano"))
            for (auto* r : rows)
                if (r->ch->kind == ChannelKind::instrument && library != nullptr)
                {
                    juce::String error;
                    if (what.contains ("steps"))
                        if (auto rack = engine.makeInsert (library->format, DrumRack::describe(), error)) engine.setInstrument (*r->ch, std::move (rack));
                    newMidiRegion (*r, 0.0, false);
                    auto list = engine.getClips (*r->ch);
                    auto notes = std::make_shared<MidiData>();
                    for (int s = 0; s < 16; s += what.contains ("steps") ? 4 : 1)
                        notes->notes.push_back ({ s * 0.25, 0.25, what.contains ("steps") ? 36 : 60 + (s * 5) % 12, 0.5f + 0.03f * (float) s });
                    if (what.contains ("steps")) for (int s = 2; s < 16; s += 2) notes->notes.push_back ({ s * 0.25, 0.25, 39, 0.7f });
                    notes->sort();
                    list.back().midi = notes;
                    engine.setClips (*r->ch, list);
                    reloadClips();
                    openMidiEditor (list.back().id);
                    break;
                }
        repaint();
    }
    bool command (int id); // a region command from Shortcuts (split, join, ...); false if it does not apply here

    // asks for audio files and puts them on the selected track at the playhead
    void importDialog() { importAt (engine.position); }

    void resized() override
    {
        headers.setBounds (0, rulerH, headW, getHeight() - rulerH);
        updateScroll();
        placeHeaders();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        const auto cb = g.getClipBounds();

        // ruler: a slightly raised strip with bar numbers
        g.setGradientFill (juce::ColourGradient (theme::panel.brighter (0.06f), 0.0f, 0.0f, theme::panel.darker (0.08f), 0.0f,
                                                 (float) rulerH, false));
        g.fillRect (0, 0, getWidth(), rulerH);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillRect (0, rulerH - 1, getWidth(), 1);
        {
            juce::Graphics::ScopedSaveState ss (g);
            if (g.reduceClipRegion (headW, 0, areaW(), rulerH))
            {
                g.setFont (Fonts::regular (11.0f));
                drawGrid (g, juce::Rectangle<int> (headW, 0, areaW(), rulerH).getIntersection (cb), true);
                if (engine.cycleValid()) // Cycle: a band at the top of the ruler, amber when on
                {
                    const int x1 = xOf (engine.cycleStart), x2 = xOf (engine.cycleEnd);
                    const auto band = juce::Rectangle<float> ((float) x1, 1.0f, (float) (x2 - x1), (float) cycleBandH - 1.0f);
                    g.setColour (engine.cycle ? juce::Colour (0xfff0b030).withAlpha (0.85f) : theme::dim.withAlpha (0.35f));
                    g.fillRoundedRectangle (band, 3.0f);
                    if (engine.cycle)
                    {
                        g.setColour (juce::Colour (0x18f0b030));
                        g.fillRect (x1, rulerH, x2 - x1, areaH());
                    }
                }
                for (auto& m : engine.markers) // markers: a flag in the ruler
                {
                    const int x = xOf (m.t);
                    if (x < headW - 60 || x > getWidth()) continue;
                    g.setColour (theme::accent.withAlpha (0.9f));
                    g.fillRect (x, rulerH - 12, 1, 12);
                    g.setFont (Fonts::medium (10.0f));
                    const int w = juce::jmin (120, (int) Fonts::tabularWidth (m.name, Fonts::medium (10.0f)) + 10);
                    g.fillRoundedRectangle ((float) x, (float) rulerH - 12.0f, (float) w, 11.0f, 2.0f);
                    g.setColour (juce::Colour (0xff101317));
                    g.drawText (m.name, x + 4, rulerH - 12, w - 6, 11, juce::Justification::centredLeft, true);
                }
            }
        }
        if (zoomDrag) // the ruler is a zoom handle while dragging up/down
        {
            g.setColour (theme::accent.withAlpha (0.12f));
            g.fillRect (headW, 0, areaW(), rulerH - 1);
        }
        {
            juce::Graphics::ScopedSaveState ss (g);
            if (g.reduceClipRegion (headW, rulerH, areaW(), areaH()))
                paintTracks (g);
        }

        if (rows.isEmpty())
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (14.0f));
            g.drawText (tr ("Proje boş. Kanal eklemek için buraya sağ tıklayın."),
                        juce::Rectangle<int> (headW, rulerH, areaW(), juce::jmin (areaH(), 200)), juce::Justification::centred);
        }

        const int px = xOf (engine.position);
        if (px >= headW && px < headW + areaW())
        {
            g.setColour (juce::Colour (0xffff5a4d));
            g.fillRect (px, 0, 1, rulerH + areaH());
            juce::Path tri;
            tri.addTriangle ((float) px - 5.0f, 1.0f, (float) px + 6.0f, 1.0f, (float) px, 11.0f);
            g.fillPath (tri);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override; // on a Reverse Reverb region: its settings again
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const float dy = w.deltaY != 0.0f ? w.deltaY : w.deltaX;
        if (e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            const double t = tOf (e.x);
            setZoom (pps * (dy > 0.0f ? 1.2 : 1.0 / 1.2));
            viewStart = juce::jmax (0.0, t - (e.x - headW) / pps);
        }
        else if (e.mods.isAltDown()) // all tracks taller or shorter
        {
            const double k = dy > 0.0f ? 1.15 : 1.0 / 1.15;
            for (auto* r : rows) r->ch->height = juce::jlimit (minTrackH, maxTrackH, (int) std::lround (r->ch->height * k));
            layoutRows();
            doc.touch();
        }
        else if (e.mods.isShiftDown() || w.deltaX != 0.0f)
            viewStart = juce::jmax (0.0, viewStart - (double) (w.deltaX != 0.0f ? -w.deltaX : w.deltaY) * 256.0 / pps);
        else
            scrollY -= (int) (w.deltaY * 256.0f);

        updateScroll();
        placeHeaders();
        repaint();
    }

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return files.size() > 0 && juce::File (files[0]).hasFileExtension ("wav;mp3;flac;aif;aiff");
    }

    // samples dragged from the browser panel
    bool isInterestedInDragSource (const SourceDetails& d) override { return ! dragFiles (d.description).isEmpty(); }
    void itemDropped (const SourceDetails& d) override { filesDropped (dragFiles (d.description), d.localPosition.x, d.localPosition.y); }

    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        auto* r = rowAtY (y);
        if (r == nullptr && actions != nullptr && actions->add) // dropped below the tracks: a new audio track for it
        {
            actions->add (ChannelKind::audio, nullptr);
            r = rows.isEmpty() ? nullptr : rows.getLast();
        }
        if (r == nullptr) return;

        double t = juce::jmax (0.0, snap (tOf (x)));
        for (auto& f : files)
        {
            const double len = importClip (engine, doc, *r->ch, juce::File (f), t);
            if (len > 0.0) t += len;
        }
        focus = r->ch;
        reloadClips();
    }

private:
    static constexpr int headW = 210, rulerH = 28, laneH = 84, minTrackH = 36, maxTrackH = 320;

    struct Row;

    // name (double-click to rename), colour bar (click: palette), M S R, automation lane and mode; the bottom edge
    // drags the track height; right-click: the channel menu
    struct Header : juce::Component, private juce::Timer
    {
        Header (Timeline& t, Channel& c) : owner (t), ch (c), autoBtn (t.engine, t.doc, c)
        {
            name.setText (c.name, juce::dontSendNotification);
            name.setFont (Fonts::regular (12.5f));
            name.setColour (juce::Label::textColourId, theme::text);
            name.setColour (juce::TextEditor::highlightColourId, theme::accent.withAlpha (0.4f));
            name.setEditable (false, true, false); // double-click renames
            name.addMouseListener (this, false);
            name.onTextChange = [this]
            {
                const auto n = name.getText().trim();
                if (n.isNotEmpty() && n != ch.name)
                {
                    ch.name = n;
                    if (owner.actions != nullptr && owner.actions->changed) owner.actions->changed (ch);
                }
                name.setText (ch.name, juce::dontSendNotification);
            };
            addAndMakeVisible (name);

            arm.setColour (juce::TextButton::buttonOnColourId, theme::rec);
            mute.setColour (juce::TextButton::buttonOnColourId, theme::mute);
            solo.setColour (juce::TextButton::buttonOnColourId, theme::solo);
            show.setColour (juce::TextButton::buttonOnColourId, theme::accent);
            for (auto* b : { &mute, &solo }) b->setColour (juce::TextButton::textColourOnId, juce::Colour (0xff15181c));
            arm.setTooltip (tr ("Kayda hazırla"));
            mute.setTooltip (tr ("Sessiz"));
            solo.setTooltip ("Solo");
            show.setTooltip (tr ("Otomasyon şeridini göster"));
            lane.setTooltip (tr ("Otomasyon şeridi: volume, pan ya da bir plug-in parametresi"));

            for (auto* b : { &arm, &mute, &solo, &show })
                b->setClickingTogglesState (true);
            for (auto* b : { &arm, &mute, &solo, &show, &lane })
            {
                b->setWantsKeyboardFocus (false);
                addAndMakeVisible (b);
            }
            addAndMakeVisible (autoBtn);
            autoBtn.onChange = [this] { sync(); };

            arm.onClick = [this] { ch.armed = arm.getToggleState(); };
            mute.onClick = [this] { owner.doc.flag (ch.mute, mute.getToggleState()); };
            solo.onClick = [this] { owner.doc.flag (ch.solo, solo.getToggleState()); };
            show.onClick = [this] { owner.setOpen (ch, show.getToggleState()); };
            lane.onClick = [this] { owner.pickLane (ch, lane); };
            startTimerHz (5);
        }

        void sync()
        {
            name.setText (ch.name, juce::dontSendNotification);
            arm.setToggleState (ch.armed, juce::dontSendNotification);
            mute.setToggleState (ch.mute, juce::dontSendNotification);
            solo.setToggleState (ch.solo, juce::dontSendNotification);
            if (auto* r = owner.rowFor (&ch))
            {
                lane.setButtonText (r->laneName);
                show.setToggleState (r->open, juce::dontSendNotification);
            }
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const bool focused = owner.focus == &ch;
            const auto b = getLocalBounds();
            const int h = ch.height;
            auto bg = focused ? juce::Colour (0xff2c323a) : theme::panel;
            g.setGradientFill (juce::ColourGradient (bg.brighter (0.04f), 0.0f, 0.0f, bg.darker (0.06f), 0.0f, (float) h, false));
            g.fillRect (b.withHeight (h));
            if (b.getHeight() > h)
            {
                g.setColour (theme::bg.brighter (0.03f));
                g.fillRect (b.withTrimmedTop (h));
            }
            g.setColour (juce::Colour (0xff0b0d10));
            g.fillRect (0, h - 1, b.getWidth(), 1);
            g.fillRect (b.getWidth() - 1, 0, 1, b.getHeight());
            g.setColour (juce::Colours::white.withAlpha (0.04f));
            g.fillRect (0, 0, b.getWidth(), 1);

            // colour bar (click: palette) and the track number
            const auto bar = colourBar().toFloat();
            g.setColour (ch.colour);
            g.fillRoundedRectangle (bar, 2.0f);
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (10.0f));
            const int number = owner.rows.indexOf (owner.rowFor (&ch)) + 1;
            g.drawText (juce::String (number), 12, 6, 18, 14, juce::Justification::centredLeft);
            if (ch.kind == ChannelKind::instrument)
            {
                g.setColour (kindColour (ChannelKind::instrument).withAlpha (0.8f));
                g.setFont (Fonts::semibold (8.0f));
                g.drawText ("INST", 10, 22, 26, 10, juce::Justification::centredLeft);
            }
        }

        juce::Rectangle<int> colourBar() const { return { 3, 3, 5, juce::jmax (8, ch.height - 6) }; }

        void resized() override
        {
            auto r = getLocalBounds().withHeight (ch.height).reduced (6, 5).withTrimmedLeft (26);
            auto top = r.removeFromTop (22);
            show.setBounds (top.removeFromRight (22).reduced (1, 0));
            solo.setBounds (top.removeFromRight (22).reduced (1, 0));
            mute.setBounds (top.removeFromRight (22).reduced (1, 0));
            const bool track = ch.kind == ChannelKind::audio || ch.kind == ChannelKind::instrument;
            arm.setVisible (track);
            if (track) arm.setBounds (top.removeFromRight (22).reduced (1, 0));
            name.setBounds (top.withTrimmedRight (4));

            const bool roomy = ch.height >= 58;
            autoBtn.setVisible (roomy);
            lane.setVisible (roomy);
            if (roomy)
            {
                r.removeFromTop (5);
                auto row = r.removeFromTop (20);
                autoBtn.setBounds (row.removeFromLeft (64));
                row.removeFromLeft (4);
                lane.setBounds (row.reduced (0, 1));
            }
        }

        bool onResizeEdge (int y) const { return y >= ch.height - 5 && y <= ch.height + 1; }

        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (e.eventComponent == this && onResizeEdge (e.y) ? juce::MouseCursor::UpDownResizeCursor
                                                                           : juce::MouseCursor::NormalCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            owner.focus = &ch;
            if (ch.kind == ChannelKind::instrument) owner.engine.liveTarget = &ch; // the keyboard plays the selected track
            for (auto* r : owner.rows) r->header->repaint();
            resizing = e.eventComponent == this && onResizeEdge (e.y);
            startHeight = ch.height;
            if (e.mods.isPopupMenu())
            {
                juce::Component::SafePointer<Header> safe (this);
                if (owner.actions != nullptr)
                    showChannelMenu (ch, *owner.actions, [safe] { if (safe != nullptr) safe->name.showEditor(); }, *this);
                return;
            }
            if (e.eventComponent == this && colourBar().expanded (2).contains (e.getPosition()))
            {
                auto* a = owner.actions;
                showColourPalette (*this, ch.colour, [a, c = &ch] (juce::Colour col)
                {
                    c->colour = col;
                    if (a != nullptr && a->changed) a->changed (*c);
                });
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! resizing) return;
            ch.height = juce::jlimit (minTrackH, maxTrackH, startHeight + e.getDistanceFromDragStartY());
            owner.layoutRows();
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (resizing && ch.height != startHeight) owner.doc.touch();
            resizing = false;
        }

        void timerCallback() override // mute, solo, arm can change in the mixer
        {
            if (mute.getToggleState() != ch.mute.load() || solo.getToggleState() != ch.solo.load()
                || arm.getToggleState() != ch.armed.load() || name.getText() != ch.name)
                if (! name.isBeingEdited()) sync();
        }

        Timeline& owner;
        Channel& ch;
        juce::Label name;
        juce::TextButton arm { "R" }, mute { "M" }, solo { "S" }, show { "A" }, lane { "Volume" };
        AutoButton autoBtn;
        bool resizing = false;
        int startHeight = 76;
    };

    struct Row
    {
        Channel* ch = nullptr;
        std::unique_ptr<Header> header;
        std::vector<Clip> clips;
        std::vector<AutoPoint> pts; // of the lane that is shown, while open
        bool open = false;
        LaneKey lane;
        juce::String laneName { "Volume" };
        int y = 0, h = 0; // in the scrolled content
    };

    struct Drag
    {
        enum Kind { none, ruler, cycleSet, zoom, pan, clip, cutting, boxing, point, gain, fadeIn, fadeOut, trimStart, trimEnd } kind = none;
        Row *from = nullptr, *to = nullptr;
        int id = 0, downX = 0, downY = 0, index = -1;
        double grab = 0.0, start = 0.0, lastT = 0.0; // start: where the dragged region or the cut line is
        double startPps = 80.0, startView = 0.0, anchorT = 0.0;
        int startScroll = 0;
        bool copy = false, moved = false, freehand = false;
        std::set<int> kept;                          // boxing: what was selected before the box
        juce::Rectangle<int> box;
        Clip before;                                 // handle drags: the region as it was
        std::vector<Clip> others;                    // gain / fade drags: the other selected regions as they were
    };

    // --- geometry ---

    int areaW() const { return getWidth() - headW; }
    int areaH() const { return getHeight() - rulerH; }
public:
    static constexpr int cycleBandH = 9; // the top of the ruler: Cycle band (drag = set, click = on/off)
    void toggleCycle()
    {
        if (! engine.cycleValid()) setCycleToSelection();
        else engine.cycle = ! engine.cycle;
        if (onCycle) onCycle();
        repaint();
    }
    // the time span of the selected regions (Export > Seçili region'lar)
    bool selectionSpan (double& a, double& b) const
    {
        a = 1.0e9; b = 0.0;
        for (auto* r : rows)
            for (auto& c : r->clips)
                if (picked.count (c.id) > 0) { a = juce::jmin (a, c.start); b = juce::jmax (b, c.end()); }
        return b > a;
    }
    void setCycleToSelection()
    {
        double a = 1.0e9, b = 0.0;
        for (auto* r : rows)
            for (auto& c : r->clips)
                if (picked.count (c.id) > 0) { a = juce::jmin (a, c.start); b = juce::jmax (b, c.end()); }
        if (b <= a) // nothing selected: the bar under the playhead … four bars on
        {
            const double bar = 60.0 / engine.bpm.load() * engine.beats.load() * 4.0 / engine.unit.load();
            a = std::floor (engine.position.load() / bar) * bar;
            b = a + 4.0 * bar;
        }
        engine.cycleStart = a;
        engine.cycleEnd = b;
        engine.cycle = true;
        if (onCycle) onCycle();
        repaint();
    }
private:
    int xOf (double t) const { return headW + (int) std::lround ((t - viewStart) * pps); }
    double tOf (int x) const { return viewStart + (double) (x - headW) / pps; }
    int rowTop (const Row& r) const { return rulerH + r.y - scrollY; }
    int laneTop (const Row& r) const { return rowTop (r) + r.ch->height; }

    juce::Rectangle<int> clipRect (const Row& r, const Clip& c) const
    {
        return { xOf (c.start), rowTop (r) + 2, juce::jmax (2, (int) std::lround (c.total() * pps)), r.ch->height - 5 };
    }

    void showTool()
    {
        const auto t = activeTool();
        setMouseCursor (t == scissors ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
        if (t != shownTool) { shownTool = t; if (onToolShown) onToolShown (t); }
    }

    double snapStep() const
    {
        if (snapDiv == 0) return 0.0;
        if (snapDiv < 0) return engine.beatSeconds() * engine.beats.load();
        return 60.0 / engine.bpm * 4.0 / snapDiv;
    }

    double snap (double t) const { return snapped (t, juce::ModifierKeys()); }

    Row* rowFor (Channel* c)
    {
        for (auto* r : rows)
            if (r->ch == c) return r;
        return nullptr;
    }

    Row* rowAtY (int y)
    {
        for (auto* r : rows)
        {
            const int top = rowTop (*r);
            if (y >= top && y < top + r->h) return r;
        }
        return nullptr;
    }

    Clip* clipById (int id) // the region shown with this id, or nullptr
    {
        for (auto* r : rows)
            for (auto& c : r->clips)
                if (c.id == id) return &c;
        return nullptr;
    }

    bool find (int id, Row*& row, size_t& index)
    {
        for (auto* r : rows)
            for (size_t i = 0; i < r->clips.size(); ++i)
                if (r->clips[i].id == id)
                {
                    row = r;
                    index = i;
                    return true;
                }
        return false;
    }

    const Clip* clipAt (const Row& r, int x) const
    {
        const double t = tOf (x);
        for (auto it = r.clips.rbegin(); it != r.clips.rend(); ++it) // the one drawn last is on top
            if (t >= it->start && t < it->end()) return &*it;
        return nullptr;
    }

    juce::Rectangle<int> laneBox (const Row& r) const
    {
        return { headW, laneTop (r), areaW(), laneH - 2 };
    }

    float laneY (const Row& r, float v) const
    {
        float lo, hi;
        laneRange (r.lane, lo, hi);
        const auto b = laneBox (r);
        return (float) b.getY() + 6.0f + (1.0f - (v - lo) / (hi - lo)) * (float) (b.getHeight() - 12);
    }

    float laneValue (const Row& r, int y) const
    {
        float lo, hi;
        laneRange (r.lane, lo, hi);
        const auto b = laneBox (r);
        const float f = 1.0f - ((float) y - ((float) b.getY() + 6.0f)) / (float) (b.getHeight() - 12);
        return lo + juce::jlimit (0.0f, 1.0f, f) * (hi - lo);
    }

    void layoutRows()
    {
        int y = 0;
        for (auto* r : rows)
        {
            r->y = y;
            r->h = r->ch->height + (r->open ? laneH : 0);
            y += r->h;
        }
        contentH = y;
        updateScroll();
        placeHeaders();
        for (auto* r : rows) r->header->resized();
    }

    void placeHeaders()
    {
        for (auto* r : rows)
            if (r->header != nullptr) r->header->setBounds (0, r->y - scrollY, headW, r->h);
    }

    void updateScroll()
    {
        scrollY = juce::jlimit (0, juce::jmax (0, contentH - areaH() + 60), scrollY);
        const double visible = juce::jmax (1, areaW()) / pps;
        const double total = juce::jmax (60.0, engine.lengthSeconds() + visible);
        viewStart = juce::jlimit (0.0, juce::jmax (0.0, total - visible * 0.5), viewStart);
    }

    void reloadPoints()
    {
        for (auto* r : rows)
            if (r->open) r->pts = engine.getPoints (*r->ch, r->lane);
    }

    void setOpen (Channel& c, bool on)
    {
        if (auto* r = rowFor (&c))
        {
            r->open = on;
            layoutRows();
            reloadPoints();
            repaint();
        }
    }

    // --- automation lanes ---

    void pickLane (Channel& c, juce::Component& target)
    {
        auto* r = rowFor (&c);
        if (r == nullptr) return;

        auto add = [this, r, &c] (juce::PopupMenu& menu, const juce::String& text, LaneKey k, const juce::String& name)
        {
            menu.addItem (text, true, r->lane == k, [this, ch = &c, k, name] { chooseLane (*ch, k, name); });
        };

        juce::PopupMenu m;
        add (m, "Volume", { 0, 0, 0 }, "Volume");
        add (m, "Pan", { 1, 0, 0 }, "Pan");
        for (int i = 0; i < (int) c.inserts.size(); ++i)
            if (auto* slot = slotAt (c.inserts, i); slot != nullptr && slot->plugin != nullptr)
            {
                juce::PopupMenu sub;
                const auto& params = slot->plugin->getParameters();
                for (int p = 0; p < params.size(); ++p)
                {
                    const auto pname = params[p]->getName (48);
                    add (sub, pname, { 2, i, p }, slot->plugin->getName() + ": " + pname);
                }
                m.addSubMenu (slot->plugin->getName(), sub);
            }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void chooseLane (Channel& c, LaneKey k, const juce::String& name)
    {
        auto* r = rowFor (&c);
        if (r == nullptr) return;

        r->lane = k;
        r->laneName = name;
        r->open = true;
        engine.setPoints (c, k, engine.getPoints (c, k), name); // creates the lane
        engine.setActiveLane (c, k);                             // the one that Write records
        doc.touch();
        layoutRows();
        reloadPoints();
        r->header->sync();
        repaint();
    }

    int insertPoint (Row& r, double t, float v)
    {
        auto it = std::lower_bound (r.pts.begin(), r.pts.end(), t, [] (const AutoPoint& q, double x) { return q.t < x; });
        return (int) (r.pts.insert (it, AutoPoint { t, v }) - r.pts.begin());
    }

    void laneDown (Row& r, const juce::MouseEvent& e)
    {
        drag.kind = Drag::point;
        drag.to = &r;

        int hit = -1;
        for (size_t i = 0; i < r.pts.size(); ++i)
            if (std::abs (xOf (r.pts[i].t) - e.x) <= 6 && std::abs ((int) laneY (r, r.pts[i].v) - e.y) <= 7)
                hit = (int) i;

        if (e.mods.isPopupMenu())
        {
            if (hit >= 0)
            {
                r.pts.erase (r.pts.begin() + hit);
                drag.moved = true;
            }
            repaint();
            return;
        }

        const float v = laneValue (r, e.y);
        if (e.mods.isShiftDown())
        {
            drag.freehand = true;
            drag.lastT = juce::jmax (0.0, tOf (e.x));
            drawFree (r, drag.lastT, v);
            return;
        }

        if (hit < 0)
        {
            hit = insertPoint (r, juce::jmax (0.0, snap (tOf (e.x))), v);
            drag.moved = true;
        }
        drag.index = hit;
        repaint();
    }

    void drawFree (Row& r, double t, float v)
    {
        const double a = juce::jmin (t, drag.lastT), b = juce::jmax (t, drag.lastT);
        r.pts.erase (std::remove_if (r.pts.begin(), r.pts.end(),
                                     [a, b] (const AutoPoint& q) { return q.t >= a && q.t <= b; }), r.pts.end());
        insertPoint (r, t, v);
        drag.lastT = t;
        drag.moved = true;
        repaint();
    }

    void pointDrag (const juce::MouseEvent& e)
    {
        if (drag.to == nullptr) return;
        auto& r = *drag.to;
        const float v = laneValue (r, e.y);

        if (drag.freehand)
        {
            drawFree (r, juce::jmax (0.0, tOf (e.x)), v);
            return;
        }

        if (drag.index < 0 || drag.index >= (int) r.pts.size()) return;
        auto& p = r.pts[(size_t) drag.index];
        const double lo = drag.index > 0 ? r.pts[(size_t) drag.index - 1].t + 1.0e-3 : 0.0;
        const double hi = drag.index + 1 < (int) r.pts.size() ? r.pts[(size_t) drag.index + 1].t - 1.0e-3 : 1.0e9;
        p.t = juce::jlimit (lo, juce::jmax (lo, hi), snap (tOf (e.x)));
        p.v = v;
        drag.moved = true;
        repaint();
    }

    void commitPoints()
    {
        if (! drag.moved || drag.to == nullptr) return;
        auto& r = *drag.to;
        doc.setLane (engine, *r.ch, r.lane, r.pts, r.laneName);
        reloadPoints();
    }

    // --- regions: implemented in RegionOps.h, every change is one undo step ---

    bool chosen (const Clip& c) const;
    std::vector<Clip> selection (bool unlockedOnly) const;
    void prune();
    double gridStep() const;
    bool snapping (juce::ModifierKeys m) const;
    double snapped (double t, juce::ModifierKeys m) const;
    void change (const std::function<bool (size_t, std::vector<Clip>&)>& f);
    void edit (const std::function<void (Clip&)>& f);

    bool cutAt (std::vector<Clip>& list, int id, double t);
    void splitSelected (double t);
    void joinSelected();
    void deleteSelected();
    void copySelected();
    void pasteAtPlayhead();
    void duplicateSelected();
    void setLock (bool on);
    void setLoop (bool on);

    static Clip dry (Clip c);
    void reverseSelected();
    void normaliseSelected();
    void setStretch (Clip& c, double to);
    void crossfadeSelected();
    void writeFailed();
    void renderSelected (bool everything);

    void snapSelected();
    void fitToBar();
    void quantiseSelected (int division);

    void ask (const juce::String& title, const std::function<void (juce::AlertWindow&)>& build,
              std::function<void (juce::AlertWindow&)> apply);
    void renameDialog();
    void gainDialog();
    void fadeDialog();
    void transposeDialog();
    void stretchDialog();
    void tempoDialog();
    void showMenu (bool onClip, double at, int fadeZone = 0);
    void fadeMenu (int side);                 // right-click on a fade: curve type, Speed Down / Up
    int fadeZoneAt (const Row& r, const Clip& c, juce::Point<int> p) const; // 1 = in the fade-in, 2 = fade-out, 0 = neither
    bool handleAt (const Row& r, const Clip& c, juce::Point<int> p, int& which) const;
    void handleDrag (const juce::MouseEvent& e);
    void repeatDialog();
    void openMidiEditor (int id);

public:
    // a new drum track gets a one-bar pattern region at the start, opened in the step sequencer
    void newDrumPattern (Channel& c)
    {
        if (auto* r = rowFor (&c)) newMidiRegion (*r, 0.0);
    }

    // the drum editor of the track's first MIDI region (made if there is none)
    void openDrumEditor (Channel& c)
    {
        auto* r = rowFor (&c);
        if (r == nullptr) return;
        for (auto& clip : r->clips)
            if (clip.midi != nullptr) { openMidiEditor (clip.id); return; }
        newMidiRegion (*r, 0.0);
    }

private:
    void newMidiRegion (Row& r, double at, bool open = true);
    void quantizeMidi (double grid);
    void silenceDialog();
    void gateDialog();                                   // Ritmik Gate… (GateDialog.h)
    void analyseDialog (const Clip& c);                  // BPM ve Key Bul… (AnalysisDialog.h)
    void applyGate (const RevParams& p);
    void previewGate (const RevParams& p);
    juce::AudioBuffer<float> gatedAudio (const Clip& c, const RevParams& p, double& rate);
    void removeGaps();                                   // the selected regions close up, one after the other
    void stripSilence (const SilenceView::Params& p);
    void addMarker (double t, const juce::String& name = {});
    void pickRegionColour (juce::Colour now);
    void moveToTrack (Channel* target);
    void trimToPlayhead (bool start);
    void selectFollowing();

    // Event FX (EventFx.h): the window of one region's chain, and the badge on the region
    void openEventFx (int id);
    static juce::Rectangle<int> fxBadge (juce::Rectangle<int> rc) { return { rc.getRight() - 24, rc.getBottom() - 16, 20, 13 }; }

    // Melodyne ile düzenle (Ctrl+M): ARA 2 when the build and the plug-in have it, Transfer otherwise (Melodyne.h)
    void melodyneEdit();
    void melodyneApply (juce::AudioBuffer<float> audio);
    void closeMelodyne();
    void closeMelodyneWindow();

    // Reverse Reverb: implemented in ReverseOps.h
    const RevSetup* revOf (const Clip& c) const;
    void openReverse (const Clip& c);
    void applyReverse (const RevParams& p, const Clip& origin, int existingId, int targetRow);

    void cutDrag (const juce::MouseEvent& e);
    void commitMove();
    void paintTracks (juce::Graphics& g);
    void paintCut (juce::Graphics& g, const Clip& c, int top, int trackH) const;
    void paintClip (juce::Graphics& g, const Channel& ch, const Clip& c, juce::Rectangle<int> rc,
                    juce::Rectangle<int> cb, bool sel, float alpha) const;
    void drawWave (juce::Graphics& g, const Clip& c, juce::Rectangle<int> rc, juce::Rectangle<int> cb, float alpha) const;
    void drawNotes (juce::Graphics& g, const Clip& c, juce::Rectangle<int> rc, float alpha) const;

    void importAt (double at)
    {
        if (rowFor (focus) == nullptr) return;

        chooser = std::make_unique<juce::FileChooser> ("Import audio", juce::File(), "*.wav;*.mp3;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this, ch = focus, at] (const juce::FileChooser& fc)
                              {
                                  auto* r = rowFor (ch);
                                  if (r == nullptr) return;

                                  double t = at;
                                  for (auto& f : fc.getResults())
                                  {
                                      const double len = importClip (engine, doc, *r->ch, f, t);
                                      if (len > 0.0) t += len;
                                  }
                                  reloadClips();
                              });
    }

    // --- painting ---

    // bar and beat lines inside `reg`; in the ruler they are ticks with bar numbers
    void drawGrid (juce::Graphics& g, juce::Rectangle<int> reg, bool ruler) const
    {
        if (reg.isEmpty()) return;

        const double beat = engine.beatSeconds();
        const int beats = engine.beats;
        const double bar = beat * beats;
        const bool showBeats = beat * pps >= 12.0;
        const int skip = juce::jmax (1, (int) std::ceil (50.0 / (bar * pps)));
        const int first = juce::jmax (0, (int) std::floor (tOf (reg.getX()) / beat) - 1);
        const double end = tOf (reg.getRight());

        for (int b = first; (double) b * beat <= end; ++b)
        {
            const bool isBar = b % beats == 0;
            const int barNo = b / beats;
            if (! isBar && ! showBeats) continue;
            if (isBar && barNo % skip != 0) continue;

            const int x = xOf ((double) b * beat);
            if (x < reg.getX() || x >= reg.getRight()) continue;

            if (ruler)
            {
                g.setColour (theme::dim.withAlpha (isBar ? 0.9f : 0.5f));
                g.fillRect (x, isBar ? 4 : rulerH - 8, 1, isBar ? rulerH - 4 : 8);
                if (isBar)
                {
                    g.setColour (theme::text);
                    g.drawText (juce::String (barNo + 1), x + 3, 2, 44, 14, juce::Justification::centredLeft, false);
                }
            }
            else
            {
                g.setColour (theme::dim.withAlpha (isBar ? 0.28f : 0.12f));
                g.fillRect (x, reg.getY(), 1, reg.getHeight());
            }
        }
    }

    void paintLane (juce::Graphics& g, const Row& r, juce::Rectangle<int> cb) const
    {
        const auto box = laneBox (r);
        if (! box.intersects (cb)) return;

        g.setColour (theme::bg.brighter (0.05f));
        g.fillRect (box);
        if (r.lane.kind < 2) // 0 dB / centre
        {
            g.setColour (theme::dim.withAlpha (0.35f));
            g.fillRect ((float) box.getX(), laneY (r, 0.0f), (float) box.getWidth(), 1.0f);
        }

        if (! r.pts.empty())
        {
            juce::Path path;
            path.startNewSubPath ((float) box.getX(), laneY (r, r.pts.front().v));
            for (auto& p : r.pts) path.lineTo ((float) xOf (p.t), laneY (r, p.v));
            path.lineTo ((float) box.getRight(), laneY (r, r.pts.back().v));

            g.setColour (r.ch->colour);
            g.strokePath (path, juce::PathStrokeType (1.6f));
            for (auto& p : r.pts)
            {
                const float x = (float) xOf (p.t);
                if (x > (float) box.getX() - 8.0f && x < (float) box.getRight() + 8.0f)
                    g.fillEllipse (x - 3.5f, laneY (r, p.v) - 3.5f, 7.0f, 7.0f);
            }
        }

        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.0f));
        g.drawText (r.laneName, box.getX() + 6, box.getY() + 1, 300, 14, juce::Justification::centredLeft, false);
        if (r.pts.empty())
            g.drawText (tr ("Tıkla: nokta ekle  •  Shift+sürükle: çiz"), box, juce::Justification::centred, false);
    }

    // waveform overview: min / max of every 256 samples, made once per audio source, so zoomed-out drawing is cheap
    struct Peaks { static constexpr int block = 256; std::vector<float> lo, hi; };
    mutable std::map<const Source*, std::pair<std::weak_ptr<const Source>, std::shared_ptr<Peaks>>> peakCache;

    const Peaks& peaksFor (const std::shared_ptr<const Source>& src) const
    {
        auto it = peakCache.find (src.get());
        if (it != peakCache.end() && ! it->second.first.expired()) return *it->second.second;

        for (auto i = peakCache.begin(); i != peakCache.end();) // sources that are gone
            i = i->second.first.expired() ? peakCache.erase (i) : std::next (i);

        auto p = std::make_shared<Peaks>();
        const auto& a = src->audio;
        const int len = a.getNumSamples(), blocks = (len + Peaks::block - 1) / Peaks::block;
        p->lo.resize ((size_t) blocks);
        p->hi.resize ((size_t) blocks);
        const float* l = a.getReadPointer (0);
        const float* r = a.getReadPointer (juce::jmin (1, a.getNumChannels() - 1));
        for (int b = 0; b < blocks; ++b)
        {
            float lo = 0.0f, hi = 0.0f;
            for (int i = b * Peaks::block, e = juce::jmin (len, i + Peaks::block); i < e; ++i)
            {
                lo = juce::jmin (lo, l[i], r[i]);
                hi = juce::jmax (hi, l[i], r[i]);
            }
            p->lo[(size_t) b] = lo;
            p->hi[(size_t) b] = hi;
        }
        peakCache[src.get()] = { src, p };
        return *p;
    }

    Engine& engine;
    Doc& doc;
    juce::Component headers; // clips the track headers; before rows so they die first
    juce::OwnedArray<Row> rows;
    Drag drag;
    Tool tool = pointer, shownTool = pointer;
    int hover = 0, hoverShown = 0; // the region under the mouse: its handles are drawn
    SilenceView::Params silenceParams;  // the last Strip Silence settings
    RevParams gateParams;               // the last Ritmik Gate settings
    std::unique_ptr<MidiEditorWindow> midiEditor; // piano roll / step sequencer of one MIDI region
    std::shared_ptr<melodyne::Session> melSession; // before the window: the editor goes before the plug-in
    std::unique_ptr<melodyne::Window> melWindow;
    int melClip = 0;       // the region being edited in Melodyne
    double melRate = 0.0;  // its audio's sample rate
    juce::Point<int> menuScreenPos;
    bool zoomDrag = false;
    double pps = 80.0, viewStart = 0.0;
    int snapDiv = 4, scrollY = 0, contentH = 0, lastPlayX = -1000;
    Channel* focus = nullptr;                          // the track that import and paste go to
    std::set<int> picked;                              // selected region ids
    std::vector<std::pair<int, Clip>> clipboard;       // (track offset from the first one, region at time 0 = first start)
    std::unique_ptr<juce::FileChooser> chooser;
};

#include "RegionOps.h"
#include "ReverseOps.h"
