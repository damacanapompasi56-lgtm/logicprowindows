#pragma once
#include "Doc.h"

inline juce::Colour autoColour (int mode)
{
    static const juce::uint32 cols[] { 0xff2c303a, 0xff3d8f5a, 0xffc9892f, 0xffc9892f, 0xffc23b3b };
    return juce::Colour (cols[juce::jlimit (0, 4, mode)]);
}

// Off / Read / Touch / Latch / Write for one channel's faders and plug-in knobs
inline void showAutoMenu (Engine& e, Doc& d, Channel& c, juce::Component& target, std::function<void()> done)
{
    juce::PopupMenu m;
    for (int i = 0; i < 5; ++i)
        m.addItem (autoName (i), true, c.autoMode == i, [&e, &d, &c, i, done]
        {
            e.setAutoMode (c, i);
            d.touch();
            done();
        });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

// the Tracks area: one row per track with its regions, an optional automation lane under each row.
// click a region = select, drag = move, Ctrl-drag = copy, Cut tool = split, S = split at the playhead,
// Del = delete, Ctrl+C / Ctrl+V / Ctrl+D = copy / paste at the playhead / duplicate.
// lane: click = add a point, drag = move it, right-click = delete it, Shift-drag = draw a curve
class Timeline : public juce::Component, public juce::FileDragAndDropTarget, private juce::ScrollBar::Listener
{
public:
    enum Tool { pointer, scissors };
    std::function<void (double)> onZoom; // pixels per second changed from inside (Ctrl+wheel)

    Timeline (Engine& e, Doc& d) : engine (e), doc (d), hbar (false), vbar (true)
    {
        addAndMakeVisible (headers);
        addAndMakeVisible (hbar);
        addAndMakeVisible (vbar);
        hbar.setAutoHide (false);
        vbar.setAutoHide (false);
        vbar.setSingleStepSize (24.0);
        hbar.addListener (this);
        vbar.addListener (this);
    }

    ~Timeline() override
    {
        hbar.removeListener (this);
        vbar.removeListener (this);
    }

    double getZoom() const { return pps; }

    void setZoom (double v)
    {
        pps = juce::jlimit (4.0, 800.0, v);
        updateScroll();
        repaint();
        if (onZoom) onZoom (pps);
    }

    void setSnap (int division) { snapDiv = division; } // 0 off, -1 bar, else 1/division note

    void setTool (Tool t)
    {
        tool = t;
        setMouseCursor (t == scissors ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
    }

    // drop the views before the channels they point to go away
    void clear()
    {
        drag = {};
        rows.clear();
        selected = 0;
        focus = nullptr;
    }

    void rebuild()
    {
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

        Row* r = nullptr;
        size_t i = 0;
        if (! find (selected, r, i)) selected = 0;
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
        if (engine.playing && (px > headW + areaW() - 24 || px < headW))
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

    bool handleKey (const juce::KeyPress& k)
    {
        static constexpr int cmd = juce::ModifierKeys::commandModifier;

        if (k == juce::KeyPress (juce::KeyPress::deleteKey) || k == juce::KeyPress (juce::KeyPress::backspaceKey))
            deleteSelected();
        else if (k == juce::KeyPress ('s'))
            splitAtPlayhead();
        else if (k == juce::KeyPress ('c', cmd, 0))
            copySelected();
        else if (k == juce::KeyPress ('v', cmd, 0))
            pasteAtPlayhead();
        else if (k == juce::KeyPress ('d', cmd, 0))
            duplicateSelected();
        else if (k == juce::KeyPress (juce::KeyPress::homeKey))
            engine.locate (0.0);
        else
            return false;
        return true;
    }

    // asks for audio files and puts them on the selected track at the playhead
    void importDialog() { importAt (engine.position); }

    void resized() override
    {
        headers.setBounds (0, rulerH, headW, getHeight() - rulerH - sb);
        vbar.setBounds (getWidth() - sb, rulerH, sb, getHeight() - rulerH - sb);
        hbar.setBounds (headW, getHeight() - sb, getWidth() - headW - sb, sb);
        updateScroll();
        placeHeaders();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        const auto cb = g.getClipBounds();

        g.setColour (theme::panel);
        g.fillRect (0, 0, getWidth(), rulerH);
        {
            juce::Graphics::ScopedSaveState ss (g);
            if (g.reduceClipRegion (headW, 0, areaW(), rulerH))
            {
                g.setFont (juce::Font (juce::FontOptions (11.0f)));
                drawGrid (g, juce::Rectangle<int> (headW, 0, areaW(), rulerH).getIntersection (cb), true);
            }
        }
        {
            juce::Graphics::ScopedSaveState ss (g);
            if (g.reduceClipRegion (headW, rulerH, areaW(), areaH()))
                paintTracks (g);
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

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = {};
        if (e.x < headW || e.x >= headW + areaW()) return;

        if (e.y < rulerH)
        {
            drag.kind = Drag::ruler;
            engine.locate (juce::jmax (0.0, tOf (e.x)));
            repaint();
            return;
        }

        if (e.y >= rulerH + areaH()) return;

        auto* r = rowAtY (e.y);
        if (r == nullptr)
        {
            selected = 0;
            repaint();
            return;
        }

        focus = r->ch;
        if (r->open && e.y >= rulerH + r->y - scrollY + trackH)
        {
            laneDown (*r, e);
            return;
        }

        const Clip* c = clipAt (*r, e.x);
        if (c != nullptr) selected = c->id;
        else if (! e.mods.isPopupMenu()) selected = 0;

        if (e.mods.isPopupMenu())
        {
            showMenu (c != nullptr, juce::jmax (0.0, snap (tOf (e.x))));
            repaint();
            return;
        }

        if (c == nullptr) { repaint(); return; }

        if (tool == scissors)
        {
            splitAt (*r, c->id, snap (tOf (e.x)));
            return;
        }

        drag.kind = Drag::clip;
        drag.id = c->id;
        drag.from = drag.to = r;
        drag.grab = tOf (e.x) - c->start;
        drag.start = c->start;
        drag.copy = e.mods.isCommandDown();
        drag.downX = e.x;
        drag.downY = e.y;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        switch (drag.kind)
        {
            case Drag::ruler:
                engine.locate (juce::jmax (0.0, tOf (e.x)));
                break;

            case Drag::clip:
                if (! drag.moved && std::abs (e.x - drag.downX) + std::abs (e.y - drag.downY) < 4) break;
                drag.moved = true;
                drag.start = juce::jmax (0.0, snap (tOf (e.x) - drag.grab));
                if (auto* r = rowAtY (juce::jlimit (rulerH, rulerH + areaH() - 1, e.y))) drag.to = r;
                repaint();
                break;

            case Drag::point:
                pointDrag (e);
                break;

            default:
                break;
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag.kind == Drag::clip && drag.moved) commitMove();
        else if (drag.kind == Drag::point) commitPoints();
        drag = {};
        repaint();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            const double t = tOf (e.x);
            setZoom (pps * (w.deltaY > 0.0f ? 1.2 : 1.0 / 1.2));
            viewStart = juce::jmax (0.0, t - (e.x - headW) / pps);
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
        return files.size() > 0 && juce::File (files[0]).hasFileExtension ("wav;mp3;flac");
    }

    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        auto* r = rowAtY (y);
        if (r == nullptr && ! rows.isEmpty()) r = rows[0];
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
    static constexpr int headW = 190, rulerH = 26, trackH = 76, laneH = 84, sb = 10;

    struct Row;

    // name, record arm, mute, solo, automation mode and lane for one track
    struct Header : juce::Component
    {
        Header (Timeline& t, Channel& c) : owner (t), ch (c)
        {
            name.setText (c.name, juce::dontSendNotification);
            name.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (name);

            arm.setColour (juce::TextButton::buttonOnColourId, theme::rec);
            mute.setColour (juce::TextButton::buttonOnColourId, theme::mute);
            solo.setColour (juce::TextButton::buttonOnColourId, theme::solo);
            show.setColour (juce::TextButton::buttonOnColourId, theme::accent);
            arm.setTooltip ("Record enable");
            show.setTooltip ("Show automation lane");
            mode.setTooltip ("Automation mode");
            lane.setTooltip ("Automation lane: volume, pan or a plug-in parameter");

            for (auto* b : { &arm, &mute, &solo, &show })
                b->setClickingTogglesState (true);
            for (auto* b : { &arm, &mute, &solo, &show, &mode, &lane })
            {
                b->setWantsKeyboardFocus (false);
                addAndMakeVisible (b);
            }

            arm.onClick = [this] { ch.armed = arm.getToggleState(); };
            mute.onClick = [this] { owner.doc.flag (ch.mute, mute.getToggleState()); };
            solo.onClick = [this] { owner.doc.flag (ch.solo, solo.getToggleState()); };
            show.onClick = [this] { owner.setOpen (ch, show.getToggleState()); };
            mode.onClick = [this]
            {
                juce::Component::SafePointer<Header> safe (this);
                showAutoMenu (owner.engine, owner.doc, ch, mode, [safe] { if (safe != nullptr) safe->sync(); });
            };
            lane.onClick = [this] { owner.pickLane (ch, lane); };
        }

        void sync()
        {
            arm.setToggleState (ch.armed, juce::dontSendNotification);
            mute.setToggleState (ch.mute, juce::dontSendNotification);
            solo.setToggleState (ch.solo, juce::dontSendNotification);
            const int m = ch.autoMode;
            mode.setButtonText (autoName (m));
            mode.setColour (juce::TextButton::buttonColourId, autoColour (m));
            if (auto* r = owner.rowFor (&ch))
            {
                lane.setButtonText (r->laneName);
                show.setToggleState (r->open, juce::dontSendNotification);
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (theme::panel);
            g.fillRect (getLocalBounds().withTrimmedBottom (1));
            g.setColour (ch.colour);
            g.fillRect (0, 0, 4, getHeight() - 1);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (6, 4).withTrimmedLeft (4);
            auto top = r.removeFromTop (24);
            solo.setBounds (top.removeFromRight (26).reduced (1, 0));
            mute.setBounds (top.removeFromRight (26).reduced (1, 0));
            arm.setBounds (top.removeFromRight (26).reduced (1, 0));
            name.setBounds (top);

            r.removeFromTop (4);
            auto row = r.removeFromTop (24);
            show.setBounds (row.removeFromRight (26).reduced (1, 0));
            mode.setBounds (row.removeFromLeft (56).reduced (1, 0));
            lane.setBounds (row.reduced (1, 0));
        }

        void mouseDown (const juce::MouseEvent&) override { owner.focus = &ch; }

        Timeline& owner;
        Channel& ch;
        juce::Label name;
        juce::TextButton arm { "R" }, mute { "M" }, solo { "S" }, show { "A" }, mode { "Off" }, lane { "Volume" };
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
        enum Kind { none, ruler, clip, point } kind = none;
        Row *from = nullptr, *to = nullptr;
        int id = 0, downX = 0, downY = 0, index = -1;
        double grab = 0.0, start = 0.0, lastT = 0.0;
        bool copy = false, moved = false, freehand = false;
    };

    // --- geometry ---

    int areaW() const { return getWidth() - headW - sb; }
    int areaH() const { return getHeight() - rulerH - sb; }
    int xOf (double t) const { return headW + (int) std::lround ((t - viewStart) * pps); }
    double tOf (int x) const { return viewStart + (double) (x - headW) / pps; }

    double snapStep() const
    {
        if (snapDiv == 0) return 0.0;
        if (snapDiv < 0) return engine.beatSeconds() * engine.beats.load();
        return 60.0 / engine.bpm * 4.0 / snapDiv;
    }

    double snap (double t) const
    {
        const double s = snapStep();
        return s > 0.0 ? std::round (t / s) * s : t;
    }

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
            const int top = rulerH + r->y - scrollY;
            if (y >= top && y < top + r->h) return r;
        }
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

    juce::Rectangle<int> clipRect (int top, const Clip& c) const
    {
        return { xOf (c.start), top + 3, juce::jmax (2, (int) std::lround (c.length * pps)), trackH - 7 };
    }

    juce::Rectangle<int> laneBox (const Row& r) const
    {
        return { headW, rulerH + r.y - scrollY + trackH, areaW(), laneH - 2 };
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
            r->h = trackH + (r->open ? laneH : 0);
            y += r->h;
        }
        contentH = y;
        updateScroll();
        placeHeaders();
    }

    void placeHeaders()
    {
        for (auto* r : rows)
            if (r->header != nullptr) r->header->setBounds (0, r->y - scrollY, headW, r->h);
    }

    void updateScroll()
    {
        scrollY = juce::jlimit (0, juce::jmax (0, contentH - areaH()), scrollY);
        vbar.setRangeLimits (0.0, (double) juce::jmax (contentH, areaH()), juce::dontSendNotification);
        vbar.setCurrentRange ((double) scrollY, (double) areaH(), juce::dontSendNotification);

        const double visible = juce::jmax (1, areaW()) / pps;
        const double total = juce::jmax (60.0, engine.lengthSeconds() + visible);
        viewStart = juce::jlimit (0.0, juce::jmax (0.0, total - visible), viewStart);
        hbar.setRangeLimits (0.0, total, juce::dontSendNotification);
        hbar.setCurrentRange (viewStart, visible, juce::dontSendNotification);
    }

    void scrollBarMoved (juce::ScrollBar* bar, double start) override
    {
        if (bar == &hbar) viewStart = start;
        else scrollY = (int) start;
        placeHeaders();
        repaint();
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
        for (int i = 0; i < Channel::numInserts; ++i)
            if (auto& slot = c.inserts[i]; slot != nullptr && slot->plugin != nullptr)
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

    // --- regions ---

    void commit (Row& r, std::vector<Clip> list)
    {
        Doc::Lists lists;
        lists.emplace_back (r.ch, std::move (list));
        doc.setClipLists (engine, std::move (lists));
        reloadClips();
    }

    void commitMove()
    {
        auto* from = drag.from;
        auto* to = drag.to;
        auto src = from->clips;
        auto it = std::find_if (src.begin(), src.end(), [id = drag.id] (const Clip& c) { return c.id == id; });
        if (it == src.end()) return;
        if (! drag.copy && from == to && std::abs (drag.start - it->start) < 1.0e-9) return;

        Clip moved = *it;
        moved.start = drag.start;
        int newId = drag.id;

        Doc::Lists lists;
        if (drag.copy)
        {
            moved.id = newId = engine.nextId();
            auto list = to->clips;
            list.push_back (moved);
            lists.emplace_back (to->ch, std::move (list));
        }
        else if (from == to)
        {
            *it = moved;
            lists.emplace_back (from->ch, std::move (src));
        }
        else
        {
            src.erase (it);
            auto list = to->clips;
            list.push_back (moved);
            lists.emplace_back (from->ch, std::move (src));
            lists.emplace_back (to->ch, std::move (list));
        }

        doc.setClipLists (engine, std::move (lists));
        reloadClips();
        selected = newId;
        focus = to->ch;
    }

    void splitAt (Row& r, int id, double t)
    {
        auto list = r.clips;
        if (splitClip (list, id, t, engine.nextId())) commit (r, std::move (list));
    }

    void splitAtPlayhead()
    {
        Row* r = nullptr;
        size_t i = 0;
        if (find (selected, r, i)) splitAt (*r, selected, engine.position);
    }

    void deleteSelected()
    {
        Row* r = nullptr;
        size_t i = 0;
        if (! find (selected, r, i)) return;

        auto list = r->clips;
        list.erase (list.begin() + (std::ptrdiff_t) i);
        selected = 0;
        commit (*r, std::move (list));
    }

    void copySelected()
    {
        Row* r = nullptr;
        size_t i = 0;
        if (! find (selected, r, i)) return;
        clipboard = r->clips[i];
        hasClip = true;
    }

    void pasteAtPlayhead()
    {
        auto* r = rowFor (focus);
        if (! hasClip || r == nullptr) return;

        auto clip = clipboard;
        clip.id = engine.nextId();
        clip.start = engine.position;
        auto list = r->clips;
        list.push_back (clip);
        selected = clip.id;
        commit (*r, std::move (list));
    }

    void duplicateSelected()
    {
        Row* r = nullptr;
        size_t i = 0;
        if (! find (selected, r, i)) return;

        auto clip = r->clips[i];
        clip.id = engine.nextId();
        clip.start = clip.end();
        auto list = r->clips;
        list.push_back (clip);
        selected = clip.id;
        commit (*r, std::move (list));
    }

    void showMenu (bool onClip, double at)
    {
        juce::PopupMenu m;
        if (onClip)
        {
            m.addItem ("Split at Playhead (S)", [this] { splitAtPlayhead(); });
            m.addItem ("Copy (Ctrl+C)", [this] { copySelected(); });
            m.addItem ("Duplicate (Ctrl+D)", [this] { duplicateSelected(); });
            m.addItem ("Delete (Del)", [this] { deleteSelected(); });
        }
        else
        {
            m.addItem ("Import Audio Here...", [this, at] { importAt (at); });
            m.addItem ("Paste at Playhead (Ctrl+V)", hasClip, false, [this] { pasteAtPlayhead(); });
        }
        m.showMenuAsync (juce::PopupMenu::Options());
    }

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

    void paintTracks (juce::Graphics& g)
    {
        const auto cb = g.getClipBounds();

        for (auto* r : rows)
        {
            const int top = rulerH + r->y - scrollY;
            if (top >= cb.getBottom() || top + r->h <= cb.getY()) continue;
            g.setColour (theme::panel.withAlpha (0.45f));
            g.fillRect (headW, top, areaW(), trackH - 1);
        }

        drawGrid (g, cb, false);

        for (auto* r : rows)
        {
            const int top = rulerH + r->y - scrollY;
            if (top >= cb.getBottom() || top + r->h <= cb.getY()) continue;

            for (auto& c : r->clips)
            {
                const bool ghost = drag.kind == Drag::clip && drag.moved && ! drag.copy && c.id == drag.id;
                const auto rc = clipRect (top, c);
                if (rc.intersects (cb)) paintClip (g, *r->ch, c, rc, cb, c.id == selected, ghost ? 0.35f : 1.0f);
            }

            if (r->open) paintLane (g, *r, cb);
        }

        if (drag.kind == Drag::clip && drag.moved && drag.to != nullptr)
        {
            Row* from = nullptr;
            size_t i = 0;
            if (find (drag.id, from, i))
            {
                Clip c = from->clips[i];
                c.start = drag.start;
                paintClip (g, *drag.to->ch, c, clipRect (rulerH + drag.to->y - scrollY, c), cb, true, 0.8f);
            }
        }
    }

    void paintClip (juce::Graphics& g, const Channel& ch, const Clip& c, juce::Rectangle<int> rc,
                    juce::Rectangle<int> cb, bool sel, float alpha) const
    {
        g.setColour (ch.colour.withAlpha ((sel ? 0.55f : 0.35f) * alpha));
        g.fillRoundedRectangle (rc.toFloat(), 4.0f);
        drawWave (g, c, rc, cb, alpha);

        g.setColour (sel ? juce::Colours::white.withAlpha (alpha) : ch.colour.withAlpha (0.9f * alpha));
        g.drawRoundedRectangle (rc.toFloat().reduced (0.5f), 4.0f, sel ? 2.0f : 1.0f);

        g.setColour (theme::text.withAlpha (alpha));
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText (c.src->name, rc.reduced (5, 2).removeFromTop (14), juce::Justification::topLeft, true);
    }

    // shortcut: about 24 samples per pixel column are looked at, so the peaks are approximate
    void drawWave (juce::Graphics& g, const Clip& c, juce::Rectangle<int> rc, juce::Rectangle<int> cb, float alpha) const
    {
        const auto& a = c.src->audio;
        const int len = a.getNumSamples();
        if (len < 2) return;

        const float* l = a.getReadPointer (0);
        const float* r = a.getReadPointer (1);
        const auto wave = rc.withTrimmedTop (14).reduced (0, 2);
        const float mid = (float) wave.getCentreY(), half = (float) wave.getHeight() * 0.5f;
        const int x0 = juce::jmax (rc.getX(), cb.getX()), x1 = juce::jmin (rc.getRight(), cb.getRight());

        g.setColour (juce::Colours::white.withAlpha (0.55f * alpha));
        for (int x = x0; x < x1; ++x)
        {
            const double s0 = (c.offset + (double) (x - rc.getX()) / pps) * c.src->rate;
            const double s1 = (c.offset + (double) (x + 1 - rc.getX()) / pps) * c.src->rate;
            const int i0 = (int) juce::jlimit (0.0, (double) (len - 1), s0);
            const int i1 = (int) juce::jlimit ((double) (i0 + 1), (double) len, std::ceil (s1));
            const int step = juce::jmax (1, (i1 - i0) / 24);

            float lo = 0.0f, hi = 0.0f;
            for (int i = i0; i < i1; i += step)
            {
                lo = juce::jmin (lo, l[i], r[i]);
                hi = juce::jmax (hi, l[i], r[i]);
            }
            g.fillRect ((float) x, mid - hi * half, 1.0f, juce::jmax (1.0f, (hi - lo) * half));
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
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText (r.laneName, box.getX() + 6, box.getY() + 1, 300, 14, juce::Justification::centredLeft, false);
        if (r.pts.empty())
            g.drawText ("Click to add points, Shift+drag to draw", box, juce::Justification::centred, false);
    }

    Engine& engine;
    Doc& doc;
    juce::ScrollBar hbar, vbar;
    juce::Component headers; // clips the track headers; before rows so they die first
    juce::OwnedArray<Row> rows;
    Drag drag;
    Tool tool = pointer;
    double pps = 80.0, viewStart = 0.0;
    int snapDiv = 4, scrollY = 0, contentH = 0, selected = 0, lastPlayX = -1000;
    Channel* focus = nullptr; // the track that import and paste go to
    Clip clipboard;
    bool hasClip = false;
    std::unique_ptr<juce::FileChooser> chooser;
};
