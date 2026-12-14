#pragma once
// Reverse Reverb on the Tracks area: the window, the render and the double-click. included at the end of Timeline.h.
// the swell is a new region (own audio file); the original region is not touched. one undo step

// the settings of a Reverse Reverb region, or nullptr when it was edited so much that it is no longer the rendered swell
inline const RevSetup* Timeline::revOf (const Clip& c) const
{
    if (c.rev == nullptr || c.original()->file != c.rev->resultFile || c.offset > 1.0e-4
        || std::abs (c.length - c.original()->seconds()) > 1.0e-3)
        return nullptr;
    return c.rev.get();
}

inline void Timeline::openReverse (const Clip& c)
{
    Row* row = nullptr;
    size_t i = 0;
    if (! find (c.id, row, i)) return;

    RevParams p;
    Clip origin = c;
    int existing = 0;

    if (const auto* setup = revOf (c)) // open again: its settings, and the region it came from as it is now
    {
        p = setup->p;
        origin = setup->origin;
        existing = c.id;

        Row* live = nullptr;
        size_t k = 0;
        if (find (origin.id, live, k)) origin = live->clips[k];
    }
    else
    {
        p.bpm = engine.bpm;
        p.barQuarters = engine.beats.load() * 4.0 / engine.unit.load();
    }
    origin.rev = nullptr;

    juce::StringArray names;
    for (auto* r : rows) names.add (r->ch->name);

    // not modal: the VST3 reverb's own window opens on top of it and stays usable
    juce::Component::SafePointer<Timeline> safe (this);
    new ToolWindow ("Reverse Reverb", new ReverseDialog (engine, library, origin, p, names, rows.indexOf (row),
                                                         [safe, origin, existing] (const RevParams& np, int track)
                                                         {
                                                             if (safe != nullptr) safe->applyReverse (np, origin, existing, track);
                                                         }));
}

inline void Timeline::applyReverse (const RevParams& p, const Clip& origin, int existingId, int targetRow)
{
    RevOut out;
    juce::String error;
    if (! renderReverseReverb (p, origin, library != nullptr ? &library->format : nullptr, out, error))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Reverse Reverb", error);
        return;
    }

    auto src = engine.writeNewSource (out.wet, out.rate, origin.title() + " reverse reverb");
    if (src == nullptr) { writeFailed(); return; }

    auto setup = std::make_shared<RevSetup>();
    setup->p = p;
    setup->origin = origin;
    setup->resultFile = src->file;

    Clip swell = engine.makeClip (src, out.start);
    swell.colour = origin.colour;
    swell.name = origin.title() + " Rev";
    swell.rev = setup;

    const int id = swell.id;
    change ([&] (size_t row, std::vector<Clip>& list)
    {
        bool any = false;
        if (existingId != 0) // re-render: the old swell goes
        {
            const auto before = list.size();
            list.erase (std::remove_if (list.begin(), list.end(), [existingId] (const Clip& c) { return c.id == existingId; }),
                        list.end());
            any = list.size() != before;
        }
        if ((int) row == targetRow)
        {
            list.push_back (swell);
            any = true;
        }
        return any;
    });

    picked = { id };
    repaint();
}

inline void Timeline::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (activeTool() == scissors || e.mods.isPopupMenu() || e.x < headW || e.x >= headW + areaW() || e.y < rulerH
        || e.y >= rulerH + areaH())
        return;

    auto* r = rowAtY (e.y);
    if (r == nullptr || (r->open && e.y >= laneTop (*r))) return;
    const Clip* c = clipAt (*r, e.x);
    if (c == nullptr) // an instrument track: a new one-bar MIDI region here
    {
        if (r->ch->kind == ChannelKind::instrument) newMidiRegion (*r, juce::jmax (0.0, std::floor (tOf (e.x) / gridStep()) * gridStep()));
        return;
    }
    if (c->midi != nullptr) { openMidiEditor (c->id); return; }

    const bool onBadge = hasFx (*c) && fxBadge (clipRect (*r, *c)).contains (e.getPosition());
    if (! onBadge && revOf (*c) != nullptr) openReverse (*c);
    else if (hasFx (*c)) openEventFx (c->id);
}
