#pragma once
// the region side of Timeline: mouse, keys, context menu, editing and drawing. included at the end of Timeline.h.
// every change goes through change(), so it is one undo step

// --- selection, snap, editing core ---

inline bool Timeline::chosen (const Clip& c) const { return picked.count (c.id) > 0 && ! c.lock; }

inline std::vector<Clip> Timeline::selection (bool unlockedOnly) const
{
    std::vector<Clip> out;
    for (auto* r : rows)
        for (auto& c : r->clips)
            if (picked.count (c.id) > 0 && ! (unlockedOnly && c.lock)) out.push_back (c);
    return out;
}

inline void Timeline::prune()
{
    std::set<int> alive;
    for (auto* r : rows)
        for (auto& c : r->clips)
            if (picked.count (c.id) > 0) alive.insert (c.id);
    picked = std::move (alive);
}

inline double Timeline::gridStep() const // 1/16 while snap is off
{
    const double s = snapStep();
    return s > 0.0 ? s : 60.0 / engine.bpm / 4.0;
}

// Alt turns snap off while it is on, and on while it is off
inline bool Timeline::snapping (juce::ModifierKeys m) const { return (snapStep() > 0.0) != m.isAltDown(); }

inline double Timeline::snapped (double t, juce::ModifierKeys m) const
{
    return snapping (m) ? std::round (t / gridStep()) * gridStep() : t;
}

inline void Timeline::change (const std::function<bool (size_t, std::vector<Clip>&)>& f)
{
    Doc::Lists lists;
    for (int i = 0; i < rows.size(); ++i)
    {
        auto list = rows[i]->clips;
        if (f ((size_t) i, list)) lists.emplace_back (rows[i]->ch, std::move (list));
    }
    if (lists.empty()) return;
    doc.setClipLists (engine, std::move (lists));
    reloadClips();
    prune();
}

inline void Timeline::edit (const std::function<void (Clip&)>& f) // every selected, unlocked region
{
    change ([&] (size_t, std::vector<Clip>& list)
    {
        bool any = false;
        for (auto& c : list)
            if (chosen (c)) { f (c); any = true; }
        return any;
    });
}

// --- editing ---

inline bool Timeline::cutAt (std::vector<Clip>& list, int id, double t)
{
    const auto it = std::find_if (list.begin(), list.end(), [id] (const Clip& c) { return c.id == id; });
    if (it == list.end() || it->lock || t <= it->start + 1.0e-4 || t >= it->end() - 1.0e-4) return false;

    const auto parts = flattenLoop (list, id, [this] { return engine.nextId(); });
    for (int part : parts)
        if (splitClip (list, part, t, engine.nextId())) return true;
    return parts.size() > 1; // t was on a repeat boundary
}

inline void Timeline::splitSelected (double t)
{
    change ([&] (size_t, std::vector<Clip>& list)
    {
        bool any = false;
        for (int id : picked) any = cutAt (list, id, t) || any;
        return any;
    });
}

// per track: joins the selected regions (one selected: with the next). neighbouring pieces of one take merge back
// without new audio; anything else is rendered into a new file
inline void Timeline::joinSelected()
{
    const bool single = picked.size() == 1;
    std::set<int> made;
    change ([&] (size_t, std::vector<Clip>& list)
    {
        std::sort (list.begin(), list.end(), [] (const Clip& a, const Clip& b) { return a.start < b.start; });
        std::vector<Clip> parts;
        for (size_t i = 0; i < list.size(); ++i)
            if (chosen (list[i]) || (single && i > 0 && chosen (list[i - 1]) && ! list[i].lock))
                parts.push_back (list[i]);
        if (parts.size() < 2) return false;

        auto seamless = [] (const Clip& a, const Clip& b)
        {
            return a.original() == b.original() && a.reverse == b.reverse && a.stretch == b.stretch && a.semis == b.semis
                && a.gainDb == b.gainDb && a.mute == b.mute && ! a.looped() && ! b.looped()
                && std::abs (a.end() - b.start) < 1.0e-4 && std::abs (a.offset + a.length - b.offset) < 1.0e-4;
        };

        Clip joined = parts.front();
        bool merge = true;
        for (size_t i = 1; i < parts.size(); ++i) merge = merge && seamless (parts[i - 1], parts[i]);

        if (merge)
        {
            joined.length = parts.back().end() - joined.start;
            joined.fadeOut = parts.back().fadeOut;
            joined.curveOut = parts.back().curveOut;
        }
        else
        {
            double to = 0.0;
            for (auto& p : parts) to = juce::jmax (to, p.end());
            const double rate = joined.src->rate;
            auto src = engine.writeNewSource (renderClips (parts, joined.start, to, rate), rate, joined.title() + " join");
            if (src == nullptr) { writeFailed(); return false; }

            Clip fresh = engine.makeClip (src, joined.start);
            fresh.colour = joined.colour;
            joined = fresh;
        }

        for (auto& p : parts)
            list.erase (std::remove_if (list.begin(), list.end(), [&p] (const Clip& c) { return c.id == p.id; }), list.end());
        list.push_back (joined);
        made.insert (joined.id);
        return true;
    });
    if (! made.empty()) picked = made;
    repaint();
}

