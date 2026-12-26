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
            if ((chosen (list[i]) || (single && i > 0 && chosen (list[i - 1]) && ! list[i].lock)) && list[i].midi == nullptr)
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
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Ses dosyası"), tr ("Yeni ses dosyası yazılamadı."));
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
    w->addButton (tr ("Vazgeç"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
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
    ask (tr ("Region'ı yeniden adlandır"), [&] (juce::AlertWindow& w) { w.addTextEditor ("name", now[0].title(), tr ("Ad")); },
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
    ask ("Region Gain", [&] (juce::AlertWindow& w) { w.addTextEditor ("db", juce::String (now[0].gainDb, 1), tr ("Kazanç (dB)")); },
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
    ask ("Fade", [&] (juce::AlertWindow& w)
         {
             const auto& c = now[0];
             w.addTextEditor ("in", juce::String (juce::roundToInt (c.fadeIn * 1000.0)), tr ("Fade In (ms)"));
             w.addComboBox ("inCurve", fadeCurves, tr ("Fade In eğrisi"));
             w.addTextEditor ("out", juce::String (juce::roundToInt (c.fadeOut * 1000.0)), tr ("Fade Out (ms)"));
             w.addComboBox ("outCurve", fadeCurves, tr ("Fade Out eğrisi"));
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

// one big knob for semitones, a small one for cents (RegionDialogs.h)
inline void Timeline::transposeDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    auto* view = new TransposeView (now[0].semis);
    juce::Component::SafePointer<Timeline> safe (this);
    view->onApply = [safe] (float semis)
    {
        if (safe == nullptr) return;
        semis = juce::jlimit (-24.0f, 24.0f, semis);
        safe->edit ([safe, semis] (Clip& c) { c.semis = semis; safe->engine.conform (c); });
    };
    new ToolWindow ("Transpose", view);
}

// Ritmik Gate (GateDialog.h): the same gate as Reverse Reverb, on the regions themselves. the window shows the first
// selected region; Apply prints the gate into a new file for every selected audio region (one undo step; the original
// files stay as they were, so Undo brings the regions back exactly)
inline void Timeline::gateDialog()
{
    const auto now = selection (true);
    if (now.empty() || now.front().src == nullptr || now.front().midi != nullptr) return;
    auto* view = new GateView (now.front(), engine.bpm, gateParams);
    juce::Component::SafePointer<Timeline> safe (this);
    view->onApply = [safe] (const RevParams& p) { if (safe != nullptr) { safe->gateParams = p; safe->applyGate (p); } };
    view->onPreview = [safe] (const RevParams& p) { if (safe != nullptr) safe->previewGate (p); };
    new ToolWindow (tr ("Ritmik Gate"), view);
}

// the region's audio (its own processing, without gain and fades, which stay editable) through the gate; the gate
// is placed by the region's time on the timeline, so a steady gate follows the project grid
inline juce::AudioBuffer<float> Timeline::gatedAudio (const Clip& c, const RevParams& p, double& rate)
{
    Clip in = dry (c);
    in.start = 0.0;
    in.mute = false;
    rate = c.src->rate;
    auto audio = renderClips ({ in }, 0.0, in.total(), rate);
    std::vector<float> env;
    gateForRegion (p, c.start, rate, audio.getNumSamples(), env);
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        juce::FloatVectorOperations::multiply (audio.getWritePointer (ch), env.data(), audio.getNumSamples());
    return audio;
}

inline void Timeline::previewGate (const RevParams& p)
{
    const auto now = selection (true);
    if (now.empty() || now.front().src == nullptr) return;
    double rate = 44100.0;
    auto audio = std::make_shared<juce::AudioBuffer<float>> (gatedAudio (now.front(), p, rate));
    engine.playPreview (audio, rate);
}

inline void Timeline::applyGate (const RevParams& p)
{
    change ([&] (size_t, std::vector<Clip>& list)
    {
        bool any = false;
        for (auto& c : list)
        {
            if (! chosen (c) || c.src == nullptr || c.midi != nullptr) continue;
            double rate = 44100.0;
            auto src = engine.writeNewSource (gatedAudio (c, p, rate), rate, c.title() + " gate");
            if (src == nullptr) { writeFailed(); continue; }
            Clip out = c;
            out.src = src;
            out.orig = nullptr;
            out.offset = 0.0;
            out.reverse = false;
            out.stretch = 1.0;
            out.semis = 0.0f;
            c = out;
            any = true;
        }
        return any;
    });
}

// Logic's "remove gaps": on every track the selected regions follow each other without space, from the first one on
inline void Timeline::removeGaps()
{
    change ([this] (size_t, std::vector<Clip>& list)
    {
        std::vector<Clip*> sel;
        for (auto& c : list)
            if (chosen (c)) sel.push_back (&c);
        if (sel.size() < 2) return false;
        std::sort (sel.begin(), sel.end(), [] (const Clip* a, const Clip* b) { return a->start < b->start; });
        double at = sel.front()->end();
        for (size_t i = 1; i < sel.size(); ++i)
        {
            sel[i]->start = at;
            at = sel[i]->end();
        }
        return true;
    });
}

// BPM ve Key Bul (AnalysisDialog.h): the whole region is analysed; the result labels the region and can set the tempo
inline void Timeline::analyseDialog (const Clip& c)
{
    if (c.src == nullptr || c.midi != nullptr) return;
    auto* view = new AnalysisView (c, engine);
    juce::Component::SafePointer<Timeline> safe (this);
    view->onTempo = [safe] (double bpm) { if (safe != nullptr && safe->onTempo) safe->onTempo (bpm); };
    view->onTag = [safe, id = c.id] (const juce::String& tag)
    {
        if (safe == nullptr) return;
        safe->change ([id, tag] (size_t, std::vector<Clip>& list)
        {
            for (auto& x : list)
                if (x.id == id) { x.tag = tag; return true; }
            return false;
        });
    };
    new ToolWindow (tr ("BPM ve Key"), view);
}

// Strip Silence (RegionDialogs.h): the window previews on the first selected region, Apply works on all of them
inline void Timeline::silenceDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    auto* view = new SilenceView (now.front(), silenceParams);
    juce::Component::SafePointer<Timeline> safe (this);
    view->onApply = [safe] (const SilenceView::Params& p) { if (safe != nullptr) safe->stripSilence (p); };
    new ToolWindow (tr ("Boşlukları Sil"), view);
}

// every selected region becomes one region per sound; the silent parts between them go (one undo step). the audio
// stays where it was in time; short fades on the new edges avoid clicks
inline void Timeline::stripSilence (const SilenceView::Params& p)
{
    silenceParams = p;
    std::set<int> made;
    const std::function<int()> newId = [this] { return engine.nextId(); };
    change ([&] (size_t, std::vector<Clip>& list)
    {
        std::vector<Clip> out;
        bool any = false;
        for (auto& c : list)
        {
            if (! chosen (c) || c.looped()) { out.push_back (c); continue; }
            Clip dry = c;
            dry.start = 0.0;
            dry.mute = false;
            const auto audio = renderClips ({ dry }, 0.0, dry.total(), c.src->rate);
            const auto parts = findSounds (audio, c.src->rate, p.threshold, p.minSilence, p.pre, p.post);
            if (parts.size() == 1 && parts[0].first <= 1.0e-4 && parts[0].second >= c.total() - 1.0e-4) { out.push_back (c); continue; }

            any = true;
            for (size_t k = 0; k < parts.size(); ++k)
            {
                const double a = parts[k].first, b = parts[k].second;
                const bool first = k == 0 && a < 1.0e-4, last = k + 1 == parts.size() && b >= c.total() - 1.0e-4;
                Clip s = c;
                s.id = k == 0 ? c.id : newId();
                s.start = c.start + a;
                s.offset = c.offset + a;
                s.length = b - a;
                s.fadeIn = first ? juce::jmin (c.fadeIn, s.length) : juce::jmin (0.005, s.length * 0.5);
                s.fadeOut = last ? juce::jmin (c.fadeOut, s.length) : juce::jmin (0.01, s.length * 0.5);
                if (! first) { s.curveIn = 0; s.speedIn = false; }
                if (! last) { s.curveOut = 0; s.speedOut = false; }
                out.push_back (s);
                made.insert (s.id);
            }
        }
        if (any) list = std::move (out);
        return any;
    });
    if (! made.empty()) picked = made;
    repaint();
}

inline void Timeline::stretchDialog()
{
    const auto now = selection (true);
    if (now.empty()) return;
    ask ("Time Stretch", [&] (juce::AlertWindow& w)
         {
             w.addTextEditor ("percent", juce::String (now[0].stretch * 100.0, 2), tr ("Uzunluk, orijinalin %'si (25..400)"));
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
    ask (tr ("Proje temposuna uydur"), [&] (juce::AlertWindow& w)
         {
             const double beats = engine.beats.load(), length = now[0].length;
             const double bars = juce::jmax (1.0, std::round (length / (engine.beatSeconds() * beats)));
             w.addTextEditor ("bpm", juce::String (bars * beats * 240.0 / (engine.unit.load() * length), 2),
                              tr ("Region temposu (BPM, uzunluktan tahmin)"));
         },
         [this] (juce::AlertWindow& w)
         {
             const double bpm = w.getTextEditorContents ("bpm").getDoubleValue();
             if (bpm > 0.0) edit ([this, bpm] (Clip& c) { setStretch (c, c.stretch * bpm / engine.bpm); });
         });
}

// --- menu and keys ---

inline void Timeline::showMenu (bool onClip, double at, int fadeZone)
{
    if (onClip && fadeZone != 0) { fadeMenu (fadeZone); return; }

    auto add = [this] (juce::PopupMenu& menu, const juce::String& text, int cmdId, std::function<void()> action,
                       bool enabled = true, bool ticked = false)
    {
        juce::PopupMenu::Item item (text);
        item.itemID = -1;
        if (cmdId != 0 && shortcuts != nullptr) item.shortcutKeyDescription = shortcuts->keyText (cmdId);
        item.action = std::move (action);
        item.isEnabled = enabled;
        item.isTicked = ticked;
        menu.addItem (std::move (item));
    };

    juce::PopupMenu grid;
    static const std::pair<const char*, int> grids[] { { "Off", 0 }, { "Bar", -1 }, { "1/4", 4 }, { "1/8", 8 },
                                                       { "1/16", 16 }, { "1/32", 32 } };
    for (int i = 0; i < 6; ++i)
        add (grid, grids[i].first, 0, [this, i] { if (onSnap) onSnap (i + 1); }, true, snapDiv == grids[i].second);

    juce::PopupMenu m;
    const auto all = selection (false);
    if (! onClip || all.empty())
    {
        if (actions != nullptr)
        {
            addChannelItems (m, *actions, rowFor (focus) != nullptr ? focus : nullptr);
            m.addSeparator();
        }
        if (auto* fr = rowFor (focus); fr != nullptr && fr->ch->kind == ChannelKind::instrument)
            add (m, tr ("Boş MIDI region ekle"), 0, [this, fr, at] { newMidiRegion (*fr, at); });
        add (m, tr ("Buraya ses içe aktar…"), 0, [this, at] { importAt (at); }, rowFor (focus) != nullptr);
        add (m, tr ("Playhead'e yapıştır"), cmdPaste, [this] { pasteAtPlayhead(); }, ! clipboard.empty());
        add (m, tr ("Marker ekle"), cmdMarker, [this, at] { addMarker (at); });
        add (m, engine.cycle ? tr ("Cycle'ı kapat") : tr ("Cycle'ı aç"), cmdCycle, [this] { toggleCycle(); });
        m.addSubMenu ("Snap", grid);
        m.showMenuAsync (juce::PopupMenu::Options());
        return;
    }

    const Clip first = all.front();
    const bool can = ! selection (true).empty();

    if (first.midi != nullptr) // a MIDI region: the editing that makes sense for notes
    {
        juce::PopupMenu tracks, quant;
        for (auto* r : rows)
            if (r->ch->kind == ChannelKind::instrument) add (tracks, r->ch->name, 0, [this, ch = r->ch] { moveToTrack (ch); }, can);
        for (auto [name, g] : { std::pair<const char*, double> { "1/4", 1.0 }, { "1/8", 0.5 }, { "1/16", 0.25 }, { "1/32", 0.125 } })
            add (quant, name, 0, [this, g = g] { quantizeMidi (g); }, can);
        m.addSectionHeader ("MIDI");
        add (m, tr ("Düzenleyiciyi aç (Piyano Roll / Step)"), 0, [this, id = first.id] { openMidiEditor (id); });
        m.addSubMenu (tr ("Notaları quantize et"), quant, can);
        m.addSectionHeader ("Edit");
        add (m, tr ("Böl (playhead)"), cmdSplit, [this] { splitSelected (engine.position); }, can);
        add (m, tr ("Kopyala"), cmdCopy, [this] { copySelected(); });
        add (m, tr ("Playhead'e yapıştır"), cmdPaste, [this] { pasteAtPlayhead(); }, ! clipboard.empty());
        add (m, tr ("Çoğalt (Duplicate)"), cmdDuplicate, [this] { duplicateSelected(); });
        add (m, tr ("Tekrarla (Repeat)…"), cmdRepeat, [this] { repeatDialog(); }, can);
        add (m, tr ("Sil"), cmdDelete, [this] { deleteSelected(); }, can);
        m.addSubMenu (tr ("İze taşı"), tracks, can);
        add (m, tr ("Yeniden adlandır…"), 0, [this] { renameDialog(); }, can);
        add (m, tr ("Region rengi…"), 0, [this, col = first.colour] { pickRegionColour (col); }, can);
        add (m, "Mute", cmdMuteRegion, [this, on = ! first.mute] { edit ([on] (Clip& c) { c.mute = on; }); }, can, first.mute);
        add (m, "Lock", 0, [this, on = ! first.lock] { setLock (on); }, true, first.lock);
        add (m, "Loop", cmdLoopRegion, [this, on = ! first.looped()] { setLoop (on); }, can, first.looped());
        m.showMenuAsync (juce::PopupMenu::Options());
        return;
    }


    juce::PopupMenu quantise;
    for (int d : { 4, 8, 16, 32 })
        add (quantise, "1/" + juce::String (d), 0, [this, d] { quantiseSelected (d); });

    juce::PopupMenu tracks;
    for (auto* r : rows)
        add (tracks, r->ch->name, 0, [this, ch = r->ch] { moveToTrack (ch); }, can);

    juce::PopupMenu fades;
    add (fades, tr ("Fade In / Fade Out…"), 0, [this] { fadeDialog(); }, can);
    add (fades, tr ("Fade'leri kaldır"), 0, [this] { edit ([] (Clip& c) { c.fadeIn = c.fadeOut = 0.0; c.speedIn = c.speedOut = false; }); }, can);
    add (fades, tr ("Crossfade (komşu region'lar)"), 0, [this] { crossfadeSelected(); }, can);
    add (fades, tr ("Speed Down / Tape Stop (fade out)"), 0, [this, on = ! first.speedOut] { edit ([on] (Clip& c)
    {
        c.speedOut = on;
        if (on && c.fadeOut <= 0.0) c.fadeOut = juce::jmin (0.5, c.total() * 0.5);
    }); }, can, first.speedOut);
    add (fades, tr ("Speed Up (fade in)"), 0, [this, on = ! first.speedIn] { edit ([on] (Clip& c)
    {
        c.speedIn = on;
        if (on && c.fadeIn <= 0.0) c.fadeIn = juce::jmin (0.5, c.total() * 0.5);
    }); }, can, first.speedIn);

    m.addSectionHeader ("Edit");
    add (m, tr ("Böl (playhead)"), cmdSplit, [this] { splitSelected (engine.position); }, can);
    add (m, tr ("Böl (imleç)"), 0, [this, at] { splitSelected (at); }, can);
    add (m, tr ("Birleştir (Join)"), cmdJoin, [this] { joinSelected(); }, can);
    add (m, tr ("Başı playhead'e kırp"), 0, [this] { trimToPlayhead (true); }, can);
    add (m, tr ("Sonu playhead'e kırp"), 0, [this] { trimToPlayhead (false); }, can);
    add (m, tr ("Kopyala"), cmdCopy, [this] { copySelected(); });
    add (m, tr ("Playhead'e yapıştır"), cmdPaste, [this] { pasteAtPlayhead(); }, ! clipboard.empty());
    add (m, tr ("Çoğalt (Duplicate)"), cmdDuplicate, [this] { duplicateSelected(); });
    add (m, tr ("Tekrarla (Repeat)…"), cmdRepeat, [this] { repeatDialog(); }, can);
    add (m, tr ("Sil"), cmdDelete, [this] { deleteSelected(); }, can);
    add (m, tr ("Sonrakileri seç"), 0, [this] { selectFollowing(); });
    add (m, tr ("Aradaki boşlukları kapat"), 0, [this] { removeGaps(); }, selection (true).size() > 1);
    m.addSubMenu (tr ("İze taşı"), tracks, can);
    add (m, tr ("Yeniden adlandır…"), 0, [this] { renameDialog(); }, can);
    add (m, tr ("Region rengi…"), 0, [this, col = first.colour] { pickRegionColour (col); }, can);
    add (m, tr ("Region rengini iz rengine döndür"), 0, [this] { edit ([] (Clip& c) { c.colour = juce::Colour(); }); },
         can && ! first.colour.isTransparent());
    add (m, "Mute", cmdMuteRegion, [this, on = ! first.mute] { edit ([on] (Clip& c) { c.mute = on; }); }, can, first.mute);
    add (m, "Lock", 0, [this, on = ! first.lock] { setLock (on); }, true, first.lock);
    add (m, "Loop", cmdLoopRegion, [this, on = ! first.looped()] { setLoop (on); }, can, first.looped());
    add (m, tr ("Marker ekle (region başı)"), 0, [this, at = first.start, name = first.title()] { addMarker (at, name); });

    m.addSectionHeader ("Audio");
    add (m, "Reverse", 0, [this] { reverseSelected(); }, can, first.reverse);
    add (m, tr ("Reverse Reverb…"), 0, [this, first] { openReverse (first); }, all.size() == 1);
    add (m, tr ("Event FX…"), 0, [this, id = first.id] { openEventFx (id); }, all.size() == 1);
    add (m, tr ("Melodyne ile düzenle"), cmdMelodyne, [this] { melodyneEdit(); }, can && all.size() == 1);
    add (m, "Normalize", 0, [this] { normaliseSelected(); }, can);
    add (m, tr ("Region Gain…"), 0, [this] { gainDialog(); }, can);
    add (m, tr ("Gain'i sıfırla (0 dB)"), 0, [this] { edit ([] (Clip& c) { c.gainDb = 0.0f; }); }, can);
    m.addSubMenu ("Fade", fades, can);
    add (m, tr ("Transpose / Pitch…"), 0, [this] { transposeDialog(); }, can);
    add (m, tr ("Time Stretch…"), 0, [this] { stretchDialog(); }, can);
    add (m, tr ("Boşlukları Sil / Strip Silence…"), 0, [this] { silenceDialog(); }, can);
    add (m, tr ("Sessizliği algıla (önizle)…"), 0, [this] { silenceDialog(); }, can);
    add (m, tr ("Ritmik Gate…"), 0, [this] { gateDialog(); }, can);
    add (m, tr ("BPM ve Key Bul…"), 0, [this, first] { analyseDialog (first); }, first.midi == nullptr);
    add (m, "Export in Place", 0, [this] { renderSelected (true); }, can);
    add (m, tr ("Cycle'ı seçime ayarla"), cmdCycle, [this] { setCycleToSelection(); });
    add (m, tr ("Yeni ses dosyasına dönüştür"), 0, [this] { renderSelected (false); }, can);

    m.addSectionHeader ("Timing");
    add (m, tr ("Region'ı grid'e oturt"), 0, [this] { snapSelected(); }, can);
    m.addSubMenu ("Quantize (Transient)", quantise, can);
    add (m, tr ("Proje temposuna uydur (BPM)…"), 0, [this] { tempoDialog(); }, can);
    add (m, tr ("Uzunluğu bar'a uydur"), 0, [this] { fitToBar(); }, can);
    m.addSubMenu ("Snap", grid);
    m.showMenuAsync (juce::PopupMenu::Options());
}

// right-click on a fade: its curve, and the speed effects (tape stop on the fade out, speed up on the fade in)
inline void Timeline::fadeMenu (int side)
{
    const auto now = selection (true);
    if (now.empty()) return;
    const auto& first = now.front();
    const int curve = side == 1 ? first.curveIn : first.curveOut;

    juce::PopupMenu m;
    m.addSectionHeader (side == 1 ? "Fade In" : "Fade Out");
    static const std::pair<int, const char*> shapes[] { { 0, "Linear" }, { 3, "Exponential" }, { 2, "S-Curve" },
                                                        { 4, "Logaritmik" }, { 1, "Equal Power" } };
    for (auto& [id, name] : shapes)
        m.addItem (tr (name), true, curve == id, [this, side, id = id]
        {
            edit ([side, id] (Clip& c) { (side == 1 ? c.curveIn : c.curveOut) = id; });
        });
    m.addSeparator();
    if (side == 2)
        m.addItem (tr ("Speed Down / Tape Stop"), true, first.speedOut, [this, on = ! first.speedOut]
                   { edit ([on] (Clip& c) { c.speedOut = on; }); });
    else
        m.addItem (tr ("Speed Up"), true, first.speedIn, [this, on = ! first.speedIn]
                   { edit ([on] (Clip& c) { c.speedIn = on; }); });
    m.addItem (tr ("Fade'i kaldır"), [this, side]
    {
        edit ([side] (Clip& c)
        {
            if (side == 1) { c.fadeIn = 0.0; c.speedIn = false; }
            else { c.fadeOut = 0.0; c.speedOut = false; }
        });
    });
    m.showMenuAsync (juce::PopupMenu::Options());
}

inline int Timeline::fadeZoneAt (const Row& r, const Clip& c, juce::Point<int> p) const
{
    const auto rc = clipRect (r, c);
    if (! rc.contains (p)) return 0;
    if (c.fadeIn > 0.0 && p.x < rc.getX() + (int) std::lround (c.fadeIn * pps)) return 1;
    if (c.fadeOut > 0.0 && p.x > rc.getRight() - (int) std::lround (c.fadeOut * pps)) return 2;
    return 0;
}

// n copies of the selection, one after the other
inline void Timeline::repeatDialog()
{
    if (selection (true).empty()) return;
    ask (tr ("Region tekrarla"), [] (juce::AlertWindow& w) { w.addTextEditor ("n", "1", tr ("Kopya sayısı")); },
         [this] (juce::AlertWindow& w)
         {
             const int n = juce::jlimit (1, 128, w.getTextEditorContents ("n").getIntValue());
             for (int i = 0; i < n; ++i) duplicateSelected();
         });
}

// the palette next to where the menu was opened
inline void Timeline::pickRegionColour (juce::Colour now)
{
    juce::Component::SafePointer<Timeline> safe (this);
    const auto at = juce::Rectangle<int> (menuScreenPos.x - 2, menuScreenPos.y - 2, 4, 4);
    juce::CallOutBox::launchAsynchronously (std::make_unique<ColourPalette> (now, [safe] (juce::Colour col)
    {
        if (safe != nullptr) safe->edit ([col] (Clip& c) { c.colour = col; });
    }), at, nullptr);
}

inline void Timeline::addMarker (double t, const juce::String& name)
{
    auto before = engine.markers;
    auto after = before;
    after.push_back ({ t, name.isNotEmpty() ? name : "Marker " + juce::String ((int) before.size() + 1) });
    std::sort (after.begin(), after.end(), [] (const Marker& a, const Marker& b) { return a.t < b.t; });
    engine.markers = after;
    doc.push ([e = &engine, before] { e->markers = before; }, [e = &engine, after] { e->markers = after; });
    repaint();
}

// the selected regions go to another track, at the same time
inline void Timeline::moveToTrack (Channel* target)
{
    std::vector<Clip> moving;
    for (auto& c : selection (true)) moving.push_back (c);
    if (moving.empty()) return;
    const int to = rows.indexOf (rowFor (target));
    change ([&] (size_t row, std::vector<Clip>& list)
    {
        const auto before = list.size();
        list.erase (std::remove_if (list.begin(), list.end(), [this] (const Clip& c) { return chosen (c); }), list.end());
        bool any = list.size() != before;
        if ((int) row == to)
        {
            list.insert (list.end(), moving.begin(), moving.end());
            any = true;
        }
        return any;
    });
    focus = target;
}

// cuts the part before (start) or after the playhead away
inline void Timeline::trimToPlayhead (bool start)
{
    const double t = engine.position;
    edit ([t, start] (Clip& c)
    {
        if (t <= c.start || t >= c.end() || c.looped()) return;
        if (start)
        {
            const double d = t - c.start;
            c.start = t;
            c.offset += d;
            c.length -= d;
            c.fadeIn = juce::jmin (c.fadeIn, c.length);
        }
        else
        {
            c.length = t - c.start;
            c.fadeOut = juce::jmin (c.fadeOut, c.length);
        }
    });
}

inline void Timeline::selectFollowing() // everything on the same tracks from the first selected region on
{
    const auto now = selection (false);
    if (now.empty()) return;
    double from = 1.0e12;
    for (auto& c : now) from = juce::jmin (from, c.start);
    for (auto* r : rows)
    {
        bool has = false;
        for (auto& c : r->clips) has = has || picked.count (c.id) > 0;
        if (! has) continue;
        for (auto& c : r->clips)
            if (c.start >= from) picked.insert (c.id);
    }
    repaint();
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

inline bool Timeline::handleKey (const juce::KeyPress&) { return false; } // keys go through Shortcuts -> command()

// --- Melodyne ---

// the selected region goes to Melodyne in its own window (Melodyne.h): ARA 2 if the build and the plug-in support it,
// Transfer otherwise. Melodyne runs inside the program: ARA cannot work across the protected child process
inline void Timeline::melodyneEdit()
{
    try
    {
        const auto sel = selection (true);
        if (sel.size() != 1 || sel[0].midi != nullptr || sel[0].src == nullptr)
        {
            toast (tr ("Melodyne için tek bir ses region'ı seç."), Toasts::error);
            return;
        }
        if (library == nullptr) return;
        const auto types = library->list.getTypes();
        const auto* found = melodyne::find (types);
        if (found == nullptr)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Melodyne",
                tr ("Plug-in listesinde Melodyne yok. Ayarlar > Plug-in'ler'den Melodyne'in VST3 klasörünü ekleyip tarat "
                    "(genelde C:\\Program Files\\Common Files\\VST3)."));
            return;
        }
        const auto desc = *found;

        // close any existing Melodyne window for a different region (keeps its session for playback)
        if (melClip != 0 && melClip != sel[0].id)
            closeMelodyneWindow();

        // the region's dry audio: no gain, fades or loop, its own processing kept
        const Clip c = sel[0];
        Clip in = dry (c);
        in.start = 0.0;
        const double rate = c.src->rate;
        auto audio = renderClips ({ in }, 0.0, in.total(), rate);

        crash::step (crash::u8 ("Melodyne açılıyor: ") + desc.name + " (" + desc.fileOrIdentifier + "), region: " + c.title());
        juce::String error;
        auto plugin = engine.createPlugin (library->format, desc, error, false);
        if (plugin == nullptr)
        {
            toast (tr ("Melodyne yüklenemedi: ") + error, Toasts::error);
            return;
        }

        melClip = c.id;
        melRate = rate;
        melSession = std::make_shared<melodyne::Session> (std::move (plugin), std::move (audio), rate, c.start, engine.bpm.load(), c.title());

        auto* panel = new melodyne::Panel (melSession, rate);
        juce::Component::SafePointer<Timeline> safe (this);
        panel->onPreview = [safe] (juce::AudioBuffer<float> b, double r)
        {
            if (safe != nullptr) safe->engine.playPreview (std::make_shared<const juce::AudioBuffer<float>> (std::move (b)), r);
        };
        panel->onStopPreview = [safe] { if (safe != nullptr) safe->engine.stopPreview(); };
        panel->onApply = [safe] (juce::AudioBuffer<float> b) { if (safe != nullptr) safe->melodyneApply (std::move (b)); };
        panel->onClose = [safe]
        {
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeMelodyneWindow(); });
        };
        melWindow = std::make_unique<melodyne::Window> ("Melodyne - " + c.title(), panel);
        melWindow->onClose = panel->onClose;

        // register with the engine for real-time playback: edits are heard during playback, no separate aktar/uygula needed
        melSession->setActiveForPlayback (true);
        engine.registerMelodyne (c.id, melSession);

        // the saved Melodyne state and ARA archive (edits) are applied after the plug-in is prepared, inside begin's callback
        const juce::MemoryBlock savedState = c.melodyneState;
        melSession->setArchive (c.melodyneArchive);
        std::weak_ptr<melodyne::Session> weakSession = melSession;
        juce::Component::SafePointer<melodyne::Panel> shown (panel);
        melodyne::Session::begin (melSession, [safe, weakSession, savedState = std::move (savedState), shown] (melodyne::Session::Mode m)
        {
            crash::step (m == melodyne::Session::Mode::ara ? crash::u8 ("Melodyne: ARA 2 ile bağlandı")
                                                           : crash::u8 ("Melodyne: ARA yok, Transfer modu"));
            if (savedState.getSize() > 0)
                if (auto s = weakSession.lock())
                    s->setState (savedState);
            if (shown != nullptr) shown->setMode (m);
        });
    }
    catch (const std::exception& e)
    {
        crash::step (juce::String::fromUTF8 ("Melodyne edit hata: ") + juce::String::fromUTF8 (e.what()));
        toast (tr ("Melodyne hatası: ") + juce::String::fromUTF8 (e.what()), Toasts::error);
    }
    catch (...)
    {
        crash::step (juce::String::fromUTF8 ("Melodyne edit bilinmeyen hata"));
        toast (tr ("Melodyne bilinmeyen bir hatayla karşılaştı."), Toasts::error);
    }
}

// "Uygula": Melodyne's output over the region's span becomes the region's new audio file (undoable).
// normalde ayrı bir adım gerekmemeli: ARA ile düzenlemeler çalma sırasında hemen duyulur.
inline void Timeline::melodyneApply (juce::AudioBuffer<float> audio)
{
    try
    {
        bool done = false;
        const auto id = melClip;
        change ([&] (size_t, std::vector<Clip>& list)
        {
            for (auto& c : list)
            {
                if (c.id != id || c.lock) continue;
                auto src = engine.writeNewSource (audio, melRate, c.title() + " melodyne");
                if (src == nullptr) { writeFailed(); return false; }
                Clip out = c;
                out.src = src;
                out.orig = nullptr;
                out.offset = 0.0;
                out.name = {};
                out.reverse = false;
                out.stretch = 1.0;
                out.semis = 0.0f;
                if (melSession != nullptr)
                {
                    out.melodyneState = melSession->getState();
                    out.melodyneArchive = melSession->getArchive();
                }
                c = out;
                done = true;
                return true;
            }
            return false;
        });
        if (! done)
        {
            toast (tr ("Melodyne: region bulunamadı (silinmiş ya da kilitli)."), Toasts::error);
            return;
        }
        toast (tr ("Melodyne düzenlemesi region'a yazıldı (Geri al ile döner)."));
        closeMelodyneWindow();
    }
    catch (const std::exception& e)
    {
        crash::step (juce::String::fromUTF8 ("Melodyne apply hata: ") + juce::String::fromUTF8 (e.what()));
        toast (tr ("Melodyne apply hatası: ") + juce::String::fromUTF8 (e.what()), Toasts::error);
    }
    catch (...)
    {
        crash::step (juce::String::fromUTF8 ("Melodyne apply bilinmeyen hata"));
        toast (tr ("Melodyne apply bilinmeyen bir hatayla karşılaştı."), Toasts::error);
    }
}

// close the Melodyne window but keep the session alive for real-time playback.
// the session stays registered in the engine so edits are heard during playback.
inline void Timeline::closeMelodyneWindow()
{
    if (melWindow == nullptr) return;
    try
    {
        // save the Melodyne plug-in state (ARA edits) before closing the UI
        if (melSession != nullptr && melClip != 0)
        {
            engine.setClipMelodyneState (melClip, melSession->getState());
            engine.setClipMelodyneArchive (melClip, melSession->getArchive());
            engine.saveMelodyneState (melClip);
        }

        melWindow.reset();

        // if the session is active for playback, keep it registered in the engine
        // otherwise unregister and release
        if (melSession != nullptr && melSession->isActiveForPlayback())
        {
            // session remains in engine.melodyneSessions for playback
        }
        else
        {
            engine.unregisterMelodyne (melClip);
            melSession = nullptr;
        }
        melClip = 0;
        melRate = 0.0;
    }
    catch (const std::exception& e)
    {
        crash::step (juce::String::fromUTF8 ("Melodyne close hata: ") + juce::String::fromUTF8 (e.what()));
    }
    catch (...)
    {
        crash::step (juce::String::fromUTF8 ("Melodyne close bilinmeyen hata"));
    }
}

// full close: window and session, used when the region is deleted or project is closed
inline void Timeline::closeMelodyne()
{
    const auto id = melClip;
    closeMelodyneWindow();          // saves state, closes UI, keeps session if activeForPlayback
    engine.unregisterMelodyne (id); // force-remove from the engine so playback stops routing through it
    melSession = nullptr;
    melClip = 0;
    melRate = 0.0;
}

// the region commands of the Shortcuts table; false if the id is not one of them
inline bool Timeline::command (int id)
{
    const auto now = selection (true);
    switch (id)
    {
        case cmdDelete:      deleteSelected(); break;
        case cmdSplit:       splitSelected (engine.position); break;
        case cmdJoin:        joinSelected(); break;
        case cmdMuteRegion:  edit ([on = ! now.empty() && ! now[0].mute] (Clip& c) { c.mute = on; }); break;
        case cmdLoopRegion:  setLoop (! now.empty() && ! now[0].looped()); break;
        case cmdCopy:        copySelected(); break;
        case cmdPaste:       pasteAtPlayhead(); break;
        case cmdDuplicate:   duplicateSelected(); break;
        case cmdRepeat:      repeatDialog(); break;
        case cmdMarker:      addMarker (engine.position); break;
        case cmdMelodyne:    melodyneEdit(); break;
        case cmdSelectAll:
            for (auto* r : rows)
                for (auto& c : r->clips) picked.insert (c.id);
            repaint();
            break;
        default: return false;
    }
    return true;
}

// --- mouse ---

// the handles of a region (Studio One style): gain in the top middle, fade squares in the top corners (they sit where
// the fade ends), trim zones on the left and right edges. `which` gets the drag kind
inline bool Timeline::handleAt (const Row& r, const Clip& c, juce::Point<int> p, int& which) const
{
    const auto rc = clipRect (r, c);
    if (c.lock || ! rc.expanded (2).contains (p) || rc.getWidth() < 18) return false;

    const int fin = rc.getX() + (int) std::lround (c.fadeIn * pps), fout = rc.getRight() - (int) std::lround (c.fadeOut * pps);
    const int top = rc.getY() + 1;
    auto near = [&p, top] (int x) { return std::abs (p.x - x) <= 6 && p.y >= top - 2 && p.y <= top + 10; };
    if (near (juce::jlimit (rc.getX() + 4, rc.getRight() - 4, fin + 4)))  { which = Drag::fadeIn; return true; }
    if (near (juce::jlimit (rc.getX() + 4, rc.getRight() - 4, fout - 4))) { which = Drag::fadeOut; return true; }
    if (near (rc.getCentreX()) && rc.getWidth() >= 40)                    { which = Drag::gain; return true; }
    if (p.y > rc.getY() + rc.getHeight() / 2)
    {
        if (p.x <= rc.getX() + 5)     { which = Drag::trimStart; return true; }
        if (p.x >= rc.getRight() - 5) { which = Drag::trimEnd; return true; }
    }
    return false;
}

inline void Timeline::mouseMove (const juce::MouseEvent& e)
{
    showTool();
    auto shape = activeTool() == scissors ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor;
    hover = 0;
    if (activeTool() == pointer && e.x >= headW && e.y >= rulerH)
        if (auto* r = rowAtY (e.y); r != nullptr && e.y < laneTop (*r))
            if (const Clip* c = clipAt (*r, e.x))
            {
                int which = 0;
                hover = c->id;
                if (handleAt (*r, *c, e.getPosition(), which))
                    shape = which == Drag::gain ? juce::MouseCursor::UpDownResizeCursor
                           : which == Drag::trimStart || which == Drag::trimEnd ? juce::MouseCursor::LeftRightResizeCursor
                                                                                 : juce::MouseCursor::PointingHandCursor;
            }
    if (e.y < rulerH && e.x >= headW) shape = e.y < cycleBandH ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownLeftRightResizeCursor;
    setMouseCursor (shape);
    if (hover != hoverShown) { hoverShown = hover; repaint(); }
}

inline void Timeline::mouseDown (const juce::MouseEvent& e)
{
    drag = {};
    drag.downX = e.x;
    drag.downY = e.y;
    drag.startPps = pps;
    drag.startView = viewStart;
    drag.startScroll = scrollY;
    if (e.x < headW) return;

    if (e.mods.isMiddleButtonDown()) // pan the view
    {
        drag.kind = Drag::pan;
        return;
    }

    if (e.y < cycleBandH || (e.y < rulerH && e.mods.isShiftDown())) // the Cycle band: drag = new range, click = on/off
    {
        drag.kind = Drag::cycleSet;
        drag.anchorT = snap (juce::jmax (0.0, tOf (e.x)));
        drag.moved = false;
        return;
    }

    if (e.y < rulerH) // click = playhead; drag up/down = zoom, sideways = scroll (decided by the first movement)
    {
        drag.kind = Drag::ruler;
        drag.anchorT = tOf (e.x);
        engine.locate (juce::jmax (0.0, tOf (e.x)));
        repaint();
        return;
    }

    menuScreenPos = e.getScreenPosition();
    auto* r = rowAtY (e.y);
    if (r == nullptr)
    {
        picked.clear();
        repaint();
        if (e.mods.isPopupMenu()) showMenu (false, juce::jmax (0.0, snapped (tOf (e.x), e.mods)));
        return;
    }

    focus = r->ch;
    for (auto* x : rows) x->header->repaint();
    if (r->open && e.y >= laneTop (*r))
    {
        laneDown (*r, e);
        return;
    }

    const Clip* c = clipAt (*r, e.x);
    drag.from = drag.to = r;

    if (e.mods.isPopupMenu())
    {
        if (c != nullptr && picked.count (c->id) == 0) picked = { c->id };
        repaint();
        showMenu (c != nullptr, juce::jmax (0.0, snapped (tOf (e.x), e.mods)), c != nullptr ? fadeZoneAt (*r, *c, e.getPosition()) : 0);
        return;
    }

    if (activeTool() == scissors) // press, drag to the spot, release to cut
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

    int which = 0;
    if (handleAt (*r, *c, e.getPosition(), which)) // gain, fade or trim handle
    {
        drag.kind = (Drag::Kind) which;
        drag.id = c->id;
        drag.before = *c;
        if (picked.count (c->id) == 0) picked = { c->id };
        drag.others.clear(); // gain and fades go to every selected region at once
        if (drag.kind == Drag::gain || drag.kind == Drag::fadeIn || drag.kind == Drag::fadeOut)
            for (auto& o : selection (true))
                if (o.id != c->id) drag.others.push_back (o);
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
        drag.copy = e.mods.isAltDown(); // Alt-drag copies (Ctrl is the temporary Cut tool)
    }
    repaint();
}

// a gain, fade or trim handle moves; the row's copy of the region changes live, the engine gets it on mouse up
inline void Timeline::handleDrag (const juce::MouseEvent& e)
{
    Row* r = nullptr;
    size_t i = 0;
    if (! find (drag.id, r, i)) return;
    auto& c = r->clips[i];
    const auto& b = drag.before;
    const double t = snapping (e.mods) && drag.kind != Drag::fadeIn && drag.kind != Drag::fadeOut ? snapped (tOf (e.x), e.mods)
                                                                                                    : tOf (e.x);
    drag.moved = true;

    switch (drag.kind)
    {
        case Drag::gain:
        {
            const float per = e.mods.isShiftDown() ? 0.02f : 0.15f;
            c.gainDb = juce::jlimit (-60.0f, 24.0f, std::round ((b.gainDb - (float) e.getDistanceFromDragStartY() * per) * 10.0f) / 10.0f);
            for (auto& o : drag.others) // the same change in dB on the others
                if (auto* x = clipById (o.id)) x->gainDb = juce::jlimit (-60.0f, 24.0f, o.gainDb + (c.gainDb - b.gainDb));
            break;
        }
        case Drag::fadeIn:
            c.fadeIn = juce::jlimit (0.0, juce::jmax (0.0, b.total() - b.fadeOut), t - b.start);
            if (c.fadeIn * pps < 2.0) c.fadeIn = 0.0;
            for (auto& o : drag.others) // the same fade length on the others (as far as each one allows)
                if (auto* x = clipById (o.id)) x->fadeIn = juce::jlimit (0.0, juce::jmax (0.0, o.total() - o.fadeOut), c.fadeIn);
            break;
        case Drag::fadeOut:
            c.fadeOut = juce::jlimit (0.0, juce::jmax (0.0, b.total() - b.fadeIn), b.end() - t);
            if (c.fadeOut * pps < 2.0) c.fadeOut = 0.0;
            for (auto& o : drag.others)
                if (auto* x = clipById (o.id)) x->fadeOut = juce::jlimit (0.0, juce::jmax (0.0, o.total() - o.fadeIn), c.fadeOut);
            break;
        case Drag::trimStart:
        {
            // the start moves; the audio stays where it is in time (offset follows). not before the file's start
            double delta = t - b.start;
            delta = juce::jmax (delta, -b.offset, -b.start);
            delta = juce::jmin (delta, b.length - 0.01);
            c.start = b.start + delta;
            c.offset = b.offset + delta;
            c.length = b.length - delta;
            if (b.looped()) c.span = juce::jmax (c.length, b.span - delta);
            c.fadeIn = juce::jmin (b.fadeIn, c.total());
            break;
        }
        case Drag::trimEnd:
        {
            const double room = b.src->seconds() - b.offset; // audio left in the file
            if (b.looped()) c.span = juce::jmax (b.length, t - b.start);
            else c.length = juce::jlimit (0.01, juce::jmax (0.01, room), t - b.start);
            c.fadeOut = juce::jmin (b.fadeOut, c.total());
            break;
        }
        default: break;
    }
    repaint();
}

inline void Timeline::mouseDrag (const juce::MouseEvent& e)
{
    switch (drag.kind)
    {
        case Drag::ruler:
        {
            const int dx = e.x - drag.downX, dy = e.y - drag.downY;
            if (std::abs (dy) > 4 && std::abs (dy) > std::abs (dx)) { drag.kind = Drag::zoom; zoomDrag = true; }
            else engine.locate (juce::jmax (0.0, tOf (e.x)));
            repaint();
            break;
        }

        case Drag::cycleSet:
        {
            if (std::abs (e.x - drag.downX) < 4 && ! drag.moved) break;
            drag.moved = true;
            const double t = snap (juce::jmax (0.0, tOf (e.x)));
            engine.cycleStart = juce::jmin (drag.anchorT, t);
            engine.cycleEnd = juce::jmax (drag.anchorT, t);
            engine.cycle = true;
            if (onCycle) onCycle();
            repaint();
            break;
        }

        case Drag::zoom: // down = closer; the time under the press stays under the mouse, sideways scrolls
        {
            pps = juce::jlimit (4.0, 1200.0, drag.startPps * std::exp ((double) (e.y - drag.downY) * 0.012));
            viewStart = juce::jmax (0.0, drag.anchorT - (double) (e.x - headW) / pps);
            updateScroll();
            if (onZoom) onZoom (pps);
            repaint();
            break;
        }

        case Drag::pan:
            viewStart = juce::jmax (0.0, drag.startView - (double) (e.x - drag.downX) / pps);
            scrollY = drag.startScroll - (e.y - drag.downY);
            updateScroll();
            placeHeaders();
            repaint();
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
                    if (clipRect (*r, c).intersects (drag.box)) picked.insert (c.id);
            repaint();
            break;

        case Drag::point:
            pointDrag (e);
            break;

        case Drag::gain: case Drag::fadeIn: case Drag::fadeOut: case Drag::trimStart: case Drag::trimEnd:
            handleDrag (e);
            break;

        default:
            break;
    }
}

inline void Timeline::mouseUp (const juce::MouseEvent&)
{
    if (drag.kind == Drag::cycleSet && ! drag.moved) toggleCycle();
    if (drag.kind == Drag::clip && drag.moved) commitMove();
    else if (drag.kind == Drag::point) commitPoints();
    else if (drag.kind == Drag::cutting)
        change ([this, id = drag.id, t = drag.start] (size_t, std::vector<Clip>& list) { return cutAt (list, id, t); });
    else if ((drag.kind == Drag::gain || drag.kind == Drag::fadeIn || drag.kind == Drag::fadeOut || drag.kind == Drag::trimStart
              || drag.kind == Drag::trimEnd) && drag.moved)
    {
        Row* r = nullptr;
        size_t i = 0;
        if (find (drag.id, r, i))
        {
            std::map<int, Clip> edited { { r->clips[i].id, r->clips[i] } }; // the dragged region and the others: one undo step
            for (auto& o : drag.others)
                if (auto* x = clipById (o.id)) edited[o.id] = *x;
            for (auto& o : drag.others) // the undo step starts from the regions as they were
                if (auto* x = clipById (o.id)) *x = o;
            r->clips[i] = drag.before;
            change ([&edited] (size_t, std::vector<Clip>& list)
            {
                bool any = false;
                for (auto& c : list)
                    if (auto it = edited.find (c.id); it != edited.end()) { c = it->second; any = true; }
                return any;
            });
        }
    }
    zoomDrag = false;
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
        g.setColour (r->ch == focus ? theme::panel.withAlpha (0.6f) : theme::panel.withAlpha (0.42f));
        g.fillRect (headW, top, areaW(), r->ch->height - 1);
        g.setColour (juce::Colour (0xff0b0d10).withAlpha (0.6f));
        g.fillRect (headW, top + r->ch->height - 1, areaW(), 1);
    }

    drawGrid (g, cb, false);
    const bool moving = drag.kind == Drag::clip && drag.moved;

    for (auto* r : rows)
    {
        const int top = rulerH + r->y - scrollY;
        if (top >= cb.getBottom() || top + r->h <= cb.getY()) continue;

        for (auto& c : r->clips)
        {
            const auto rc = clipRect (*r, c);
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
                    paintClip (g, *to->ch, c, clipRect (*to, c), cb, true, 0.8f);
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
        paintCut (g, primary->clips[index], rowTop (*primary), primary->ch->height);
}

// the cut line, plus a magnifier with 50 ms of audio on each side
inline void Timeline::paintCut (juce::Graphics& g, const Clip& c, int top, int trackH) const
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
    g.setFont (Fonts::regular (10.0f));
    g.drawText (juce::String (drag.start, 3) + " s", box.withHeight (16), juce::Justification::centred);
}

inline void Timeline::paintClip (juce::Graphics& g, const Channel& ch, const Clip& c, juce::Rectangle<int> rc,
                                 juce::Rectangle<int> cb, bool sel, float alpha) const
{
    const auto base = c.mute ? juce::Colour (0xff6a7280) : c.colour.isTransparent() ? ch.colour : c.colour;
    const auto body = rc.toFloat();
    const float corner = 4.0f;

    // body: the colour at low strength, a stronger name strip on top
    g.setColour (base.withAlpha ((sel ? 0.5f : 0.32f) * alpha));
    g.fillRoundedRectangle (body, corner);
    const float stripH = juce::jmin (15.0f, body.getHeight() * 0.3f);
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (rc.withHeight ((int) stripH));
        g.setColour (base.withAlpha ((sel ? 0.95f : 0.75f) * alpha));
        g.fillRoundedRectangle (body, corner);
    }
    if (c.midi != nullptr) drawNotes (g, c, rc, alpha);
    else drawWave (g, c, rc, cb, c.mute ? alpha * 0.45f : alpha);

    // fades: the faded part is shaded grey above the curve, the curve itself is a thin line
    const auto wave = rc.withTrimmedTop ((int) stripH).toFloat();
    for (int side = 0; side < 2; ++side)
    {
        const double time = side == 0 ? c.fadeIn : c.fadeOut;
        if (time <= 0.0) continue;
        const int curve = side == 0 ? c.curveIn : c.curveOut;
        const float len = juce::jmin ((float) (time * pps), body.getWidth());
        juce::Path line, shade;
        for (int i = 0; i <= 24; ++i)
        {
            const float along = len * (float) i / 24.0f;
            const float x = side == 0 ? wave.getX() + along : wave.getRight() - along;
            const float y = wave.getBottom() - fadeShape (curve, i / 24.0) * wave.getHeight();
            if (i == 0) { line.startNewSubPath (x, y); shade.startNewSubPath (x, wave.getY()); shade.lineTo (x, y); }
            else { line.lineTo (x, y); shade.lineTo (x, y); }
        }
        const float endX = side == 0 ? wave.getX() + len : wave.getRight() - len;
        shade.lineTo (endX, wave.getY());
        shade.closeSubPath();
        g.setColour (juce::Colour (0xff0b0d10).withAlpha (0.45f * alpha));
        g.fillPath (shade);
        const bool speed = side == 0 ? c.speedIn : c.speedOut;
        g.setColour ((speed ? theme::accent : juce::Colours::white.withAlpha (0.8f)).withMultipliedAlpha (alpha));
        g.strokePath (line, juce::PathStrokeType (speed ? 1.6f : 1.2f));
    }

    if (c.looped()) // a line where each repeat starts
    {
        g.setColour (juce::Colour (0xff0d1014).withAlpha (alpha));
        for (double at = c.length; at < c.span - 1.0e-6 && c.length * pps >= 4.0; at += c.length)
            g.fillRect (rc.getX() + (int) std::lround (at * pps), rc.getY(), 2, rc.getHeight());
    }

    g.setColour (sel ? juce::Colours::white.withAlpha (alpha) : base.darker (0.4f).withAlpha (0.95f * alpha));
    g.drawRoundedRectangle (body.reduced (0.5f), corner, sel ? 1.6f : 1.0f);

    juce::String text = c.title();
    if (c.tag.isNotEmpty()) text << juce::String::fromUTF8 ("  ·  ") << c.tag; // BPM / key label
    if (c.lock) text = "[Lock] " + text;
    if (c.mute) text << "  Muted";
    if (c.looped()) text << "  Loop";
    if (c.reverse) text << "  Rev";
    if (std::abs (c.gainDb) >= 0.05f) text << "  " << juce::String (c.gainDb, 1) << " dB";
    if (std::abs (c.semis) >= 0.01f) text << "  " << juce::String (c.semis, 2) << " st";
    if (std::abs (c.stretch - 1.0) >= 0.0005) text << "  " << juce::String (c.stretch * 100.0, 1) << "%";
    g.setColour ((base.getPerceivedBrightness() > 0.6f ? juce::Colour (0xff15181c) : juce::Colours::white).withAlpha (alpha));
    g.setFont (Fonts::regular (11.0f));
    g.drawText (text, rc.reduced (5, 0).withHeight ((int) stripH), juce::Justification::centredLeft, true);

    if (hasFx (c) && rc.getWidth() >= 26)
    {
        const auto badge = fxBadge (rc);
        g.setColour ((hasFx (c, true) ? theme::accent : theme::dim).withAlpha (alpha));
        g.fillRoundedRectangle (badge.toFloat(), 3.0f);
        g.setColour (juce::Colour (0xff111111).withAlpha (alpha));
        g.setFont (Fonts::semibold (9.0f));
        g.drawText ("FX", badge, juce::Justification::centred);
    }

    // handles (under the mouse or selected): gain in the middle, fades in the corners
    if ((c.id == hover || sel) && ! c.lock && rc.getWidth() >= 18 && alpha > 0.5f)
    {
        // fades: round dots with a dark ring and a soft shadow; gain: a slim pill on the top edge (no squares)
        auto dot = [&g] (float x, float y, bool lit)
        {
            const juce::Rectangle<float> r (x - 4.5f, y - 0.5f, 9.0f, 9.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillEllipse (r.translated (0.0f, 1.0f).expanded (1.0f));
            g.setColour (juce::Colour (0xff0b0d10));
            g.fillEllipse (r.expanded (1.0f));
            g.setGradientFill (juce::ColourGradient (lit ? theme::accent.brighter (0.3f) : juce::Colours::white, 0.0f, r.getY(),
                                                     lit ? theme::accent : juce::Colour (0xffc9ced6), 0.0f, r.getBottom(), false));
            g.fillEllipse (r);
        };
        auto pill = [&g] (float x, float y, bool lit)
        {
            const juce::Rectangle<float> r (x - 9.0f, y + 1.0f, 18.0f, 5.0f);
            g.setColour (juce::Colour (0xff0b0d10));
            g.fillRoundedRectangle (r.expanded (1.0f), 3.5f);
            g.setColour (lit ? theme::accent.brighter (0.2f) : juce::Colours::white.withAlpha (0.92f));
            g.fillRoundedRectangle (r, 2.5f);
        };
        const float top = body.getY() + 1.5f;
        const float fin = body.getX() + (float) (c.fadeIn * pps), fout = body.getRight() - (float) (c.fadeOut * pps);
        dot (juce::jlimit (body.getX() + 5.0f, body.getRight() - 5.0f, fin + 4.0f), top, drag.kind == Drag::fadeIn && drag.id == c.id);
        dot (juce::jlimit (body.getX() + 5.0f, body.getRight() - 5.0f, fout - 4.0f), top, drag.kind == Drag::fadeOut && drag.id == c.id);
        if (rc.getWidth() >= 40) pill (body.getCentreX(), top, drag.kind == Drag::gain && drag.id == c.id);
    }

    // while the gain handle moves: the value in a bubble
    if (drag.kind == Drag::gain && (drag.id == c.id || std::any_of (drag.others.begin(), drag.others.end(), [&c] (const Clip& o) { return o.id == c.id; })))
    {
        // a thin line at the gain level: 0 dB a third of the way down, +24 dB at the top, -60 dB at the bottom
        const float k = c.gainDb >= 0.0f ? 1.0f / 3.0f * (1.0f - c.gainDb / 24.0f) : 1.0f / 3.0f + (2.0f / 3.0f) * (-c.gainDb / 60.0f);
        const float y = body.getY() + 6.0f + k * (body.getHeight() - 8.0f);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.drawHorizontalLine (juce::roundToInt (y), body.getX() + 2.0f, body.getRight() - 2.0f);
    }
    if (drag.kind == Drag::gain && drag.id == c.id)
    {
        const auto text2 = (c.gainDb > 0.0f ? "+" : "") + juce::String (c.gainDb, 1) + " dB";
        const juce::Rectangle<float> bubble (body.getCentreX() - 34.0f, body.getY() + 12.0f, 68.0f, 20.0f);
        g.setColour (juce::Colour (0xee101317));
        g.fillRoundedRectangle (bubble, 4.0f);
        g.setColour (theme::accent);
        g.drawRoundedRectangle (bubble, 4.0f, 1.0f);
        g.setColour (theme::text);
        Fonts::drawTabular (g, text2, bubble, juce::Justification::centred, Fonts::medium (12.0f));
    }
    if ((drag.kind == Drag::fadeIn || drag.kind == Drag::fadeOut) && drag.id == c.id)
    {
        const double v = drag.kind == Drag::fadeIn ? c.fadeIn : c.fadeOut;
        const juce::Rectangle<float> bubble (drag.kind == Drag::fadeIn ? body.getX() + 6.0f : body.getRight() - 80.0f,
                                             body.getY() + 12.0f, 74.0f, 20.0f);
        g.setColour (juce::Colour (0xee101317));
        g.fillRoundedRectangle (bubble, 4.0f);
        g.setColour (theme::text);
        Fonts::drawTabular (g, juce::String (juce::roundToInt (v * 1000.0)) + " ms", bubble, juce::Justification::centred,
                            Fonts::medium (12.0f));
    }
}

// a MIDI region: its notes as short bars, pitch range fitted to the region's height
inline void Timeline::drawNotes (juce::Graphics& g, const Clip& c, juce::Rectangle<int> rc, float alpha) const
{
    const auto& notes = c.midi->notes;
    if (notes.empty()) return;
    int lo = 127, hi = 0;
    for (auto& n : notes) { lo = juce::jmin (lo, n.pitch); hi = juce::jmax (hi, n.pitch); }
    lo -= 2; hi += 2;
    const auto area = rc.withTrimmedTop ((int) juce::jmin (15.0f, (float) rc.getHeight() * 0.3f)).reduced (0, 2).toFloat();
    const float rowH = juce::jmax (1.5f, area.getHeight() / (float) juce::jmax (1, hi - lo));
    const double spb = 60.0 / engine.bpm.load();
    g.setColour (juce::Colours::white.withAlpha (0.8f * alpha));
    const int reps = c.looped() ? (int) std::ceil (c.span / c.length - 1.0e-9) : 1;
    for (int r = 0; r < reps; ++r)
        for (auto& n : notes)
        {
            const double t = n.beat * spb - c.offset, e = t + n.len * spb;
            if (e <= 0.0 || t >= c.length) continue;
            const double t0 = r * c.length + juce::jmax (0.0, t), t1 = r * c.length + juce::jmin (c.length, e);
            if (t0 >= c.total()) break;
            const float x = area.getX() + (float) (t0 * pps), w = juce::jmax (2.0f, (float) ((t1 - t0) * pps) - 1.0f);
            const float y = area.getBottom() - (float) (n.pitch - lo) * rowH;
            g.fillRect (x, y - rowH, w, juce::jmax (1.5f, rowH - 0.5f));
        }
}

// zoomed out: the peak overview (exact per 256 samples); zoomed in: the samples themselves
inline void Timeline::drawWave (juce::Graphics& g, const Clip& c, juce::Rectangle<int> rc, juce::Rectangle<int> cb,
                                float alpha) const
{
    const auto& a = c.src->audio;
    const int len = a.getNumSamples();
    if (len < 2) return;

    const float* l = a.getReadPointer (0);
    const float* r = a.getReadPointer (1);
    const auto wave = rc.withTrimmedTop ((int) juce::jmin (15.0f, (float) rc.getHeight() * 0.3f)).reduced (0, 2);
    const float mid = (float) wave.getCentreY(), half = (float) wave.getHeight() * 0.5f;
    const float gain = juce::Decibels::decibelsToGain (c.gainDb);
    const int x0 = juce::jmax (rc.getX(), cb.getX()), x1 = juce::jmin (rc.getRight(), cb.getRight());

    const bool overview = c.src->rate / pps >= 2.0 * Peaks::block;
    const Peaks* peaks = overview ? &peaksFor (c.src) : nullptr;

    g.setColour (juce::Colours::white.withAlpha (0.55f * alpha));
    for (int x = x0; x < x1; ++x)
    {
        const double rel = (double) (x - rc.getX()) / pps;
        const double s0 = (c.offset + clipSourceTime (c, rel)) * c.src->rate;
        const double s1 = (c.offset + clipSourceTime (c, rel + 1.0 / pps)) * c.src->rate;
        const int i0 = (int) juce::jlimit (0.0, (double) (len - 1), juce::jmin (s0, s1));
        const int i1 = (int) juce::jlimit ((double) (i0 + 1), (double) len, std::ceil (juce::jmax (s0, s1, s0 + 1.0)));

        float lo = 0.0f, hi = 0.0f;
        if (peaks != nullptr)
        {
            const int b0 = i0 / Peaks::block, b1 = juce::jmin ((int) peaks->lo.size(), (i1 + Peaks::block - 1) / Peaks::block);
            for (int b = b0; b < b1; ++b)
            {
                lo = juce::jmin (lo, peaks->lo[(size_t) b]);
                hi = juce::jmax (hi, peaks->hi[(size_t) b]);
            }
        }
        else
            for (int i = i0; i < i1; ++i)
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

// --- MIDI regions ---

// the piano roll (or, on a Drum Rack track, the step sequencer) of a MIDI region; one editor window at a time
inline void Timeline::openMidiEditor (int id)
{
    Row* row = nullptr;
    size_t index = 0;
    if (! find (id, row, index)) return;

    MidiHost host;
    host.engine = &engine;
    juce::Component::SafePointer<Timeline> safe (this);
    host.get = [safe, id] () -> std::optional<Clip>
    {
        Row* r = nullptr;
        size_t i = 0;
        if (safe == nullptr || ! safe->find (id, r, i)) return std::nullopt;
        return r->clips[i];
    };
    host.channel = [safe, id] () -> Channel*
    {
        Row* r = nullptr;
        size_t i = 0;
        return safe != nullptr && safe->find (id, r, i) ? r->ch : nullptr;
    };
    host.commit = [safe, id] (std::shared_ptr<const MidiData> m)
    {
        if (safe == nullptr) return;
        safe->change ([id, m] (size_t, std::vector<Clip>& list)
        {
            for (auto& c : list)
                if (c.id == id) { c.midi = m; return true; }
            return false;
        });
    };
    host.playStop = [safe] { if (safe != nullptr) { if (safe->engine.playing) safe->engine.stopOrRewind(); else safe->engine.play(); } };
    host.resize = [safe, id] (double seconds)
    {
        if (safe == nullptr) return;
        safe->change ([id, seconds] (size_t, std::vector<Clip>& list)
        {
            for (auto& c : list)
                if (c.id == id) { c.length = seconds; return true; }
            return false;
        });
    };

    const bool drums = row->ch->instrument != nullptr && dynamic_cast<DrumRack*> (row->ch->instrument->plugin.get()) != nullptr;
    engine.liveTarget = row->ch;
    midiEditor = std::make_unique<MidiEditorWindow> (host, drums, row->ch->name + " - " + row->clips[index].title());
    midiEditor->toFront (true);
}

// an empty MIDI region of one bar at `at` (seconds); opened in its editor
inline void Timeline::newMidiRegion (Row& r, double at, bool open)
{
    const double bar = engine.beatSeconds() * engine.beats.load();
    auto clip = engine.makeClip (silentSource ("MIDI"), at);
    clip.length = bar;
    clip.name = "MIDI";
    clip.midi = std::make_shared<MidiData>();
    const int id = clip.id;
    Channel* ch = r.ch;
    change ([ch, clip, this] (size_t row, std::vector<Clip>& list)
    {
        if (rows[(int) row]->ch != ch) return false;
        list.push_back (clip);
        return true;
    });
    picked = { id };
    focus = ch;
    if (open) openMidiEditor (id);
}

// every note of the selected MIDI regions starts on the grid (beats)
inline void Timeline::quantizeMidi (double grid)
{
    edit ([grid] (Clip& c)
    {
        if (c.midi == nullptr) return;
        auto m = std::make_shared<MidiData> (*c.midi);
        for (auto& n : m->notes) n.beat = juce::jmax (0.0, std::round (n.beat / grid) * grid);
        m->sort();
        c.midi = m;
    });
}
