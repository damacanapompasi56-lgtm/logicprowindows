#pragma once
#include "Engine.h"
#include "ReverseReverb.h"

// project files are JSON: channels, faders, audio paths, plug-ins with their state, sends and routing
namespace project
{
    using juce::var;

    inline int busIndex (const Engine& e, const Channel* c)
    {
        for (size_t i = 0; i < e.buses.size(); ++i)
            if (e.buses[i].get() == c) return (int) i;
        return -1;
    }

    inline var fxToVar (const EventSetup& fx)
    {
        auto* o = new juce::DynamicObject();
        for (int k = 0; k < 2; ++k)
        {
            juce::Array<var> slots;
            for (auto& s : fx.chain[k])
            {
                if (s.desc.name.isEmpty()) { slots.add (var()); continue; }
                auto* so = new juce::DynamicObject();
                so->setProperty ("desc", s.desc.createXml()->toString());
                so->setProperty ("state", s.state.toBase64Encoding());
                so->setProperty ("bypass", s.bypass);
                slots.add (var (so));
            }
            o->setProperty (k == 0 ? "pre" : "post", slots);
            o->setProperty (k == 0 ? "preOff" : "postOff", fx.off[k]);
        }
        return var (o);
    }

    // also reads older projects: one chain ("slots") switched to Pre- or Post-Strip ("post")
    inline std::shared_ptr<const EventSetup> fxFromVar (const var& v)
    {
        auto fx = std::make_shared<EventSetup>();
        auto readSlots = [] (const var& list, std::vector<EventSetup::Slot>& into)
        {
            if (auto* a = list.getArray())
                for (auto& sv : *a)
                {
                    EventSetup::Slot slot;
                    auto xml = juce::parseXML (sv.getProperty ("desc", var()).toString());
                    if (xml != nullptr && slot.desc.loadFromXml (*xml))
                    {
                        slot.state.fromBase64Encoding (sv.getProperty ("state", var()).toString());
                        slot.bypass = (bool) sv.getProperty ("bypass", false);
                    }
                    into.push_back (slot);
                }
        };
        if (v.hasProperty ("slots")) // older format
            readSlots (v.getProperty ("slots", var()), fx->chain[(bool) v.getProperty ("post", false) ? 1 : 0]);
        else
        {
            if (v.getProperty ("post", var()).isArray()) readSlots (v.getProperty ("post", var()), fx->chain[1]);
            readSlots (v.getProperty ("pre", var()), fx->chain[0]);
            fx->off[0] = (bool) v.getProperty ("preOff", false);
            fx->off[1] = (bool) v.getProperty ("postOff", false);
        }
        for (auto& ch : fx->chain)
            while (! ch.empty() && ch.back().desc.name.isEmpty()) ch.pop_back();
        return fx;
    }