inline void Timeline::deleteSelected()
{
    change ([this] (size_t, std::vector<Clip>& list)
    {
        const auto before = list.size();
        list.erase (std::remove_if (list.begin(), list.end(), [this] (const Clip& c) { return chosen (c); }), list.end());
        return list.size() != before;
    });
}

inline void Timeline::copySelected()
{
    int top = -1;
    double first = 1.0e12;
    std::vector<std::pair<int, Clip>> found;
    for (int i = 0; i < rows.size(); ++i)
        for (auto& c : rows[i]->clips)
            if (picked.count (c.id) > 0)
            {
                if (top < 0) top = i;
                first = juce::jmin (first, c.start);
                found.emplace_back (i - top, c);
            }
    if (found.empty()) return;
    for (auto& f : found) f.second.start -= first;
    clipboard = std::move (found);
}

inline void Timeline::pasteAtPlayhead()
{
    auto* target = rowFor (focus);
    if (clipboard.empty() || target == nullptr) return;

    const int base = rows.indexOf (target);
    const double at = engine.position;
    std::set<int> made;
    change ([&] (size_t row, std::vector<Clip>& list)
    {
        bool any = false;
        for (auto& [down, clip] : clipboard)
            if (juce::jmin (base + down, rows.size() - 1) == (int) row)
            {
                Clip c = clip;
                c.id = engine.nextId();
                c.start += at;
                c.lock = false;
                list.push_back (c);
                made.insert (c.id);
                any = true;
            }
        return any;
    });
    picked = made;
    repaint();
}

inline void Timeline::duplicateSelected() // the copies follow the selection
{
    double first = 1.0e12, last = 0.0;
    for (auto& c : selection (false))
    {
        first = juce::jmin (first, c.start);
        last = juce::jmax (last, c.end());
    }

    std::set<int> made;
    change ([&] (size_t, std::vector<Clip>& list)
    {
        std::vector<Clip> copies;
        for (auto& c : list)
            if (picked.count (c.id) > 0)
            {
                Clip d = c;
                d.id = engine.nextId();
                d.start += last - first;
                d.lock = false;
                copies.push_back (d);
                made.insert (d.id);
            }
        list.insert (list.end(), copies.begin(), copies.end());
        return ! copies.empty();
    });
    if (! made.empty()) picked = made;
    repaint();
}

inline void Timeline::setLock (bool on)
{
    change ([&] (size_t, std::vector<Clip>& list)
    {
        bool any = false;
        for (auto& c : list)
            if (picked.count (c.id) > 0 && c.lock != on) { c.lock = on; any = true; }
        return any;
    });
}

// a looped region repeats up to the next region on its track, or four times
inline void Timeline::setLoop (bool on)
{
    change ([&] (size_t, std::vector<Clip>& list)
    {
        bool any = false;
        for (auto& c : list)
        {
            if (! chosen (c)) continue;
            double to = c.start + 4.0 * c.length;
            for (auto& o : list)
                if (o.id != c.id && o.start >= c.start + c.length - 1.0e-6) to = juce::jmin (to, o.start);
            c.span = on ? juce::jmax (c.length, to - c.start) : 0.0;
            any = true;
        }
        return any;
    });
}

// --- audio ---

// the region's own audio without gain, fades, loop or mute, placed at 0
inline Clip Timeline::dry (Clip c)
{
    c.start = c.span = c.fadeIn = c.fadeOut = 0.0;
    c.gainDb = 0.0f;
    c.mute = false;
    return c;
}

inline void Timeline::reverseSelected()
{
    edit ([this] (Clip& c)
    {
        c.offset = juce::jmax (0.0, c.src->seconds() - c.offset - c.length); // the same audio, seen from the other end
        c.reverse = ! c.reverse;
        std::swap (c.fadeIn, c.fadeOut);
        std::swap (c.curveIn, c.curveOut);
        engine.conform (c);
    });
}

inline void Timeline::normaliseSelected() // region gain so that the peak is -0.1 dBFS
{
    edit ([] (Clip& c)
    {
        const auto audio = renderClips ({ dry (c) }, 0.0, c.length, c.src->rate);
        const float peak = audio.getMagnitude (0, audio.getNumSamples());
        if (peak > 1.0e-5f) c.gainDb = -0.1f - juce::Decibels::gainToDecibels (peak);
    });
}

inline void Timeline::setStretch (Clip& c, double to)
{
    to = juce::jlimit (0.25, 4.0, to);
    const double k = to / c.stretch;
    c.offset *= k;
    c.length *= k;
    c.span *= k;
    c.fadeIn *= k;
    c.fadeOut *= k;
    c.stretch = to;
    engine.conform (c);
}

