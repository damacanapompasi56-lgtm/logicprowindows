#pragma once
#include <optional>
#include "Widgets.h"

// what a MIDI editor needs from the Tracks area: the region it edits (looked up fresh every time, so undo and deletes
// are seen), a way to replace the region's notes (one undo step), the channel for previews, and the transport
struct MidiHost
{
    std::function<std::optional<Clip>()> get;
    std::function<Channel*()> channel;
    std::function<void (std::shared_ptr<const MidiData>)> commit;
    std::function<void()> playStop;
    std::function<void (double)> resize; // new region length in seconds (step sequencer 16/32)
    Engine* engine = nullptr;
};

inline double midiBeatOf (const MidiHost& h, const Clip& c, double timelineSeconds) // beat in the region's material
{
    return (timelineSeconds - (c.start - c.offset)) * h.engine->bpm.load() / 60.0;
}

// --- Piano Roll ---------------------------------------------------------------------------------------------------
// click on empty grid = new note (drag to set its length), Shift+drag = box select, drag a note = move (Alt = copy),
// its right edge = length, right-click = delete. keys: Del, Ctrl+A/C/V/D, Q quantize, arrows transpose (Shift = octave).
// wheel scrolls, Ctrl+wheel zooms time, Alt+wheel zooms keys. the velocity lane at the bottom: drag the bars
class PianoRoll : public juce::Component, private juce::Timer
{
    friend struct BeatTest;
public:
    PianoRoll (MidiHost h) : host (std::move (h))
    {
        grid.addItemList ({ "1/4", "1/8", "1/16", "1/32", "1/8 T", "1/16 T" }, 1);
        grid.setSelectedId (3, juce::dontSendNotification);
        grid.onChange = [this] { repaint(); };
        snap.setButtonText ("Snap");
        snap.setToggleState (true, juce::dontSendNotification);
        quantize.onClick = [this] { quantizeNotes(); };
        // scale highlight: the notes outside the chosen scale get darker rows
        scaleRoot.addItem (tr ("Ölçek: kapalı"), 1);
        for (int k = 0; k < 12; ++k) scaleRoot.addItem (juce::String ("C C#D D#E F F#G G#A A#B ").substring (k * 2, k * 2 + 2).trim(), k + 2);
        scaleRoot.setSelectedId (1, juce::dontSendNotification);
        scaleRoot.onChange = [this] { repaint(); };
        scaleMode.addItemList ({ tr ("Majör"), tr ("Minör"), tr ("Harmonik minör"), "Dorian", tr ("Pentatonik minör") }, 1);
        scaleMode.setSelectedId (1, juce::dontSendNotification);
        scaleMode.onChange = [this] { repaint(); };
        loop.setButtonText ("Loop");
        loop.setTooltip (tr ("Çalarken region'ın sonundan başına döner"));
        for (auto* c : std::initializer_list<juce::Component*> { &grid, &snap, &quantize, &scaleRoot, &scaleMode, &loop })
        {
            c->setWantsKeyboardFocus (false);
            addAndMakeVisible (c);
        }
        setWantsKeyboardFocus (true);
        reload();
        if (! data.notes.empty()) topPitch = juce::jlimit (12, 127, data.notes.front().pitch + 12);
        startTimerHz (30);
        setSize (980, 560);
    }

    ~PianoRoll() override { stopPreview(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        g.setColour (theme::panel);
        g.fillRect (0, 0, getWidth(), barH);
        g.setColour (theme::seam);
        g.fillRect (0, barH - 1, getWidth(), 1);

        const auto clip = host.get ? host.get() : std::nullopt;
        if (! clip.has_value())
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (14.0f));
            g.drawText (tr ("Bu region artık yok."), getLocalBounds(), juce::Justification::centred);
            return;
        }

        const auto area = noteArea();
        // rows: black keys darker, C rows marked
        for (int p = topPitch; p >= 0 && yOf (p) < area.getBottom(); --p)
        {
            const int y = yOf (p);
            const bool black = isBlack (p);
            g.setColour (black ? juce::Colour (0xff1a1d21) : juce::Colour (0xff22262b));
            if (scaleRoot.getSelectedId() > 1) // in-scale rows lighter, the root tinted
                g.setColour (! inScale (p) ? juce::Colour (0xff15171a)
                             : (p - (scaleRoot.getSelectedId() - 2)) % 12 == 0 ? juce::Colour (0xff27303b) : juce::Colour (0xff23272c));
            g.fillRect (area.getX(), y, area.getWidth(), keyH);
            if (p % 12 == 0) { g.setColour (theme::seam); g.fillRect (area.getX(), y + keyH - 1, area.getWidth(), 1); }
        }