    inline var describe (Engine& e, Channel& c, const juce::File& dir)
    {
        auto* o = new juce::DynamicObject();
        var v (o);
        o->setProperty ("name", c.name);
        o->setProperty ("kind", (int) c.kind);
        o->setProperty ("height", c.height);
        o->setProperty ("colour", c.colour.toString());
        o->setProperty ("gain", (double) c.gain.load());
        o->setProperty ("pan", (double) c.pan.load());
        o->setProperty ("mute", c.mute.load());
        o->setProperty ("solo", c.solo.load());
        o->setProperty ("mono", c.mono.load());
        o->setProperty ("invert", c.invert.load());
        o->setProperty ("group", c.group);
        o->setProperty ("output", busIndex (e, c.output));

        o->setProperty ("input", c.inputSel.load());
        o->setProperty ("auto", c.autoMode.load());
        o->setProperty ("midiChannel", c.midiChannel.load());
        if (c.instrument != nullptr && c.instrument->plugin != nullptr)
        {
            juce::MemoryBlock state;
            c.instrument->plugin->getStateInformation (state);
            auto* io = new juce::DynamicObject();
            io->setProperty ("desc", c.instrument->plugin->getPluginDescription().createXml()->toString());
            io->setProperty ("state", state.toBase64Encoding());
            o->setProperty ("instrument", var (io));
        }

        juce::Array<var> regions, lanes;
        for (auto& clip : e.getClips (c))
        {
            const auto source = clip.original()->file;
            auto* co = new juce::DynamicObject();
            if (clip.midi != nullptr) // notes as beat, length, pitch, velocity, ...
            {
                juce::Array<var> notes;
                for (auto& nt : clip.midi->notes)
                {
                    notes.add (nt.beat);
                    notes.add (nt.len);
                    notes.add (nt.pitch);
                    notes.add ((double) nt.vel);
                }
                co->setProperty ("midi", notes);
            }
            else
            {
                co->setProperty ("file", source.getFullPathName());
                co->setProperty ("fileRel", source.getRelativePathFrom (dir)); // fallback if the project folder moves
            }
            co->setProperty ("start", clip.start);
            co->setProperty ("offset", clip.offset);
            co->setProperty ("length", clip.length);
            co->setProperty ("name", clip.name);
            if (clip.tag.isNotEmpty()) co->setProperty ("tag", clip.tag);
            co->setProperty ("colour", clip.colour.toString());
            co->setProperty ("span", clip.span);
            co->setProperty ("gainDb", (double) clip.gainDb);
            co->setProperty ("fadeIn", clip.fadeIn);
            co->setProperty ("fadeOut", clip.fadeOut);
            co->setProperty ("curveIn", clip.curveIn);
            co->setProperty ("curveOut", clip.curveOut);
            co->setProperty ("reverse", clip.reverse);
            co->setProperty ("stretch", clip.stretch);
            co->setProperty ("semis", (double) clip.semis);
            co->setProperty ("mute", clip.mute);
            co->setProperty ("lock", clip.lock);
            co->setProperty ("speedIn", clip.speedIn);
            co->setProperty ("speedOut", clip.speedOut);
            if (clip.rev != nullptr) co->setProperty ("rev", revio::toVar (*clip.rev));
            const auto fx = clip.run != nullptr ? e.snapshotFx (*clip.run) : clip.fx;
            if (fx != nullptr) co->setProperty ("fx", fxToVar (*fx));
            if (clip.melodyneState.getSize() > 0) co->setProperty ("melodyne", clip.melodyneState.toBase64Encoding());
            if (clip.melodyneArchive.getSize() > 0) co->setProperty ("melodyneArchive", clip.melodyneArchive.toBase64Encoding());
            regions.add (var (co));
        }

        for (auto& lane : e.getLanes (c))
        {
            juce::Array<var> pts; // time, value, time, value, ...
            for (auto& p : lane.pts)
            {
                pts.add (p.t);
                pts.add ((double) p.v);
            }

            auto* lo = new juce::DynamicObject();
            lo->setProperty ("kind", lane.key.kind);
            lo->setProperty ("slot", lane.key.slot);
            lo->setProperty ("param", lane.key.param);
            lo->setProperty ("name", lane.name);
            lo->setProperty ("points", pts);
            lanes.add (var (lo));
        }

        o->setProperty ("clips", regions);
        o->setProperty ("lanes", lanes);

        juce::Array<var> sends, inserts;
        for (auto& sp : c.sends)
        {
            auto& s = *sp;
            auto* so = new juce::DynamicObject();
            so->setProperty ("target", busIndex (e, s.target));
            so->setProperty ("gain", (double) s.gain.load());
            so->setProperty ("pre", s.pre.load());
            sends.add (var (so));
        }

        for (auto& slot : c.inserts)
        {
            if (slot == nullptr || slot->plugin == nullptr) { inserts.add (var()); continue; }

            juce::MemoryBlock state;
            slot->plugin->getStateInformation (state);
            auto* io = new juce::DynamicObject();
            io->setProperty ("desc", slot->plugin->getPluginDescription().createXml()->toString());
            io->setProperty ("state", state.toBase64Encoding());
            io->setProperty ("bypass", slot->bypass.load());
            inserts.add (var (io));
        }

        o->setProperty ("sends", sends);
        o->setProperty ("inserts", inserts);
        return v;
    }

    inline var save (Engine& e, const juce::File& dir)
    {
        auto* o = new juce::DynamicObject();
        var root (o);
        juce::Array<var> tracks, buses;
        for (auto& c : e.tracks) tracks.add (describe (e, *c, dir));
        for (auto& c : e.buses)  buses.add (describe (e, *c, dir));

        o->setProperty ("format", PROJECT_FORMAT);
        o->setProperty ("version", 2);
        o->setProperty ("bpm", e.bpm.load());
        if (e.cycleValid())
            o->setProperty ("cycle", juce::Array<juce::var> { (bool) e.cycle, e.cycleStart.load(), e.cycleEnd.load() });
        o->setProperty ("beats", e.beats.load());
        o->setProperty ("unit", e.unit.load());
        o->setProperty ("tracks", tracks);
        o->setProperty ("buses", buses);
        o->setProperty ("master", describe (e, e.master, dir));
        juce::Array<var> marks;
        for (auto& m : e.markers)
        {
            auto* mo = new juce::DynamicObject();
            mo->setProperty ("t", m.t);
            mo->setProperty ("name", m.name);
            marks.add (var (mo));
        }
        o->setProperty ("markers", marks);
        return root;
    }