// touching or overlapping neighbours get matching equal-power fades; touching ones first get up to 50 ms of overlap
inline void Timeline::crossfadeSelected()
{
    bool done = false;
    change ([&] (size_t, std::vector<Clip>& list)
    {
        std::sort (list.begin(), list.end(), [] (const Clip& a, const Clip& b) { return a.start < b.start; });
        bool any = false;
        for (size_t i = 0; i + 1 < list.size(); ++i)
        {
            auto &a = list[i], &b = list[i + 1];
            if (! (chosen (a) || chosen (b)) || a.lock || b.lock || a.looped() || b.looped()) continue;
            double over = a.end() - b.start;
            if (over < -0.001 || b.end() <= a.end()) continue;

            if (over < 0.001)
            {
                double x = juce::jmin (0.05, a.src->seconds() - a.offset - a.length, b.length * 0.5);
                if (x > 0.001) a.length += x;
                else
                {
                    x = juce::jmin (0.05, b.offset, a.length * 0.5);
                    if (x <= 0.001) continue;
                    b.start -= x;
                    b.offset -= x;
                    b.length += x;
                }
                over = a.end() - b.start;
            }
            a.fadeOut = b.fadeIn = over;
            a.curveOut = b.curveIn = 1;
            any = done = true;
        }
        return any;
    });
    if (! done)
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Crossfade",
                                                "Needs two regions on one track that overlap, or touch with spare audio.");
}

inline void Timeline::writeFailed()
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Audio file", "Cannot write the new file.");
}

// everything = Bounce in Place: gain, fades, loop and processing are printed into a clean region.
// otherwise Convert to New Sample File: only the audio goes to the file, the region settings stay editable.
// track inserts are not printed, they keep running live
inline void Timeline::renderSelected (bool everything)
{
    change ([&] (size_t, std::vector<Clip>& list)
    {
        bool any = false;
        for (auto& c : list)
        {
            if (! chosen (c)) continue;
            Clip in = everything ? c : dry (c);
            in.start = 0.0;
            in.mute = false;
            const double rate = c.src->rate;
            auto src = engine.writeNewSource (renderClips ({ in }, 0.0, in.total(), rate), rate,
                                              c.title() + (everything ? " bip" : " new"));
            if (src == nullptr) { writeFailed(); continue; }

            Clip out = c;
            out.src = src;
            out.orig = nullptr;
            out.offset = 0.0;
            out.name = {};
            out.reverse = false;
            out.stretch = 1.0;
            out.semis = 0.0f;
            if (everything)
            {
                out.length = c.total();
                out.span = out.fadeIn = out.fadeOut = 0.0;
                out.gainDb = 0.0f;
            }
            c = out;
            any = true;
        }
        return any;
    });
}

// --- timing ---

inline void Timeline::snapSelected()
{
    edit ([this] (Clip& c) { c.start = juce::jmax (0.0, std::round (c.start / gridStep()) * gridStep()); });
}

inline void Timeline::fitToBar()
{
    const double bar = engine.beatSeconds() * engine.beats.load();
    edit ([this, bar] (Clip& c)
    {
        const double target = juce::jmax (1.0, std::round (c.length / bar)) * bar;
        setStretch (c, c.stretch * target / c.length);
    });
}

// cuts each region at its transients and moves every slice so that its transient sits on the grid
inline void Timeline::quantiseSelected (int division)
{
    const double step = 60.0 / engine.bpm * 4.0 / division, pre = 0.005, fade = 0.003;
    std::set<int> made;
    const std::function<int()> newId = [this] { return engine.nextId(); }; // outside the lambda below: MSVC rejects it there
    change ([&] (size_t, std::vector<Clip>& list)
    {
        std::vector<int> ids;
        for (auto& c : list)
            if (chosen (c)) ids.push_back (c.id);

        bool any = false;
        for (int id : ids)
            for (int part : flattenLoop (list, id, newId))
            {
                const auto it = std::find_if (list.begin(), list.end(), [part] (const Clip& c) { return c.id == part; });
                const Clip c = *it;
                const auto hits = findTransients (*c.src, c.offset, c.offset + c.length);
                if (hits.empty()) continue;

                std::vector<double> cuts { 0.0 }, anchors { -1.0 };
                for (double h : hits)
                {
                    const double rel = h - c.offset;
                    if (rel - pre < 0.02) { anchors[0] = rel; continue; }
                    cuts.push_back (rel - pre);
                    anchors.push_back (rel);
                }

                std::vector<Clip> slices;
                for (size_t i = 0; i < cuts.size(); ++i)
                {
                    const bool last = i + 1 == cuts.size();
                    Clip s = c;
                    s.id = i == 0 ? c.id : newId();
                    s.offset = c.offset + cuts[i];
                    s.length = (last ? c.length : cuts[i + 1]) - cuts[i];
                    double shift = 0.0;
                    if (anchors[i] >= 0.0)
                        shift = std::round ((c.start + anchors[i]) / step) * step - (c.start + anchors[i]);
                    s.start = juce::jmax (0.0, c.start + cuts[i] + shift);
                    if (i > 0) { s.fadeIn = fade; s.curveIn = 0; }
                    if (! last) { s.fadeOut = fade; s.curveOut = 0; }
                    slices.push_back (s);
                }

                list.erase (it);
                std::sort (slices.begin(), slices.end(), [] (const Clip& a, const Clip& b) { return a.start < b.start; });
                for (size_t i = 0; i < slices.size(); ++i)
                {
                    auto& s = slices[i];
                    if (i + 1 < slices.size()) s.length = juce::jmin (s.length, slices[i + 1].start - s.start);
                    if (s.length > 0.001) { list.push_back (s); made.insert (s.id); }
                }
                any = true;
            }
        return any;
    });
    picked.insert (made.begin(), made.end());
    repaint();
}

// --- dialogs ---