        // the region's span: outside it is shaded
        const double regionFrom = clip->offset * bpmNow() / 60.0, regionTo = (clip->offset + clip->length) * bpmNow() / 60.0;
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        const int rx0 = xOf (regionFrom), rx1 = xOf (regionTo);
        if (rx0 > area.getX()) g.fillRect (area.getX(), area.getY(), rx0 - area.getX(), area.getHeight());
        if (rx1 < area.getRight()) g.fillRect (rx1, area.getY(), area.getRight() - rx1, area.getHeight());

        // grid lines: bars bright, beats medium, grid steps faint
        const double step = gridBeats();
        const int beatsPerBar = juce::jmax (1, host.engine->beats.load()) * 4 / juce::jmax (1, host.engine->unit.load());
        for (double b = std::floor (leftBeat / step) * step; xOf (b) < getWidth(); b += step)
        {
            const int x = xOf (b);
            if (x < area.getX()) continue;
            const bool bar = std::abs (std::fmod (b, (double) beatsPerBar)) < 1.0e-6, beat = std::abs (b - std::round (b)) < 1.0e-6;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.18f : beat ? 0.08f : 0.035f));
            g.fillRect (x, area.getY(), 1, area.getHeight() + velH);
            if (bar)
            {
                g.setColour (theme::dim);
                g.setFont (Fonts::regular (10.0f));
                g.drawText (juce::String ((int) std::round (b / beatsPerBar) + 1), x + 3, barH + 1, 30, 12, juce::Justification::centredLeft);
            }
        }

        // notes, coloured by velocity (green -> yellow -> red, as in Logic)
        for (size_t i = 0; i < data.notes.size(); ++i)
        {
            const auto& n = data.notes[i];
            const auto r = noteRect (n).toFloat();
            if (! r.intersects (area.toFloat())) continue;
            const bool sel = selected.count ((int) i) > 0;
            auto c = velColour (n.vel);
            g.setColour (c.withAlpha (sel ? 1.0f : 0.85f));
            g.fillRoundedRectangle (r, 2.5f);
            g.setColour (sel ? juce::Colours::white : c.darker (0.6f));
            g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, sel ? 1.5f : 1.0f);
        }

        // velocity lane
        const auto vel = velArea();
        g.setColour (juce::Colour (0xff15181c));
        g.fillRect (vel);
        g.setColour (theme::seam);
        g.fillRect (vel.getX(), vel.getY(), vel.getWidth(), 1);
        for (size_t i = 0; i < data.notes.size(); ++i)
        {
            const auto& n = data.notes[i];
            const int x = xOf (n.beat);
            if (x < vel.getX() || x > vel.getRight()) continue;
            const float h = n.vel * (float) (vel.getHeight() - 8);
            g.setColour (velColour (n.vel).withAlpha (selected.count ((int) i) > 0 ? 1.0f : 0.7f));
            g.fillRect ((float) x, (float) vel.getBottom() - 4.0f - h, 3.0f, h);
            g.fillEllipse ((float) x - 2.0f, (float) vel.getBottom() - 6.0f - h, 7.0f, 7.0f);
        }

        // keyboard
        const auto keys = keyArea();
        for (int p = topPitch; p >= 0 && yOf (p) < keys.getBottom(); --p)
        {
            const int y = yOf (p);
            const bool black = isBlack (p);
            g.setColour (p == pressedKey ? theme::accent : black ? juce::Colour (0xff222428) : juce::Colour (0xffe8eaed));
            g.fillRect (keys.getX(), y, black ? keys.getWidth() * 2 / 3 : keys.getWidth(), keyH - 1);
            if (p % 12 == 0 || keyH >= 11) // C with its octave always; every key when the rows are tall enough
            {
                static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                g.setColour (black ? juce::Colour (0xff8a9098) : juce::Colour (0xff555a61));
                g.setFont (p % 12 == 0 ? Fonts::medium (9.5f) : Fonts::regular (8.5f));
                g.drawText (juce::String (names[p % 12]) + (p % 12 == 0 ? juce::String (p / 12 - 1) : juce::String()),
                            keys.withY (y).withHeight (keyH).reduced (3, 0), juce::Justification::centredRight);
            }
        }

        if (drag == Drag::box)
        {
            g.setColour (theme::accent.withAlpha (0.15f));
            g.fillRect (boxRect);
            g.setColour (theme::accent);
            g.drawRect (boxRect);
        }

        // playhead
        const double beatNow = midiBeatOf (host, *clip, host.engine->position.load());
        const int px = xOf (beatNow);
        if (px >= area.getX() && px < area.getRight())
        {
            g.setColour (juce::Colour (0xffff5a4d));
            g.fillRect (px, area.getY(), 1, area.getHeight() + velH);
        }
    }

    void resized() override
    {
        auto bar = getLocalBounds().removeFromTop (barH).reduced (8, 5);
        grid.setBounds (bar.removeFromLeft (90));
        bar.removeFromLeft (8);
        snap.setBounds (bar.removeFromLeft (70));
        bar.removeFromLeft (8);
        quantize.setBounds (bar.removeFromLeft (110));
        bar.removeFromLeft (16);
        scaleRoot.setBounds (bar.removeFromLeft (120));
        bar.removeFromLeft (6);
        scaleMode.setBounds (bar.removeFromLeft (130));
        bar.removeFromLeft (16);
        loop.setBounds (bar.removeFromLeft (70));
    }

    // is the pitch in the scale chosen on the bar (always true when the highlight is off)
    bool inScale (int pitch) const
    {
        if (scaleRoot.getSelectedId() <= 1) return true;
        static const std::vector<int> modes[] { { 0, 2, 4, 5, 7, 9, 11 }, { 0, 2, 3, 5, 7, 8, 10 }, { 0, 2, 3, 5, 7, 8, 11 },
                                                { 0, 2, 3, 5, 7, 9, 10 }, { 0, 3, 5, 7, 10 } };
        const int degree = ((pitch - (scaleRoot.getSelectedId() - 2)) % 12 + 12) % 12;
        const auto& m = modes[juce::jlimit (0, 4, scaleMode.getSelectedItemIndex())];
        return std::find (m.begin(), m.end(), degree) != m.end();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        const auto clip = host.get ? host.get() : std::nullopt;
        if (! clip.has_value()) return;
        downBeat = beatAt (e.x);
        downPitch = pitchAt (e.y);
        before = data;
        dirty = false;

        if (keyArea().contains (e.getPosition())) { startPreview (pitchAt (e.y)); return; }

        if (velArea().contains (e.getPosition()))
        {
            drag = Drag::velocity;
            setVelocity (e);
            return;
        }
        if (! noteArea().contains (e.getPosition())) return;

        const int hit = noteAt (e.getPosition());
        if (e.mods.isPopupMenu())
        {
            if (hit >= 0)
            {
                if (selected.count (hit) == 0) selected = { hit };
                deleteSelected();
            }
            else showMenu();
            return;
        }

        if (hit < 0)
        {
            if (e.mods.isShiftDown()) { drag = Drag::box; boxRect = {}; kept = selected; return; }
            // a new note on the grid, one grid step long; dragging sets its length
            MidiNote n;
            n.beat = juce::jmax (0.0, snapBeat (downBeat, true));
            n.len = gridBeats();
            n.pitch = juce::jlimit (0, 127, downPitch);
            n.vel = lastVel;
            data.notes.push_back (n);
            data.sort();
            selected = { indexOf (n) };
            drag = Drag::resize;
            dirty = true;
            startPreview (n.pitch);
            repaint();
            return;
        }

        if (e.mods.isShiftDown()) { if (selected.erase (hit) == 0) selected.insert (hit); repaint(); return; }
        if (selected.count (hit) == 0) selected = { hit };
        const auto r = noteRect (data.notes[(size_t) hit]);
        drag = e.x >= r.getRight() - 5 ? Drag::resize : Drag::move;
        copying = drag == Drag::move && e.mods.isAltDown();
        startPreview (data.notes[(size_t) hit].pitch);
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag == Drag::none) return;
        if (drag == Drag::velocity) { setVelocity (e); return; }
        if (drag == Drag::box)
        {
            boxRect = juce::Rectangle<int> (e.getMouseDownPosition(), e.getPosition());
            selected = kept;
            for (size_t i = 0; i < data.notes.size(); ++i)
                if (noteRect (data.notes[i]).intersects (boxRect)) selected.insert ((int) i);
            repaint();
            return;
        }

        data = before;
        const double db = snapBeat (beatAt (e.x), false) - snapBeat (downBeat, false);
        const int dp = pitchAt (e.y) - downPitch;
        std::vector<MidiNote> moved;
        for (int i : selected)
        {
            if (i < 0 || i >= (int) data.notes.size()) continue;
            auto n = data.notes[(size_t) i];
            if (drag == Drag::move)
            {
                n.beat = juce::jmax (0.0, n.beat + db);
                n.pitch = juce::jlimit (0, 127, n.pitch + dp);
            }
            else n.len = juce::jmax (gridBeats() * 0.25, snapBeat (n.beat + n.len + (beatAt (e.x) - downBeat), true) - n.beat);
            moved.push_back (n);
        }
        if (drag == Drag::move && ! copying) // the originals go
        {
            std::vector<MidiNote> rest;
            for (size_t i = 0; i < data.notes.size(); ++i) if (selected.count ((int) i) == 0) rest.push_back (data.notes[i]);
            data.notes = rest;
        }
        else if (drag == Drag::resize)
        {
            std::vector<MidiNote> rest;
            for (size_t i = 0; i < data.notes.size(); ++i) if (selected.count ((int) i) == 0) rest.push_back (data.notes[i]);
            data.notes = rest;
        }
        data.notes.insert (data.notes.end(), moved.begin(), moved.end());
        data.sort();
        selected.clear();
        for (auto& n : moved) selected.insert (indexOf (n));
        dirty = true;
        if (dp != 0 && ! moved.empty() && drag == Drag::move) startPreview (moved.front().pitch);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        stopPreview();
        if (dirty) commit();
        drag = Drag::none;
        copying = false;
        repaint();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const float d = w.deltaY != 0.0f ? w.deltaY : w.deltaX;
        if (e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            const double at = beatAt (e.x);
            ppb = juce::jlimit (8.0, 600.0, ppb * (d > 0.0f ? 1.2 : 1.0 / 1.2));
            leftBeat = juce::jmax (0.0, at - (e.x - noteArea().getX()) / ppb);
        }
        else if (e.mods.isAltDown()) keyH = juce::jlimit (6, 30, keyH + (d > 0.0f ? 1 : -1));
        else if (e.mods.isShiftDown() || w.deltaX != 0.0f) leftBeat = juce::jmax (0.0, leftBeat - d * 120.0 / ppb);
        else topPitch = juce::jlimit (12, 127, topPitch + (d > 0.0f ? 3 : -3));
        repaint();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        constexpr int cmd = juce::ModifierKeys::commandModifier;
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { deleteSelected(); return true; }
        if (k == juce::KeyPress ('a', cmd, 0)) { selected.clear(); for (size_t i = 0; i < data.notes.size(); ++i) selected.insert ((int) i); repaint(); return true; }
        if (k == juce::KeyPress ('c', cmd, 0)) { copy(); return true; }
        if (k == juce::KeyPress ('v', cmd, 0)) { paste(); return true; }
        if (k == juce::KeyPress ('d', cmd, 0)) { copy(); paste(); return true; }
        if (k == juce::KeyPress ('q')) { quantizeNotes(); return true; }
        if (k == juce::KeyPress (' ')) { if (host.playStop) host.playStop(); return true; }
        if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::downKey)
        {
            const int by = (k.getKeyCode() == juce::KeyPress::upKey ? 1 : -1) * (k.getModifiers().isShiftDown() ? 12 : 1);
            for (int i : selected) if (i < (int) data.notes.size()) data.notes[(size_t) i].pitch = juce::jlimit (0, 127, data.notes[(size_t) i].pitch + by);
            commit();
            return true;
        }
        return false;
    }

