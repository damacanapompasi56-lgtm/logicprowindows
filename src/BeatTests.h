#pragma once
#include "StepSeq.h"

// Bölüm 8 self-tests (--selftest): the beat-making flows without a window
//   1. a drum channel (instrument channel with the Drum Rack) and a one-bar MIDI region
//   2. a sample file assigned to a pad from the step sequencer
//   3. steps toggled, a hi-hat fill, swing and step velocity; the pattern is played and the kick is heard
//   4. a note drawn in the piano roll with the mouse lands in the region
//   5. the sample browser indexes a library folder and finds samples by kit name
struct BeatTest
{
    static bool run()
    {
        bool ok = true;
        auto fail = [&ok] (const char* what) { std::printf ("  beat: %s FAILED\n", what); ok = false; };

        Engine e;
        e.prepare (44100.0, 512);
        e.bpm = 120.0;
        auto& drums = e.add (ChannelKind::instrument);
        juce::VST3PluginFormat vst3;
        juce::String error;
        auto rack = e.makeInsert (vst3, DrumRack::describe(), error);
        if (rack == nullptr) { fail ("drum rack"); return false; }
        e.setInstrument (drums, std::move (rack));
        auto* dr = dynamic_cast<DrumRack*> (drums.instrument->plugin.get());
        if (dr == nullptr) { fail ("drum rack type"); return false; }

        auto clip = e.makeClip (silentSource ("MIDI"), 0.0);
        clip.length = 2.0; // one bar at 120 BPM = 16 steps
        clip.midi = std::make_shared<MidiData>();
        e.setClips (drums, { clip });

        MidiHost h;
        h.engine = &e;
        h.get = [&e, &drums] () -> std::optional<Clip> { auto c = e.getClips (drums); return c.empty() ? std::nullopt : std::optional<Clip> (c[0]); };
        h.channel = [&drums] { return &drums; };
        h.commit = [&e, &drums] (std::shared_ptr<const MidiData> m) { auto c = e.getClips (drums); c[0].midi = m; e.setClips (drums, c); };
        h.resize = [&e, &drums] (double s) { auto c = e.getClips (drums); c[0].length = s; e.setClips (drums, c); };

        // a kick sample on disk
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-beattest");
        dir.deleteRecursively();
        dir.getChildFile ("TestKit").createDirectory();
        const auto kick = dir.getChildFile ("TestKit").getChildFile ("TestKit Kick.wav");
        {
            juce::AudioBuffer<float> b (1, 8000);
            for (int i = 0; i < 8000; ++i) b.setSample (0, i, 0.8f * std::exp (-i / 2000.0f) * std::sin (2.0f * juce::MathConstants<float>::pi * 60.0f * (float) i / 44100.0f));
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> out (kick.createOutputStream());
            if (auto w = std::unique_ptr<juce::AudioFormatWriter> (writerFor (wav, out.get(), 44100.0, 1, 16, 0)))
            {
                out.release();
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
        }

        {
            StepSequencer seq (h);
            seq.setSize (1100, 520);

            seq.assign (0, kick);
            if (dr->pads[0].sample == nullptr || dr->pads[0].file != kick) fail ("sample assign");

            auto c = *h.get();
            if (seq.numSteps (c) != 16) fail ("16 steps");
            seq.toggle (c, 0, 0, false);
            seq.toggle (*h.get(), 0, 8, false);
            seq.fill (3, 2, 0);                      // hi-hat on every 2nd step: 8 hits
            c = *h.get();
            int kicks = 0, hats = 0;
            for (auto& n : c.midi->notes) { kicks += n.pitch == DrumRack::firstNote; hats += n.pitch == DrumRack::firstNote + 3; }
            if (kicks != 2 || hats != 8) fail ("steps / fill");
            if (seq.stepVelocity (c, 0, 0) <= 0.0f || seq.stepVelocity (c, 0, 1) != 0.0f) fail ("step state");

            seq.setVelocity (c, 0, 8, 0.4f);
            if (std::abs (seq.stepVelocity (*h.get(), 0, 8) - 0.4f) > 0.01f) fail ("step velocity");

            seq.fill (2, 1, 0);                      // claps on every step, then 50 % swing: odd steps a 1/64 note later
            seq.swing.setValue (50.0, juce::dontSendNotification);
            seq.applySwing();
            c = *h.get();
            bool swung = false, straight = true;
            for (auto& n : c.midi->notes)
                if (n.pitch == DrumRack::firstNote + 2)
                {
                    const double frac = std::fmod (n.beat / 0.25, 1.0);
                    swung = swung || std::abs (frac - 0.25) < 0.01;
                    straight = straight && (frac < 0.01 || std::abs (frac - 0.25) < 0.01);
                }
            if (! swung || ! straight || seq.stepVelocity (c, 2, 1) <= 0.0f) fail ("swing");
            seq.fill (2, 0, 0);                      // clear the claps again

            seq.setSteps (32);
            if (seq.numSteps (*h.get()) != 32) fail ("32 steps");
            seq.setSteps (16);
        }

        // play the pattern: silence before beat 0 is impossible, so look for the kick at step 8 (beat 2 = 1.0 s)
        {
            auto c = e.getClips (drums);
            auto m = std::make_shared<MidiData> (*c[0].midi);
            m->notes.erase (std::remove_if (m->notes.begin(), m->notes.end(), [] (const MidiNote& n) { return n.pitch != DrumRack::firstNote || n.beat < 1.0; }),
                            m->notes.end());
            c[0].midi = m;
            e.setClips (drums, c);
            for (int i = 0; i < 300; ++i) e.render (512); // let the step sequencer's pad previews ring out
            e.locate (0.0);
            e.playing = true;
            float before = 0.0f, at = 0.0f;
            for (int i = 0; i < 120; ++i)
            {
                e.render (512);
                const double t = e.position.load();
                if (t < 0.95) before = juce::jmax (before, e.mix.getMagnitude (0, 0, 512));
                else if (t > 1.0 && t < 1.1) at = juce::jmax (at, e.mix.getMagnitude (0, 0, 512));
            }
            e.playing = false;
            if (! (before < 1.0e-4f && at > 0.05f)) { std::printf ("  beat: before %g at %g\n", before, at); fail ("sequencer playback"); }
        }

        // the real path a sound takes: the audio device callback (not render()), a pad preview right after a stop, and
        // the pattern played through the callback too
        {
            float left[512] {}, right[512] {};
            float* outs[2] { left, right };
            const juce::AudioIODeviceCallbackContext context {};
            auto peakOf = [&] { float m = 0.0f; for (int i = 0; i < 512; ++i) m = juce::jmax (m, std::abs (left[i]), std::abs (right[i])); return m; };
            e.running = true;
            e.audition (drums, DrumRack::firstNote, 0.9f, true);
            e.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 512, context);
            if (peakOf() < 0.05f) { std::printf ("  beat: preview peak %g\n", peakOf()); fail ("pad preview through the device"); }
            for (int i = 0; i < 40; ++i) e.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 512, context); // the hit dies away

            e.locate (0.95);
            e.playing = true;
            float heard = 0.0f;
            for (int i = 0; i < 20; ++i) { e.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 512, context); heard = juce::jmax (heard, peakOf()); }
            e.playing = false;
            e.running = false;
            if (heard < 0.05f) { std::printf ("  beat: callback playback %g\n", heard); fail ("pattern through the device"); }
        }

        // the piano roll: a click on the grid at beat 1, pitch 60 draws a note there
        {
            auto c = e.getClips (drums);
            c[0].midi = std::make_shared<MidiData>();
            e.setClips (drums, c);
            PianoRoll roll (h);
            roll.setSize (1000, 600);
            roll.reload();
            roll.leftBeat = 0.0;
            roll.topPitch = 72;
            const juce::Point<float> p ((float) roll.xOf (1.0) + 3.0f, (float) roll.yOf (60) + 3.0f);
            auto src = juce::Desktop::getInstance().getMainMouseSource();
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent ev (src, p, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &roll, &roll, now, p, now, 1, false);
            roll.mouseDown (ev);
            roll.mouseUp (ev);
            const auto after = e.getClips (drums)[0].midi;
            bool found = false;
            if (after != nullptr)
                for (auto& n : after->notes) found = found || (n.pitch == 60 && std::abs (n.beat - 1.0) < 1.0e-6 && n.len > 0.0);
            if (! found) fail ("piano roll note");
        }

        // the sample browser: an index over the folder, found by the kit name
        {
            Prefs prefs;
            const auto keep = prefs.libraryFolders();
            prefs.setLibraryFolders ({ dir.getFullPathName() });
            {
                SoundBrowser b (prefs);
                b.indexNow();
                const auto hits = b.find ("testkit kick");
                if (b.indexedCount() != 1 || hits.size() != 1 || hits[0] != kick) fail ("browser index");
                if (dragFiles (juce::var ("file:" + kick.getFullPathName())) != juce::StringArray { kick.getFullPathName() }) fail ("drag");
            }
            prefs.setLibraryFolders (keep);
        }

        e.clear();
        dir.deleteRecursively();
        return ok;
    }
};
