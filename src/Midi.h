#pragma once
#include "Clips.h"
#include "Fonts.h"
#include "AppInfo.h"

// MIDI regions: the notes of a region, in quarter-note beats from the start of the region's own material (like an audio
// file), so moving, splitting, trimming and looping a MIDI region work exactly as for audio (offset / length)
struct MidiNote
{
    double beat = 0.0, len = 0.25; // quarter notes
    int pitch = 60;
    float vel = 0.8f;              // 0..1
};

struct MidiData
{
    std::vector<MidiNote> notes;   // sorted by beat
    void sort() { std::sort (notes.begin(), notes.end(), [] (const MidiNote& a, const MidiNote& b) { return a.beat < b.beat; }); }
};

// the silent audio a MIDI region carries, so the code that expects a source keeps working
inline std::shared_ptr<const Source> silentSource (const juce::String& name)
{
    auto s = std::make_shared<Source>();
    s->audio.setSize (2, 1);
    s->audio.clear();
    s->rate = 44100.0;
    s->name = name;
    return s;
}

// note-ons and note-offs of one region that fall into a block of n samples starting at s0 (timeline samples). looped
// regions repeat their material; notes are cut at the region's end. no allocation if `out` has room (ensureSize)
inline void scheduleMidi (const Clip& c, const MidiData& m, double secPerBeat, juce::int64 s0, int n, double rate, int channel,
                          juce::MidiBuffer& out)
{
    if (c.mute || c.length <= 0.0) return;
    const double t0 = (double) s0 / rate, t1 = (double) (s0 + n) / rate;
    if (t1 <= c.start || t0 >= c.end()) return;

    const int reps = c.looped() ? (int) std::ceil (c.span / c.length - 1.0e-9) : 1;
    for (int r = 0; r < reps; ++r)
    {
        const double pieceStart = c.start + r * c.length;                 // where this repeat starts on the timeline
        const double pieceEnd = juce::jmin (c.end(), pieceStart + c.length);
        if (pieceEnd <= t0 || pieceStart >= t1) continue;
        const double origin = pieceStart - c.offset;                      // timeline time of beat 0 of the material

        for (auto& note : m.notes)
        {
            const double on = origin + note.beat * secPerBeat;
            if (on >= pieceEnd) break;
            const double off = juce::jmin (pieceEnd, on + note.len * secPerBeat);
            if (on < pieceStart - 1.0e-9) continue; // started before the region (trimmed away)

            auto at = [&] (double t) { return (int) std::floor ((t - t0) * rate); };
            if (on >= t0 && on < t1)
                out.addEvent (juce::MidiMessage::noteOn (channel, note.pitch, juce::jlimit (0.01f, 1.0f, note.vel)), juce::jlimit (0, n - 1, at (on)));
            if (off >= t0 && off < t1)
                out.addEvent (juce::MidiMessage::noteOff (channel, note.pitch), juce::jlimit (0, n - 1, at (off)));
        }
    }
}

// --- the built-in drum instrument: one sample per pad, triggered by notes 36 + pad ---

class DrumRack : public juce::AudioPluginInstance
{
public:
    static constexpr int numPads = 8, firstNote = 36;

    struct Pad
    {
        juce::String name;
        juce::File file;
        std::shared_ptr<const Source> sample;
        float gain = 1.0f;
    };

    DrumRack() : AudioPluginInstance (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        static const char* names[numPads] { "Kick", "Snare", "Clap", "Hi-hat", "Open Hat", "Tom", "Perc", "Crash" };
        for (int i = 0; i < numPads; ++i) pads[i].name = names[i];
    }

    static juce::PluginDescription describe()
    {
        juce::PluginDescription d;
        d.name = "Drum Rack";
        d.pluginFormatName = d.manufacturerName = BUILTIN_FORMAT;
        d.fileOrIdentifier = juce::String (BUILTIN_FORMAT) + "/DrumRack";
        d.isInstrument = true;
        d.numInputChannels = 0;
        d.numOutputChannels = 2;
        return d;
    }

    // message thread: puts a sample on a pad (the audio thread sees the switch under the callback lock)
    void setSample (int pad, std::shared_ptr<const Source> s, const juce::File& f, const juce::String& name = {})
    {
        if (pad < 0 || pad >= numPads) return;
        std::shared_ptr<const Source> old;
        {
            const juce::ScopedLock sl (getCallbackLock());
            old = std::move (pads[pad].sample);
            pads[pad].sample = std::move (s);
            pads[pad].file = f;
            if (name.isNotEmpty()) pads[pad].name = name;
            for (auto& v : voices) if (v.pad == pad) v.pad = -1;
        }
        changed = true;
    }