inline void Timeline::ask (const juce::String& title, const std::function<void (juce::AlertWindow&)>& build,
                           std::function<void (juce::AlertWindow&)> apply)
{
    auto* w = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon, this);
    build (*w);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<Timeline> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, apply] (int r)
    {
        if (r == 1 && safe != nullptr) apply (*w);
    }), true);
}

inline void Timeline::renameDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Rename Region", [&] (juce::AlertWindow& w) { w.addTextEditor ("name", now[0].title(), "Name"); },
         [this] (juce::AlertWindow& w)
         {
             const auto name = w.getTextEditorContents ("name").trim();
             edit ([&name] (Clip& c) { c.name = name; });
         });
}

inline void Timeline::gainDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Region Gain", [&] (juce::AlertWindow& w) { w.addTextEditor ("db", juce::String (now[0].gainDb, 1), "Gain (dB)"); },
         [this] (juce::AlertWindow& w)
         {
             const float db = juce::jlimit (-60.0f, 24.0f, w.getTextEditorContents ("db").getFloatValue());
             edit ([db] (Clip& c) { c.gainDb = db; });
         });
}

inline void Timeline::fadeDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Fades", [&] (juce::AlertWindow& w)
         {
             const auto& c = now[0];
             w.addTextEditor ("in", juce::String (juce::roundToInt (c.fadeIn * 1000.0)), "Fade In (ms)");
             w.addComboBox ("inCurve", fadeCurves, "Fade In curve");
             w.addTextEditor ("out", juce::String (juce::roundToInt (c.fadeOut * 1000.0)), "Fade Out (ms)");
             w.addComboBox ("outCurve", fadeCurves, "Fade Out curve");
             w.getComboBoxComponent ("inCurve")->setSelectedItemIndex (c.curveIn);
             w.getComboBoxComponent ("outCurve")->setSelectedItemIndex (c.curveOut);
         },
         [this] (juce::AlertWindow& w)
         {
             const double in = w.getTextEditorContents ("in").getDoubleValue() / 1000.0,
                          out = w.getTextEditorContents ("out").getDoubleValue() / 1000.0;
             const int inCurve = w.getComboBoxComponent ("inCurve")->getSelectedItemIndex(),
                       outCurve = w.getComboBoxComponent ("outCurve")->getSelectedItemIndex();
             edit ([=] (Clip& c)
             {
                 c.fadeIn = juce::jlimit (0.0, c.total(), in);
                 c.fadeOut = juce::jlimit (0.0, c.total(), out);
                 c.curveIn = inCurve;
                 c.curveOut = outCurve;
             });
         });
}

inline void Timeline::transposeDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Transpose", [&] (juce::AlertWindow& w)
         {
             const int semi = (int) now[0].semis;
             w.addTextEditor ("semi", juce::String (semi), "Semitones (-24..24)");
             w.addTextEditor ("cents", juce::String (juce::roundToInt ((now[0].semis - (float) semi) * 100.0f)), "Cents");
         },
         [this] (juce::AlertWindow& w)
         {
             const float semis = juce::jlimit (-24.0f, 24.0f, w.getTextEditorContents ("semi").getFloatValue()
                                                                  + w.getTextEditorContents ("cents").getFloatValue() / 100.0f);
             edit ([this, semis] (Clip& c) { c.semis = semis; engine.conform (c); });
         });
}

inline void Timeline::stretchDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Time Stretch", [&] (juce::AlertWindow& w)
         {
             w.addTextEditor ("percent", juce::String (now[0].stretch * 100.0, 2), "Length % of original (25..400)");
         },
         [this] (juce::AlertWindow& w)
         {
             const double to = w.getTextEditorContents ("percent").getDoubleValue() / 100.0;
             if (to > 0.0) edit ([this, to] (Clip& c) { setStretch (c, to); });
         });
}

// stretches from the region's own tempo to the project tempo
inline void Timeline::tempoDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Fit to Project Tempo", [&] (juce::AlertWindow& w)
         {
             const double beats = engine.beats.load(), length = now[0].length;
             const double bars = juce::jmax (1.0, std::round (length / (engine.beatSeconds() * beats)));
             w.addTextEditor ("bpm", juce::String (bars * beats * 240.0 / (engine.unit.load() * length), 2),
                              "Region tempo (BPM, estimated from length)");
         },
         [this] (juce::AlertWindow& w)
         {
             const double bpm = w.getTextEditorContents ("bpm").getDoubleValue();
             if (bpm > 0.0) edit ([this, bpm] (Clip& c) { setStretch (c, c.stretch * bpm / engine.bpm); });
         });
}

// --- menu and keys ---