    // replaces the whole engine content; returns what could not be restored (empty = all good)
    inline juce::String load (Engine& e, juce::AudioPluginFormat& format, const var& root, const juce::File& dir)
    {
        juce::StringArray problems;
        e.clear();
        e.bpm = juce::jlimit (20.0, 300.0, (double) root.getProperty ("bpm", 120.0));
        const auto cycVar = root.getProperty ("cycle", {});
        if (const auto* cyc = cycVar.getArray(); cyc != nullptr && cyc->size() == 3)
        {
            e.cycle = (bool) (*cyc)[0];
            e.cycleStart = (double) (*cyc)[1];
            e.cycleEnd = (double) (*cyc)[2];
        }
        else
        {
            e.cycle = false;
            e.cycleStart = e.cycleEnd = 0.0;
        }
        e.beats = juce::jlimit (1, 32, (int) root.getProperty ("beats", 4));
        e.unit = juce::jlimit (1, 32, (int) root.getProperty ("unit", 4));
        if (auto* marks = root.getProperty ("markers", var()).getArray())
            for (auto& mv : *marks)
                e.markers.push_back ({ (double) mv.getProperty ("t", 0.0), mv.getProperty ("name", "").toString() });

        auto restore = [&] (Channel& c, const var& v)
        {
            c.name = v.getProperty ("name", c.name).toString();
            c.height = juce::jlimit (36, 400, (int) v.getProperty ("height", 76));
            c.colour = juce::Colour::fromString (v.getProperty ("colour", c.colour.toString()).toString());
            c.gain = (float) (double) v.getProperty ("gain", 1.0);
            c.pan = (float) (double) v.getProperty ("pan", 0.0);
            c.mute = (bool) v.getProperty ("mute", false);
            c.solo = (bool) v.getProperty ("solo", false);
            c.mono = (bool) v.getProperty ("mono", false);
            c.invert = (bool) v.getProperty ("invert", false);
            c.group = juce::jlimit (0, 8, (int) v.getProperty ("group", 0));

            c.inputSel = juce::jlimit (0, 2, (int) v.getProperty ("input", 0));
            c.midiChannel = juce::jlimit (1, 16, (int) v.getProperty ("midiChannel", 1));
            if (const auto iv = v.getProperty ("instrument", var()); iv.isObject())
            {
                juce::PluginDescription d;
                auto xml = juce::parseXML (iv.getProperty ("desc", var()).toString());
                if (xml != nullptr && d.loadFromXml (*xml))
                {
                    juce::MemoryBlock state;
                    state.fromBase64Encoding (iv.getProperty ("state", var()).toString());
                    juce::String error;
                    if (auto inst = e.makeInsert (format, d, error, state.getSize() > 0 ? &state : nullptr))
                        e.setInstrument (c, std::move (inst));
                    else
                        problems.add (tr ("Enstrüman ") + d.name + " (" + c.name + "): " + error);
                }
            }

            const auto regions = v.getProperty ("clips", var());
            if (auto* a = regions.getArray())
            {
                std::vector<Clip> clips;
                for (auto& cv : *a)
                {
                    const auto path = cv.getProperty ("file", var()).toString();
                    std::shared_ptr<MidiData> notes;
                    if (auto* m = cv.getProperty ("midi", var()).getArray())
                    {
                        notes = std::make_shared<MidiData>();
                        for (int i = 0; i + 3 < m->size(); i += 4)
                            notes->notes.push_back ({ (double) m->getReference (i), (double) m->getReference (i + 1),
                                                      juce::jlimit (0, 127, (int) m->getReference (i + 2)),
                                                      (float) (double) m->getReference (i + 3) });
                        notes->sort();
                    }
                    if (path.isEmpty() && notes == nullptr) continue;
                    if (notes != nullptr)
                    {
                        auto clip = e.makeClip (silentSource ("MIDI"), 0.0);
                        clip.midi = notes;
                        clip.start = (double) cv.getProperty ("start", 0.0);
                        clip.offset = (double) cv.getProperty ("offset", 0.0);
                        clip.length = (double) cv.getProperty ("length", 1.0);
                        clip.span = (double) cv.getProperty ("span", 0.0);
                        clip.name = cv.getProperty ("name", "").toString();
                    clip.tag = cv.getProperty ("tag", "").toString();
                        clip.colour = juce::Colour::fromString (cv.getProperty ("colour", "0").toString());
                        clip.mute = (bool) cv.getProperty ("mute", false);
                        clip.lock = (bool) cv.getProperty ("lock", false);
                        clips.push_back (clip);
                        continue;
                    }

                    auto f = juce::File (path);
                    if (! f.existsAsFile())
                        f = dir.getChildFile (cv.getProperty ("fileRel", var()).toString());

                    std::shared_ptr<const Source> src = f.existsAsFile() ? e.readSource (f) : nullptr;
                    if (src == nullptr)
                    {
                        problems.addIfNotAlreadyThere ("Missing audio: " + path);
                        auto silent = std::make_shared<Source>(); // keeps the reference so saving does not lose it
                        silent->audio.setSize (2, 0);
                        silent->file = juce::File (path);
                        silent->name = silent->file.getFileNameWithoutExtension() + " (missing)";
                        src = silent;
                    }

                    auto clip = e.makeClip (src, 0.0);
                    clip.start = (double) cv.getProperty ("start", 0.0);
                    clip.offset = (double) cv.getProperty ("offset", 0.0);
                    clip.length = (double) cv.getProperty ("length", 0.0);
                    clip.name = cv.getProperty ("name", "").toString();
                    clip.tag = cv.getProperty ("tag", "").toString();
                    clip.colour = juce::Colour::fromString (cv.getProperty ("colour", "0").toString());
                    clip.span = (double) cv.getProperty ("span", 0.0);
                    clip.gainDb = (float) (double) cv.getProperty ("gainDb", 0.0);
                    clip.fadeIn = (double) cv.getProperty ("fadeIn", 0.0);
                    clip.fadeOut = (double) cv.getProperty ("fadeOut", 0.0);
                    clip.curveIn = (int) cv.getProperty ("curveIn", 0);
                    clip.curveOut = (int) cv.getProperty ("curveOut", 0);
                    clip.reverse = (bool) cv.getProperty ("reverse", false);
                    clip.stretch = juce::jlimit (0.25, 4.0, (double) cv.getProperty ("stretch", 1.0));
                    clip.semis = (float) juce::jlimit (-24.0, 24.0, (double) cv.getProperty ("semis", 0.0));
                    clip.mute = (bool) cv.getProperty ("mute", false);
                    clip.lock = (bool) cv.getProperty ("lock", false);
                    clip.speedIn = (bool) cv.getProperty ("speedIn", false);
                    clip.speedOut = (bool) cv.getProperty ("speedOut", false);
                    e.conform (clip);
                    if (cv.hasProperty ("rev")) clip.rev = revio::fromVar (e, cv.getProperty ("rev", var()), src->file);
                    if (cv.hasProperty ("fx")) clip.fx = fxFromVar (cv.getProperty ("fx", var()));
                    if (cv.hasProperty ("melodyne"))
                        clip.melodyneState.fromBase64Encoding (cv.getProperty ("melodyne", var()).toString());
                    if (cv.hasProperty ("melodyneArchive"))
                        clip.melodyneArchive.fromBase64Encoding (cv.getProperty ("melodyneArchive", var()).toString());
                    clips.push_back (clip);
                }
                e.setClips (c, std::move (clips));
            }

            const auto laneList = v.getProperty ("lanes", var());
            if (auto* a = laneList.getArray())
                for (auto& lv : *a)
                {
                    const LaneKey key { (int) lv.getProperty ("kind", 0), (int) lv.getProperty ("slot", 0),
                                        (int) lv.getProperty ("param", 0) };
                    std::vector<AutoPoint> pts;
                    const auto flat = lv.getProperty ("points", var());
                    if (auto* p = flat.getArray())
                        for (int i = 0; i + 1 < p->size(); i += 2)
                            pts.push_back (AutoPoint { (double) p->getReference (i), (float) (double) p->getReference (i + 1) });
                    e.setPoints (c, key, std::move (pts), lv.getProperty ("name", var()).toString());
                }
            e.setAutoMode (c, juce::jlimit (0, 4, (int) v.getProperty ("auto", 0)));

            const auto list = v.getProperty ("inserts", var());
            if (auto* a = list.getArray())
                for (int i = 0; i < a->size(); ++i)
                {
                    const auto& iv = a->getReference (i);
                    if (! iv.isObject()) continue;

                    juce::PluginDescription d;
                    auto xml = juce::parseXML (iv.getProperty ("desc", var()).toString());
                    if (xml == nullptr || ! d.loadFromXml (*xml))
                    {
                        problems.add ("Unreadable plug-in on " + c.name);
                        continue;
                    }

                    juce::MemoryBlock state;
                    state.fromBase64Encoding (iv.getProperty ("state", var()).toString());
                    juce::String error;
                    auto insert = e.makeInsert (format, d, error, state.getSize() > 0 ? &state : nullptr);
                    if (insert == nullptr)
                    {
                        problems.add ("Plug-in " + d.name + " on " + c.name + ": " + error);
                        continue;
                    }

                    insert->bypass = (bool) iv.getProperty ("bypass", false);
                    e.setInsert (c, i, std::move (insert));
                }
        };

        const auto busList = root.getProperty ("buses", var());
        const auto trackList = root.getProperty ("tracks", var());
        auto create = [&] (bool bus, const var& list)
        {
            if (auto* a = list.getArray())
                for (auto& v : *a)
                {
                    // older projects have no kind: their buses were aux channels, their tracks audio
                    auto kind = (ChannelKind) juce::jlimit (0, 3, (int) v.getProperty ("kind", bus ? 2 : 0));
                    if (bus != (kind == ChannelKind::aux || kind == ChannelKind::bus)) kind = bus ? ChannelKind::aux : ChannelKind::audio;
                    restore (e.add (kind), v);
                }
        };
        create (true, busList);
        create (false, trackList);
        restore (e.master, root.getProperty ("master", var()));

        // routing last, when every bus exists; only forward targets are accepted (no feedback loops)
        auto route = [&] (Channel& c, const var& v)
        {
            auto pick = [&] (const var& index) -> Channel*
            {
                const int i = (int) index;
                const auto allowed = e.targetsFor (c);
                if (i < 0 || i >= (int) e.buses.size()) return nullptr;
                auto* bus = e.buses[(size_t) i].get();
                return std::find (allowed.begin(), allowed.end(), bus) != allowed.end() ? bus : nullptr;
            };

            e.route (c.output, pick (v.getProperty ("output", -1)));

            const auto sends = v.getProperty ("sends", var());
            if (auto* a = sends.getArray())
                for (int i = 0; i < a->size(); ++i)
                {
                    const auto& sv = a->getReference (i);
                    auto& s = e.ensureSend (c, i);
                    e.route (s.target, pick (sv.getProperty ("target", -1)));
                    s.gain = (float) (double) sv.getProperty ("gain", 0.25);
                    s.pre = (bool) sv.getProperty ("pre", false);
                }
        };

        auto each = [&] (auto& channels, const var& list)
        {
            if (auto* a = list.getArray())
                for (size_t i = 0; i < channels.size() && (int) i < a->size(); ++i)
                    route (*channels[i], a->getReference ((int) i));
        };
        each (e.buses, busList);
        each (e.tracks, trackList);

        problems.addArray (e.fxProblems);
        e.fxProblems.clear();
        return problems.joinIntoString ("\n");
    }
}