    // reads the pads' sample files (message thread); `read` decodes a file into a source
    void loadSamples (const std::function<std::shared_ptr<const Source> (const juce::File&)>& read)
    {
        for (int i = 0; i < numPads; ++i)
            if (pads[i].file.existsAsFile() && pads[i].sample == nullptr) setSample (i, read (pads[i].file), pads[i].file);
    }

    Pad pads[numPads];
    std::atomic<bool> changed { false };
    std::function<std::shared_ptr<const Source> (const juce::File&)> reader; // set by the engine: loads pad files on restore

    void prepareToPlay (double sr, int) override { rate = sr; for (auto& v : voices) v.pad = -1; }
    void releaseResources() override {}

    // any thread: plays a pad at the start of the next block (pad previews: no MIDI queue in between)
    void queueTrigger (int pad, float vel)
    {
        if (pad < 0 || pad >= numPads) return;
        queuedVel[pad].store (juce::jlimit (0.05f, 1.0f, vel));
        queued.fetch_or (1u << (unsigned) pad);
    }

    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& midi) override
    {
        b.clear();
        // queued pad previews start right after any "all notes off" at the start of the block (a stop), not before it
        bool previewsDone = false;
        auto previews = [this, &previewsDone]
        {
            if (std::exchange (previewsDone, true)) return;
            if (const auto q = queued.exchange (0u); q != 0u)
                for (int pad = 0; pad < numPads; ++pad)
                    if ((q >> (unsigned) pad) & 1u) trigger (pad, queuedVel[pad].load());
        };
        int done = 0;
        for (const auto meta : midi)
        {
            if (meta.samplePosition > 0) previews();
            render (b, done, meta.samplePosition);
            done = meta.samplePosition;
            const auto m = meta.getMessage();
            if (m.isNoteOn()) trigger (m.getNoteNumber() - firstNote, m.getFloatVelocity());
            else if (m.isAllNotesOff() || m.isAllSoundOff()) for (auto& v : voices) v.pad = -1;
        }
        previews();
        render (b, done, b.getNumSamples());
    }

    // one-shot voices: a pad plays its sample to the end (hi-hat and open hat choke each other, as on a drum machine)
    void trigger (int pad, float vel)
    {
        if (pad < 0 || pad >= numPads || pads[pad].sample == nullptr) return;
        if (pad == 3 || pad == 4) for (auto& v : voices) if (v.pad == 3 || v.pad == 4) v.pad = -1;
        auto* slot = &voices[0];
        for (auto& v : voices) if (v.pad < 0) { slot = &v; break; }
        slot->pad = pad;
        slot->pos = 0.0;
        slot->gain = vel * pads[pad].gain;
    }

    const juce::String getName() const override { return "Drum Rack"; }
    void fillInPluginDescription (juce::PluginDescription& d) const override { d = describe(); }
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    void getStateInformation (juce::MemoryBlock& out) override
    {
        juce::XmlElement xml ("DrumRack");
        for (int i = 0; i < numPads; ++i)
        {
            auto* p = xml.createNewChildElement ("pad");
            p->setAttribute ("name", pads[i].name);
            p->setAttribute ("file", pads[i].file.getFullPathName());
            p->setAttribute ("gain", (double) pads[i].gain);
        }
        copyXmlToBinary (xml, out);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
        {
            int i = 0;
            for (auto* p : xml->getChildWithTagNameIterator ("pad"))
            {
                if (i >= numPads) break;
                pads[i].name = p->getStringAttribute ("name", pads[i].name);
                pads[i].file = juce::File (p->getStringAttribute ("file"));
                pads[i].gain = (float) p->getDoubleAttribute ("gain", 1.0);
                pads[i].sample = nullptr;
                ++i;
            }
            if (reader) loadSamples (reader);
        }
    }

private:
    struct Voice { int pad = -1; double pos = 0.0; float gain = 1.0f; };

    void render (juce::AudioBuffer<float>& b, int from, int to)
    {
        if (to <= from) return;
        for (auto& v : voices)
        {
            if (v.pad < 0) continue;
            const auto& s = pads[v.pad].sample;
            if (s == nullptr) { v.pad = -1; continue; }
            const auto& a = s->audio;
            const int len = a.getNumSamples();
            const double step = s->rate / rate;
            const float* l = a.getReadPointer (0);
            const float* r = a.getReadPointer (juce::jmin (1, a.getNumChannels() - 1));
            for (int i = from; i < to; ++i, v.pos += step)
            {
                const int k = (int) v.pos;
                if (k + 1 >= len) { v.pad = -1; break; }
                const float f = (float) (v.pos - k);
                b.addSample (0, i, v.gain * (l[k] + f * (l[k + 1] - l[k])));
                b.addSample (1, i, v.gain * (r[k] + f * (r[k + 1] - r[k])));
            }
        }
    }

    Voice voices[32];
    double rate = 44100.0;
    std::atomic<juce::uint32> queued { 0 };
    std::atomic<float> queuedVel[numPads] {};
};