inline void Timeline::showMenu (bool onClip, double cursor)
{
    auto add = [] (juce::PopupMenu& menu, const juce::String& text, const juce::String& keys, std::function<void()> action,
                   bool enabled = true, bool ticked = false)
    {
        juce::PopupMenu::Item item (text);
        item.itemID = -1;
        item.shortcutKeyDescription = keys;
        item.action = std::move (action);
        item.isEnabled = enabled;
        item.isTicked = ticked;
        menu.addItem (std::move (item));
    };

    juce::PopupMenu grid;
    static const std::pair<const char*, int> grids[] { { "Off", 0 }, { "Bar", -1 }, { "1/4", 4 }, { "1/8", 8 },
                                                       { "1/16", 16 }, { "1/32", 32 } };
    for (int i = 0; i < 6; ++i)
        add (grid, grids[i].first, {}, [this, i] { if (onSnap) onSnap (i + 1); }, true, snapDiv == grids[i].second);

    juce::PopupMenu m;
    const auto all = selection (false);
    if (! onClip || all.empty())
    {
        add (m, "Import Audio Here...", {}, [this, cursor] { importAt (cursor); });
        add (m, "Paste at Playhead", "Ctrl+V", [this] { pasteAtPlayhead(); }, ! clipboard.empty());
        m.addSubMenu ("Snap Grid", grid);
        m.showMenuAsync (juce::PopupMenu::Options());
        return;
    }

    const Clip first = all.front();
    const bool can = ! selection (true).empty();

    static const std::pair<const char*, juce::uint32> palette[] {
        { "Track Colour", 0 }, { "Red", 0xffe5534b }, { "Orange", 0xffe8833a }, { "Yellow", 0xffe6d34a },
        { "Green", 0xff57c05a }, { "Teal", 0xff2ec4a6 }, { "Blue", 0xff4a90e2 }, { "Purple", 0xff9b6ddf },
        { "Pink", 0xffe56ba8 } };
    juce::PopupMenu colours;
    for (auto& [name, argb] : palette)
        add (colours, name, {}, [this, v = argb] { edit ([v] (Clip& c) { c.colour = juce::Colour (v); }); },
             true, first.colour.getARGB() == argb);

    juce::PopupMenu quantise;
    for (int d : { 4, 8, 16, 32 })
        add (quantise, "1/" + juce::String (d), {}, [this, d] { quantiseSelected (d); });

    m.addSectionHeader ("Edit");
    add (m, "Split at Playhead", "S", [this] { splitSelected (engine.position); }, can);
    add (m, "Split at Cursor", {}, [this, cursor] { splitSelected (cursor); }, can);
    add (m, "Join", "J", [this] { joinSelected(); }, can);
    add (m, "Copy", "Ctrl+C", [this] { copySelected(); });
    add (m, "Paste at Playhead", "Ctrl+V", [this] { pasteAtPlayhead(); }, ! clipboard.empty());
    add (m, "Duplicate", "Ctrl+D", [this] { duplicateSelected(); });
    add (m, "Delete", "Del", [this] { deleteSelected(); }, can);
    add (m, "Rename...", {}, [this] { renameDialog(); }, can);
    m.addSubMenu ("Region Colour", colours, can);
    add (m, "Mute", "M", [this, on = ! first.mute] { edit ([on] (Clip& c) { c.mute = on; }); }, can, first.mute);
    add (m, "Lock", {}, [this, on = ! first.lock] { setLock (on); }, true, first.lock);
    add (m, "Loop", "L", [this, on = ! first.looped()] { setLoop (on); }, can, first.looped());

    m.addSectionHeader ("Audio");
    add (m, "Reverse", {}, [this] { reverseSelected(); }, can, first.reverse);
    add (m, "Reverse Reverb...", {}, [this, first] { openReverse (first); }, all.size() == 1);
    add (m, "Event FX...", {}, [this, id = first.id] { openEventFx (id); }, all.size() == 1);
    add (m, "Normalize", {}, [this] { normaliseSelected(); }, can);
    add (m, "Region Gain...", {}, [this] { gainDialog(); }, can);
    add (m, "Fade In / Fade Out...", {}, [this] { fadeDialog(); }, can);
    add (m, "Crossfade", {}, [this] { crossfadeSelected(); }, can);
    add (m, "Transpose / Pitch...", {}, [this] { transposeDialog(); }, can);
    add (m, "Time Stretch...", {}, [this] { stretchDialog(); }, can);
    add (m, "Bounce in Place", {}, [this] { renderSelected (true); }, can);
    add (m, "Convert to New Sample File", {}, [this] { renderSelected (false); }, can);

    m.addSectionHeader ("Timing");
    add (m, "Snap Region to Grid", {}, [this] { snapSelected(); }, can);
    m.addSubMenu ("Quantize (Transients)", quantise, can);
    add (m, "Fit to Project Tempo (BPM)...", {}, [this] { tempoDialog(); }, can);
    add (m, "Fit Length to Bars", {}, [this] { fitToBar(); }, can);
    m.addSubMenu ("Snap Grid", grid);
    m.showMenuAsync (juce::PopupMenu::Options());
}

inline void Timeline::openEventFx (int id)
{
    Row* row = nullptr;
    size_t i = 0;
    if (library == nullptr || ! find (id, row, i)) return;

    const auto title = row->clips[i].title();
    auto run = engine.openFx (*row->ch, id);
    reloadClips();
    if (run != nullptr) showEventFx (engine, *library, doc, *run, title);
}