private:
    enum class Drag { none, move, resize, box, velocity };
    static constexpr int barH = 34, keyW = 56, velH = 70;

    juce::Rectangle<int> keyArea() const { return { 0, barH + 14, keyW, getHeight() - barH - 14 - velH }; }
    juce::Rectangle<int> noteArea() const { return { keyW, barH + 14, getWidth() - keyW, getHeight() - barH - 14 - velH }; }
    juce::Rectangle<int> velArea() const { return { keyW, getHeight() - velH, getWidth() - keyW, velH }; }

    double bpmNow() const { return host.engine->bpm.load(); }
    int xOf (double beat) const { return keyW + (int) std::lround ((beat - leftBeat) * ppb); }
    double beatAt (int x) const { return leftBeat + (double) (x - keyW) / ppb; }
    int yOf (int pitch) const { return noteArea().getY() + (topPitch - pitch) * keyH; }
    int pitchAt (int y) const { return topPitch - (int) std::floor ((double) (y - noteArea().getY()) / keyH); }
    static bool isBlack (int p) { const int k = p % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }

    double gridBeats() const
    {
        static const double steps[] { 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0 };
        return steps[juce::jlimit (0, 5, grid.getSelectedId() - 1)];
    }

    double snapBeat (double b, bool nearest) const
    {
        if (! snap.getToggleState()) return b;
        const double s = gridBeats();
        return (nearest ? std::round (b / s) : std::floor (b / s)) * s;
    }

    juce::Rectangle<int> noteRect (const MidiNote& n) const
    {
        const int x0 = xOf (n.beat), x1 = juce::jmax (x0 + 3, xOf (n.beat + n.len));
        return { x0, yOf (n.pitch) + 1, x1 - x0, keyH - 2 };
    }

    static juce::Colour velColour (float v)
    {
        return v < 0.5f ? juce::Colour (0xff3fcf5f).interpolatedWith (juce::Colour (0xffe6d02a), v * 2.0f)
                        : juce::Colour (0xffe6d02a).interpolatedWith (juce::Colour (0xffe8432f), (v - 0.5f) * 2.0f);
    }

    int noteAt (juce::Point<int> p) const
    {
        for (int i = (int) data.notes.size(); --i >= 0;)
            if (noteRect (data.notes[(size_t) i]).expanded (0, 1).contains (p)) return i;
        return -1;
    }

    int indexOf (const MidiNote& n) const
    {
        for (size_t i = 0; i < data.notes.size(); ++i)
        {
            const auto& m = data.notes[i];
            if (m.pitch == n.pitch && std::abs (m.beat - n.beat) < 1.0e-9 && std::abs (m.len - n.len) < 1.0e-9) return (int) i;
        }
        return -1;
    }

    void setVelocity (const juce::MouseEvent& e)
    {
        const auto vel = velArea();
        const float v = juce::jlimit (0.05f, 1.0f, (float) (vel.getBottom() - 4 - e.y) / (float) (vel.getHeight() - 8));
        int best = -1;
        int bestDx = 8;
        for (size_t i = 0; i < data.notes.size(); ++i)
            if (const int dx = std::abs (xOf (data.notes[i].beat) - e.x); dx <= bestDx) { bestDx = dx; best = (int) i; }
        if (best < 0) return;
        if (selected.count (best) > 0) for (int i : selected) data.notes[(size_t) i].vel = v;
        else data.notes[(size_t) best].vel = v;
        lastVel = v;
        dirty = true;
        repaint();
    }

    void deleteSelected()
    {
        std::vector<MidiNote> rest;
        for (size_t i = 0; i < data.notes.size(); ++i) if (selected.count ((int) i) == 0) rest.push_back (data.notes[i]);
        if (rest.size() == data.notes.size()) return;
        data.notes = rest;
        selected.clear();
        commit();
    }

    void quantizeNotes() // the selected notes (or all) start on the grid
    {
        const double s = gridBeats();
        for (size_t i = 0; i < data.notes.size(); ++i)
            if (selected.empty() || selected.count ((int) i) > 0)
                data.notes[i].beat = juce::jmax (0.0, std::round (data.notes[i].beat / s) * s);
        data.sort();
        selected.clear();
        commit();
    }

    void copy()
    {
        clipboard.clear();
        for (int i : selected) if (i < (int) data.notes.size()) clipboard.push_back (data.notes[(size_t) i]);
    }

    void paste() // right after the selection (or at the playhead)
    {
        if (clipboard.empty()) return;
        double first = 1.0e9, last = 0.0;
        for (auto& n : clipboard) { first = juce::jmin (first, n.beat); last = juce::jmax (last, n.beat + n.len); }
        double at = last;
        if (selected.empty())
            if (const auto clip = host.get()) at = snapBeat (midiBeatOf (host, *clip, host.engine->position.load()), true);
        at = std::ceil (at / gridBeats() - 1.0e-6) * gridBeats();
        std::vector<MidiNote> added;
        for (auto n : clipboard) { n.beat = at + (n.beat - first); added.push_back (n); }
        data.notes.insert (data.notes.end(), added.begin(), added.end());
        data.sort();
        selected.clear();
        for (auto& n : added) selected.insert (indexOf (n));
        commit();
    }

    void showMenu()
    {
        juce::PopupMenu m;
        m.addItem (tr ("Tümünü seç"), [this] { selected.clear(); for (size_t i = 0; i < data.notes.size(); ++i) selected.insert ((int) i); repaint(); });
        m.addItem (tr ("Quantize (Q)"), [this] { quantizeNotes(); });
        m.addItem (tr ("Yapıştır"), ! clipboard.empty(), false, [this] { paste(); });
        m.addItem (tr ("Seçilenleri sil"), ! selected.empty(), false, [this] { deleteSelected(); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    void commit()
    {
        auto fresh = std::make_shared<MidiData> (data);
        fresh->sort();
        shown = fresh;
        if (host.commit) host.commit (fresh);
        repaint();
    }

    void reload()
    {
        if (const auto clip = host.get ? host.get() : std::nullopt; clip.has_value() && clip->midi != nullptr)
        {
            data = *clip->midi;
            shown = clip->midi;
            leftBeat = juce::jmax (0.0, clip->offset * bpmNow() / 60.0 - 0.5);
        }
    }

    void startPreview (int pitch)
    {
        stopPreview();
        if (host.channel) host.engine->liveTarget = host.channel();
        pressedKey = pitch;
        host.engine->uiMidi.addMessageToQueue (juce::MidiMessage::noteOn (1, pitch, lastVel).withTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001));
        repaint (keyArea());
    }

    void stopPreview()
    {
        if (pressedKey < 0) return;
        host.engine->uiMidi.addMessageToQueue (juce::MidiMessage::noteOff (1, pressedKey).withTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001));
        pressedKey = -1;
        repaint (keyArea());
    }

    void timerCallback() override
    {
        if (drag == Drag::none) // undo (or another view) changed the notes
            if (const auto clip = host.get ? host.get() : std::nullopt; clip.has_value() && clip->midi != shown && clip->midi != nullptr)
            {
                data = *clip->midi;
                shown = clip->midi;
                selected.clear();
            }
        if (host.engine->playing) repaint (noteArea().withHeight (noteArea().getHeight() + velH));

        // Loop: while playing, past the region's end jumps back to its start
        if (loop.getToggleState() && host.engine->playing)
            if (const auto clip = host.get ? host.get() : std::nullopt; clip.has_value())
                if (const double pos = host.engine->position.load(); pos >= clip->end() - 0.01 || pos < clip->start - 0.5)
                    host.engine->locate (clip->start);
    }

    MidiHost host;
    MidiData data, before;
    std::shared_ptr<const MidiData> shown;
    std::set<int> selected, kept;
    std::vector<MidiNote> clipboard;
    juce::ComboBox grid;
    juce::ToggleButton snap;
    juce::TextButton quantize { "Quantize (Q)" };
    juce::ComboBox scaleRoot, scaleMode;
    juce::ToggleButton loop;
    Drag drag = Drag::none;
    juce::Rectangle<int> boxRect;
    double ppb = 80.0, leftBeat = 0.0, downBeat = 0.0;
    int topPitch = 84, keyH = 12, downPitch = 60, pressedKey = -1;
    float lastVel = 0.8f;
    bool dirty = false, copying = false;
};