inline bool projectSelfTest()
{
    Engine e;
    e.prepare (44100.0, 512);
    for (int i = 0; i < 8; ++i) e.add (ChannelKind::audio);
    auto& bus = e.add (ChannelKind::bus);
    bus.name = "Drums";
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory);
    juce::TemporaryFile wavFile (".wav"); // a region, a lane and the tempo must survive the round trip
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream (wavFile.getFile().createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer;
        if (stream != nullptr) writer.reset (writerFor (wav, stream.get(), 44100.0, 2, 16, 0));
        if (writer == nullptr) return false;
        stream.release(); // the writer owns it now
        juce::AudioBuffer<float> silence (2, 4410);
        silence.clear();
        writer->writeFromAudioSampleBuffer (silence, 0, 4410);
    }
    auto src = e.readSource (wavFile.getFile());
    if (src == nullptr) return false;
    auto region = e.makeClip (src, 2.0);
    region.offset = 0.01;
    region.length = 0.05;
    auto fx = std::make_shared<EventSetup>();
    fx->off[1] = true;
    region.fx = fx;
    e.setClips (*e.tracks[2], { region });
    e.setPoints (*e.tracks[2], LaneKey { 1, 0, 0 }, { { 0.0, -1.0f }, { 4.0, 1.0f } }, "Pan");
    e.setAutoMode (*e.tracks[2], autoRead);
    e.bpm = 90.0;
    e.beats = 3;
    e.unit = 8;

    auto& kick = *e.tracks[1];
    kick.name = "Kick";
    kick.gain = 0.5f;
    kick.pan = -0.5f;
    kick.mute = true;
    kick.invert = true;
    kick.group = 3;
    e.route (kick.output, &bus);
    auto& send = e.ensureSend (*e.tracks[0], 2);
    e.route (send.target, &bus);
    send.gain = 0.125f;
    send.pre = true;

    // an instrument track with the Drum Rack and a MIDI region
    auto& inst = e.add (ChannelKind::instrument);
    inst.midiChannel = 10;
    {
        juce::VST3PluginFormat f;
        juce::String error;
        if (auto rack = e.makeInsert (f, DrumRack::describe(), error))
        {
            static_cast<DrumRack*> (rack->plugin.get())->pads[2].name = "Rim";
            e.setInstrument (inst, std::move (rack));
        }
        auto clip = e.makeClip (silentSource ("MIDI"), 1.0);
        clip.length = 2.0;
        auto notes = std::make_shared<MidiData>();
        notes->notes.push_back ({ 0.0, 0.25, 36, 0.9f });
        notes->notes.push_back ({ 1.5, 0.5, 38, 0.6f });
        clip.midi = notes;
        e.setClips (inst, { clip });
    }

    const auto text = juce::JSON::toString (project::save (e, tmp));
    juce::VST3PluginFormat format;
    const auto problems = project::load (e, format, juce::JSON::parse (text), tmp);

    auto& k = *e.tracks[1];
    auto& s = *e.tracks[0]->sends[2];
    const auto clips = e.getClips (*e.tracks[2]);
    const auto pts = e.getPoints (*e.tracks[2], LaneKey { 1, 0, 0 });
    const bool saved = clips.size() == 1 && std::abs (clips[0].start - 2.0) < 1.0e-9
                    && std::abs (clips[0].offset - 0.01) < 1.0e-9 && std::abs (clips[0].length - 0.05) < 1.0e-9
                    && clips[0].fx != nullptr && clips[0].fx->off[1] && ! clips[0].fx->off[0]
                    && pts.size() == 2 && std::abs (pts[1].v - 1.0f) < 1.0e-6f && e.tracks[2]->autoMode == autoRead
                    && e.bpm == 90.0 && e.beats == 3 && e.unit == 8;

    auto& inst2 = *e.tracks.back();
    const auto midiClips = e.getClips (inst2);
    const auto* rack2 = inst2.instrument != nullptr ? dynamic_cast<DrumRack*> (inst2.instrument->plugin.get()) : nullptr;
    const bool midiOk = inst2.kind == ChannelKind::instrument && inst2.midiChannel == 10 && rack2 != nullptr
                     && rack2->pads[2].name == "Rim" && midiClips.size() == 1 && midiClips[0].midi != nullptr
                     && midiClips[0].midi->notes.size() == 2 && midiClips[0].midi->notes[1].pitch == 38
                     && std::abs (midiClips[0].midi->notes[1].vel - 0.6f) < 1.0e-6f && std::abs (midiClips[0].length - 2.0) < 1.0e-9;

    return saved && midiOk && problems.isEmpty() && e.tracks.size() == 9 && e.buses.size() == 1 && e.buses[0]->name == "Drums"
        && e.buses[0]->kind == ChannelKind::bus
        && k.name == "Kick" && k.gain == 0.5f && k.pan == -0.5f && k.mute && k.invert && k.group == 3 && ! k.solo
        && k.output == e.buses[0].get() && s.target == e.buses[0].get() && s.gain == 0.125f && s.pre
        && e.tracks[0]->output == nullptr && e.tracks[0]->sends[0]->target == nullptr;
}