inline bool Timeline::handleKey (const juce::KeyPress& k)
{
    static constexpr int cmd = juce::ModifierKeys::commandModifier;
    const auto now = selection (true);

    if (k == juce::KeyPress (juce::KeyPress::deleteKey) || k == juce::KeyPress (juce::KeyPress::backspaceKey))
        deleteSelected();
    else if (k == juce::KeyPress ('s'))
        splitSelected (engine.position);
    else if (k == juce::KeyPress ('j'))
        joinSelected();
    else if (k == juce::KeyPress ('m'))
        edit ([on = ! now.empty() && ! now[0].mute] (Clip& c) { c.mute = on; });
    else if (k == juce::KeyPress ('l'))
        setLoop (! now.empty() && ! now[0].looped());
    else if (k == juce::KeyPress ('a', cmd, 0))
    {
        for (auto* r : rows)
            for (auto& c : r->clips) picked.insert (c.id);
        repaint();
    }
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

// --- mouse ---

inline void Timeline::mouseDown (const juce::MouseEvent& e)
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
        picked.clear();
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
    drag.from = drag.to = r;
    drag.downX = e.x;
    drag.downY = e.y;

    if (e.mods.isPopupMenu())
    {
        if (c != nullptr && picked.count (c->id) == 0) picked = { c->id };
        repaint();
        showMenu (c != nullptr, juce::jmax (0.0, snapped (tOf (e.x), e.mods)));
        return;
    }

    if (tool == scissors) // press, drag to the spot, release to cut
    {
        if (c == nullptr || c->lock) return;
        picked = { c->id };
        drag.kind = Drag::cutting;
        drag.id = c->id;
        drag.lastT = tOf (e.x);
        cutDrag (e);
        return;
    }

    if (c == nullptr) // rubber band
    {
        if (! e.mods.isShiftDown()) picked.clear();
        drag.kind = Drag::boxing;
        drag.kept = picked;
        repaint();
        return;
    }

    if (e.mods.isShiftDown())
    {
        if (picked.erase (c->id) == 0) picked.insert (c->id);
        repaint();
        return;
    }

    if (picked.count (c->id) == 0) picked = { c->id };
    if (! c->lock)
    {
        drag.kind = Drag::clip;
        drag.id = c->id;
        drag.grab = tOf (e.x) - c->start;
        drag.start = c->start;
        drag.copy = e.mods.isCommandDown();
    }
    repaint();
}

inline void Timeline::mouseDrag (const juce::MouseEvent& e)
{
    switch (drag.kind)
    {
        case Drag::ruler:
            engine.locate (juce::jmax (0.0, tOf (e.x)));
            break;

        case Drag::clip:
            if (! drag.moved && std::abs (e.x - drag.downX) + std::abs (e.y - drag.downY) < 4) break;
            drag.moved = true;
            drag.start = juce::jmax (0.0, snapped (tOf (e.x) - drag.grab, e.mods));
            if (auto* r = rowAtY (juce::jlimit (rulerH, rulerH + areaH() - 1, e.y))) drag.to = r;
            repaint();
            break;

        case Drag::cutting:
            cutDrag (e);
            break;

        case Drag::boxing:
            drag.box = juce::Rectangle<int> (juce::Point<int> (drag.downX, drag.downY), e.getPosition());
            picked = drag.kept;
            for (auto* r : rows)
                for (auto& c : r->clips)
                    if (clipRect (rulerH + r->y - scrollY, c).intersects (drag.box)) picked.insert (c.id);
            repaint();
            break;

        case Drag::point:
            pointDrag (e);
            break;

        default:
            break;
    }
}

inline void Timeline::mouseUp (const juce::MouseEvent&)
{
    if (drag.kind == Drag::clip && drag.moved) commitMove();
    else if (drag.kind == Drag::point) commitPoints();
    else if (drag.kind == Drag::cutting)
        change ([this, id = drag.id, t = drag.start] (size_t, std::vector<Clip>& list) { return cutAt (list, id, t); });
    drag = {};
    repaint();
}

// Shift = ten times finer. with snap off the cut goes to the nearest zero crossing (within 1 ms)
inline void Timeline::cutDrag (const juce::MouseEvent& e)
{
    Row* r = nullptr;
    size_t i = 0;
    if (! find (drag.id, r, i)) return;
    const auto& c = r->clips[i];

    double t = drag.lastT + (e.x - drag.downX) / pps * 0.1;
    if (! e.mods.isShiftDown())
    {
        t = drag.lastT = tOf (e.x);
        drag.downX = e.x;
    }

    if (snapping (e.mods))
        t = snapped (t, e.mods);
    else
    {
        const double rel = juce::jlimit (0.0, c.total(), t - c.start);
        const double at = c.offset + (c.looped() ? std::fmod (rel, c.length) : rel);
        const int centre = (int) (at * c.src->rate), reach = (int) (0.001 * c.src->rate);
        const float* x = c.src->audio.getReadPointer (0);
        for (int d = 0; d <= reach * 2; ++d)
        {
            const int k = centre + (d % 2 == 0 ? d / 2 : -(d + 1) / 2);
            if (k > 0 && k < c.src->audio.getNumSamples() && (x[k - 1] <= 0.0f) != (x[k] <= 0.0f))
            {
                t += (k - centre) / c.src->rate;
                break;
            }
        }
    }
    drag.start = juce::jlimit (c.start + 0.001, c.end() - 0.001, t);
    repaint();
}

