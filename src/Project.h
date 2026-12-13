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
        juce::Array<var> slots;
        for (auto& s : fx.slots)
        {
            if (s.desc.name.isEmpty()) { slots.add (var()); continue; }
            auto* so = new juce::DynamicObject();
            so->setProperty ("desc", s.desc.createXml()->toString());
            so->setProperty ("state", s.state.toBase64Encoding());
            so->setProperty ("bypass", s.bypass);
            slots.add (var (so));
        }
        auto* o = new juce::DynamicObject();
        o->setProperty ("post", fx.post);
        o->setProperty ("slots", slots);
        return var (o);
    }

    inline std::shared_ptr<const EventSetup> fxFromVar (const var& v)
    {
        auto fx = std::make_shared<EventSetup>();
        fx->post = (bool) v.getProperty ("post", false);
        const auto list = v.getProperty ("slots", var());
        if (auto* a = list.getArray())
            for (int i = 0; i < juce::jmin (EventSetup::numSlots, a->size()); ++i)
            {
                const auto& sv = a->getReference (i);
                auto xml = juce::parseXML (sv.getProperty ("desc", var()).toString());
                if (xml == nullptr || ! fx->slots[i].desc.loadFromXml (*xml)) continue;
                fx->slots[i].state.fromBase64Encoding (sv.getProperty ("state", var()).toString());
                fx->slots[i].bypass = (bool) sv.getProperty ("bypass", false);
            }
        return fx;
    }

    inline var describe (Engine& e, Channel& c, const juce::File& dir)
    {
        auto* o = new juce::DynamicObject();
        var v (o);
        o->setProperty ("name", c.name);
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

        juce::Array<var> regions, lanes;
        for (auto& clip : e.getClips (c))
        {
            const auto source = clip.original()->file;
            auto* co = new juce::DynamicObject();
            co->setProperty ("file", source.getFullPathName());
            co->setProperty ("fileRel", source.getRelativePathFrom (dir)); // fallback if the project folder moves
            co->setProperty ("start", clip.start);
            co->setProperty ("offset", clip.offset);
            co->setProperty ("length", clip.length);
            co->setProperty ("name", clip.name);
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
            if (clip.rev != nullptr) co->setProperty ("rev", revio::toVar (*clip.rev));
            const auto fx = clip.run != nullptr ? e.snapshotFx (*clip.run) : clip.fx;
            if (fx != nullptr) co->setProperty ("fx", fxToVar (*fx));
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
        for (auto& s : c.sends)
        {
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

        o->setProperty ("format", "MixDesk");
        o->setProperty ("version", 2);
        o->setProperty ("bpm", e.bpm.load());
        o->setProperty ("beats", e.beats.load());
        o->setProperty ("unit", e.unit.load());
        o->setProperty ("tracks", tracks);
        o->setProperty ("buses", buses);
        o->setProperty ("master", describe (e, e.master, dir));
        return root;
    }

    // replaces the whole engine content; returns what could not be restored (empty = all good)
    inline juce::String load (Engine& e, juce::AudioPluginFormat& format, const var& root, const juce::File& dir)
    {
        juce::StringArray problems;
        e.clear();
        e.bpm = juce::jlimit (20.0, 300.0, (double) root.getProperty ("bpm", 120.0));
        e.beats = juce::jlimit (1, 32, (int) root.getProperty ("beats", 4));
        e.unit = juce::jlimit (1, 32, (int) root.getProperty ("unit", 4));

        auto restore = [&] (Channel& c, const var& v)
        {
            c.name = v.getProperty ("name", c.name).toString();
            c.colour = juce::Colour::fromString (v.getProperty ("colour", c.colour.toString()).toString());
            c.gain = (float) (double) v.getProperty ("gain", 1.0);
            c.pan = (float) (double) v.getProperty ("pan", 0.0);
            c.mute = (bool) v.getProperty ("mute", false);
            c.solo = (bool) v.getProperty ("solo", false);
            c.mono = (bool) v.getProperty ("mono", false);
            c.invert = (bool) v.getProperty ("invert", false);
            c.group = juce::jlimit (0, 8, (int) v.getProperty ("group", 0));

            c.inputSel = juce::jlimit (0, 2, (int) v.getProperty ("input", 0));

            const auto regions = v.getProperty ("clips", var());
            if (auto* a = regions.getArray())
            {
                std::vector<Clip> clips;
                for (auto& cv : *a)
                {
                    const auto path = cv.getProperty ("file", var()).toString();
                    if (path.isEmpty()) continue;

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
                    e.conform (clip);
                    if (cv.hasProperty ("rev")) clip.rev = revio::fromVar (e, cv.getProperty ("rev", var()), src->file);
                    if (cv.hasProperty ("fx")) clip.fx = fxFromVar (cv.getProperty ("fx", var()));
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
                for (int i = 0; i < juce::jmin (Channel::numInserts, a->size()); ++i)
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
                for (auto& v : *a) restore (e.add (bus), v);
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
                for (int i = 0; i < juce::jmin (Channel::numSends, a->size()); ++i)
                {
                    const auto& sv = a->getReference (i);
                    auto& s = c.sends[i];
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
    auto& bus = e.add (true);
    bus.name = "Drums";
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory);
    juce::TemporaryFile wavFile (".wav"); // a region, a lane and the tempo must survive the round trip
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream (wavFile.getFile().createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer;
        if (stream != nullptr) writer.reset (wav.createWriterFor (stream.get(), 44100.0, 2, 16, {}, 0));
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
    fx->post = true;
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
    auto& send = e.tracks[0]->sends[2];
    e.route (send.target, &bus);
    send.gain = 0.125f;
    send.pre = true;

    const auto text = juce::JSON::toString (project::save (e, tmp));
    juce::VST3PluginFormat format;
    const auto problems = project::load (e, format, juce::JSON::parse (text), tmp);

    auto& k = *e.tracks[1];
    auto& s = e.tracks[0]->sends[2];
    const auto clips = e.getClips (*e.tracks[2]);
    const auto pts = e.getPoints (*e.tracks[2], LaneKey { 1, 0, 0 });
    const bool saved = clips.size() == 1 && std::abs (clips[0].start - 2.0) < 1.0e-9
                    && std::abs (clips[0].offset - 0.01) < 1.0e-9 && std::abs (clips[0].length - 0.05) < 1.0e-9
                    && clips[0].fx != nullptr && clips[0].fx->post
                    && pts.size() == 2 && std::abs (pts[1].v - 1.0f) < 1.0e-6f && e.tracks[2]->autoMode == autoRead
                    && e.bpm == 90.0 && e.beats == 3 && e.unit == 8;

    return saved && problems.isEmpty() && e.tracks.size() == 8 && e.buses.size() == 1 && e.buses[0]->name == "Drums"
        && k.name == "Kick" && k.gain == 0.5f && k.pan == -0.5f && k.mute && k.invert && k.group == 3 && ! k.solo
        && k.output == e.buses[0].get() && s.target == e.buses[0].get() && s.gain == 0.125f && s.pre
        && e.tracks[0]->output == nullptr && e.tracks[0]->sends[0].target == nullptr;
}