inline void Timeline::commitMove()
{
    Row* primary = nullptr;
    size_t index = 0;
    if (! find (drag.id, primary, index)) return;

    double delta = drag.start - primary->clips[index].start;
    for (auto& c : selection (true)) delta = juce::jmax (delta, -c.start);
    const int shift = rows.indexOf (drag.to) - rows.indexOf (drag.from);
    if (! drag.copy && shift == 0 && std::abs (delta) < 1.0e-9) return;

    std::vector<std::pair<int, Clip>> moving;
    std::set<int> made;
    for (int i = 0; i < rows.size(); ++i)
        for (auto& c : rows[i]->clips)
            if (chosen (c))
            {
                Clip m = c;
                m.start += delta;
                if (drag.copy) m.id = engine.nextId();
                made.insert (m.id);
                moving.emplace_back (juce::jlimit (0, rows.size() - 1, i + shift), m);
            }

    const bool copy = drag.copy;
    auto* to = drag.to->ch;
    change ([&] (size_t row, std::vector<Clip>& list)
    {
        const auto before = list.size();
        if (! copy)
            list.erase (std::remove_if (list.begin(), list.end(), [this] (const Clip& c) { return chosen (c); }), list.end());
        bool any = list.size() != before;
        for (auto& [target, c] : moving)
            if (target == (int) row) { list.push_back (c); any = true; }
        return any;
    });
    picked = made;
    focus = to;
}

// --- painting ---

inline void Timeline::paintTracks (juce::Graphics& g)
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
    const bool moving = drag.kind == Drag::clip && drag.moved;

    for (auto* r : rows)
    {
        const int top = rulerH + r->y - scrollY;
        if (top >= cb.getBottom() || top + r->h <= cb.getY()) continue;

        for (auto& c : r->clips)
        {
            const auto rc = clipRect (top, c);
            if (rc.intersects (cb))
                paintClip (g, *r->ch, c, rc, cb, picked.count (c.id) > 0, moving && ! drag.copy && chosen (c) ? 0.35f : 1.0f);
        }

        if (r->open) paintLane (g, *r, cb);
    }

    Row* primary = nullptr;
    size_t index = 0;
    if (moving && find (drag.id, primary, index))
    {
        const double delta = drag.start - primary->clips[index].start;
        const int shift = rows.indexOf (drag.to) - rows.indexOf (drag.from);
        for (int i = 0; i < rows.size(); ++i)
            for (auto c : rows[i]->clips)
                if (chosen (c))
                {
                    auto* to = rows[juce::jlimit (0, rows.size() - 1, i + shift)];
                    c.start += delta;
                    paintClip (g, *to->ch, c, clipRect (rulerH + to->y - scrollY, c), cb, true, 0.8f);
                }
    }

    if (drag.kind == Drag::boxing)
    {
        g.setColour (theme::accent.withAlpha (0.12f));
        g.fillRect (drag.box);
        g.setColour (theme::accent);
        g.drawRect (drag.box);
    }

    if (drag.kind == Drag::cutting && find (drag.id, primary, index))
        paintCut (g, primary->clips[index], rulerH + primary->y - scrollY);
}

// the cut line, plus a magnifier with 50 ms of audio on each side
inline void Timeline::paintCut (juce::Graphics& g, const Clip& c, int top) const
{
    const int x = xOf (drag.start);
    g.setColour (juce::Colours::white);
    g.fillRect (x, top, 1, trackH);

    const int above = top - 68;
    const juce::Rectangle<int> box (juce::jlimit (headW, juce::jmax (headW, headW + areaW() - 200), x - 100),
                                    above >= rulerH ? above : top + trackH + 2, 200, 66);
    g.setColour (juce::Colour (0xff11151a));
    g.fillRoundedRectangle (box.toFloat(), 4.0f);
    g.setColour (juce::Colour (0xff0d1014));
    g.drawRoundedRectangle (box.toFloat(), 4.0f, 1.0f);

    g.setColour (theme::text);
    const float mid = (float) box.getY() + 40.0f, gain = juce::Decibels::decibelsToGain (c.gainDb);
    const int len = c.src->audio.getNumSamples(), per = juce::jmax (1, (int) (c.src->rate * 0.0005));
    for (int px = 0; px < 200; ++px)
    {
        const double rel = drag.start - c.start + (px - 100) * 0.0005;
        if (rel < 0.0 || rel >= c.total()) continue;
        const int from = (int) ((c.offset + (c.looped() ? std::fmod (rel, c.length) : rel)) * c.src->rate);
        float lo = 0.0f, hi = 0.0f;
        for (int k = juce::jmax (0, from); k < juce::jmin (len, from + per); ++k)
        {
            lo = juce::jmin (lo, c.src->audio.getSample (0, k) * gain);
            hi = juce::jmax (hi, c.src->audio.getSample (0, k) * gain);
        }
        lo = juce::jmax (-1.0f, lo);
        hi = juce::jmin (1.0f, hi);
        g.fillRect ((float) (box.getX() + px), mid - hi * 22.0f, 1.0f, juce::jmax (1.0f, (hi - lo) * 22.0f));
    }
    g.setColour (theme::accent);
    g.fillRect (box.getX() + 100, box.getY() + 16, 1, 48);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText (juce::String (drag.start, 3) + " s", box.withHeight (16), juce::Justification::centred);
}

inline void Timeline::paintClip (juce::Graphics& g, const Channel& ch, const Clip& c, juce::Rectangle<int> rc,
                                 juce::Rectangle<int> cb, bool sel, float alpha) const
{
    const auto base = c.mute ? juce::Colour (0xff6a7280) : c.colour.isTransparent() ? ch.colour : c.colour;
    g.setColour (base.withAlpha ((sel ? 0.55f : 0.35f) * alpha));
    g.fillRoundedRectangle (rc.toFloat(), 4.0f);
    drawWave (g, c, rc, cb, c.mute ? alpha * 0.45f : alpha);

    // fades
    const auto body = rc.withTrimmedTop (14).toFloat();
    g.setColour (theme::accent.withAlpha (alpha));
    for (int side = 0; side < 2; ++side)
    {
        const double time = side == 0 ? c.fadeIn : c.fadeOut;
        if (time <= 0.0) continue;
        const int curve = side == 0 ? c.curveIn : c.curveOut;
        juce::Path p;
        for (int i = 0; i <= 16; ++i)
        {
            const float along = (float) (time * pps) * (float) i / 16.0f;
            const float x = side == 0 ? body.getX() + along : body.getRight() - along;
            const float y = body.getBottom() - fadeShape (curve, i / 16.0) * body.getHeight();
            if (i == 0) p.startNewSubPath (x, y);
            else p.lineTo (x, y);
        }
        g.strokePath (p, juce::PathStrokeType (1.4f));
    }

    if (c.looped()) // a line where each repeat starts
    {
        g.setColour (juce::Colour (0xff0d1014).withAlpha (alpha));
        for (double at = c.length; at < c.span - 1.0e-6 && c.length * pps >= 4.0; at += c.length)
            g.fillRect (rc.getX() + (int) std::lround (at * pps), rc.getY(), 2, rc.getHeight());
    }

    g.setColour (sel ? juce::Colours::white.withAlpha (alpha) : base.withAlpha (0.9f * alpha));
    g.drawRoundedRectangle (rc.toFloat().reduced (0.5f), 4.0f, sel ? 2.0f : 1.0f);

    juce::String text = c.title();
    if (c.lock) text = "[Lock] " + text;
    if (c.mute) text << "  Muted";
    if (c.looped()) text << "  Loop";
    if (c.reverse) text << "  Rev";
    if (std::abs (c.gainDb) >= 0.05f) text << "  " << juce::String (c.gainDb, 1) << " dB";
    if (std::abs (c.semis) >= 0.01f) text << "  " << juce::String (c.semis, 2) << " st";
    if (std::abs (c.stretch - 1.0) >= 0.0005) text << "  " << juce::String (c.stretch * 100.0, 1) << "%";
    g.setColour (theme::text.withAlpha (alpha));
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (text, rc.reduced (5, 2).removeFromTop (14), juce::Justification::topLeft, true);

    if (hasFx (c) && rc.getWidth() >= 26)
    {
        const auto badge = fxBadge (rc);
        g.setColour ((hasFx (c, true) ? theme::accent : theme::dim).withAlpha (alpha));
        g.fillRoundedRectangle (badge.toFloat(), 3.0f);
        g.setColour (juce::Colour (0xff111111).withAlpha (alpha));
        g.drawText ("FX", badge, juce::Justification::centred);
    }
}

// shortcut: about 24 samples per pixel column are looked at, so the peaks are approximate
inline void Timeline::drawWave (juce::Graphics& g, const Clip& c, juce::Rectangle<int> rc, juce::Rectangle<int> cb,
                                float alpha) const
{
    const auto& a = c.src->audio;
    const int len = a.getNumSamples();
    if (len < 2) return;

    const float* l = a.getReadPointer (0);
    const float* r = a.getReadPointer (1);
    const auto wave = rc.withTrimmedTop (14).reduced (0, 2);
    const float mid = (float) wave.getCentreY(), half = (float) wave.getHeight() * 0.5f;
    const float gain = juce::Decibels::decibelsToGain (c.gainDb);
    const int x0 = juce::jmax (rc.getX(), cb.getX()), x1 = juce::jmin (rc.getRight(), cb.getRight());

    g.setColour (juce::Colours::white.withAlpha (0.55f * alpha));
    for (int x = x0; x < x1; ++x)
    {
        const double rel = (double) (x - rc.getX()) / pps;
        const double s0 = (c.offset + (c.looped() ? std::fmod (rel, c.length) : rel)) * c.src->rate;
        const int i0 = (int) juce::jlimit (0.0, (double) (len - 1), s0);
        const int i1 = (int) juce::jlimit ((double) (i0 + 1), (double) len, std::ceil (s0 + c.src->rate / pps));
        const int step = juce::jmax (1, (i1 - i0) / 24);

        float lo = 0.0f, hi = 0.0f;
        for (int i = i0; i < i1; i += step)
        {
            lo = juce::jmin (lo, l[i], r[i]);
            hi = juce::jmax (hi, l[i], r[i]);
        }
        const float env = clipEnvelope (c, rel, gain);
        lo = juce::jmax (-1.0f, lo * env);
        hi = juce::jmin (1.0f, hi * env);
        g.fillRect ((float) x, mid - hi * half, 1.0f, juce::jmax (1.0f, (hi - lo) * half));
    }
}
