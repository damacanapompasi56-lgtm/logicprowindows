#pragma once
#include "Widgets.h"

#if JUCE_WINDOWS && ! defined (_PSAPI_H_)
// from kernel32 (Windows 7+); declared here so windows.h stays out of this header
struct MdProcessMemory
{
    unsigned long cb, pageFaults;
    size_t peakWorkingSet, workingSet, quotaPeakPaged, quotaPaged, quotaPeakNonPaged, quotaNonPaged, pagefile, peakPagefile;
};
extern "C" __declspec (dllimport) int __stdcall K32GetProcessMemoryInfo (void*, MdProcessMemory*, unsigned long);
#endif

// memory the program uses now (resident), in bytes; 0 if unknown
inline juce::int64 processMemoryBytes()
{
   #if JUCE_WINDOWS && ! defined (_PSAPI_H_)
    MdProcessMemory m {};
    m.cb = sizeof (m);
    if (K32GetProcessMemoryInfo ((void*) (juce::pointer_sized_int) -1, &m, m.cb) != 0) // -1 = this process
        return (juce::int64) m.workingSet;
    return 0;
   #elif JUCE_LINUX
    const auto statm = juce::File ("/proc/self/statm").loadFileAsString();
    const auto parts = juce::StringArray::fromTokens (statm, " ", "");
    return parts.size() > 1 ? parts[1].getLargeIntValue() * 4096 : 0;
   #else
    return 0;
   #endif
}

// the small Studio One style panel at the bottom left: CPU, disk, memory, latency. click it for the details
class PerfPanel : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    PerfPanel (Engine& e, juce::AudioDeviceManager& d) : engine (e), devices (d)
    {
        setTooltip (tr ("Performans: tıklayınca ayrıntılar"));
        setRepaintsOnMouseActivity (true);
        startTimerHz (4);
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (isMouseOver() ? juce::Colour (0xff23282f) : juce::Colour (0xff1a1e23));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (juce::Colour (0xff0b0d10));
        g.drawRoundedRectangle (r, 4.0f, 1.0f);

        auto area = getLocalBounds().reduced (8, 0);
        auto caption = [&g] (juce::Rectangle<int>& a, const char* text)
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::semibold (8.5f));
            g.drawText (text, a.removeFromLeft (28), juce::Justification::centredLeft, false);
        };
        auto value = [&g] (juce::Rectangle<int>& a, const juce::String& text, juce::Colour c, int w)
        {
            g.setColour (c);
            Fonts::drawTabular (g, text, a.removeFromLeft (w).toFloat(), juce::Justification::centredLeft, Fonts::regular (11.0f));
        };

        // CPU: a small bar and the figure
        auto cpuArea = area.removeFromLeft (112);
        caption (cpuArea, "CPU");
        const auto bar = cpuArea.removeFromLeft (40).toFloat().withSizeKeepingCentre (40.0f, 6.0f);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillRoundedRectangle (bar, 3.0f);
        const auto load = (float) juce::jlimit (0.0, 1.0, cpu);
        const auto cpuColour = load > 0.85f ? theme::rec : load > 0.6f ? theme::accent : juce::Colour (0xff3fbf5a);
        g.setColour (cpuColour);
        if (load > 0.005f) g.fillRoundedRectangle (bar.withWidth (juce::jmax (3.0f, bar.getWidth() * load)), 3.0f);
        cpuArea.removeFromLeft (6);
        value (cpuArea, juce::String (juce::roundToInt (load * 100.0f)) + "%", theme::text, 38);

        auto diskArea = area.removeFromLeft (92);
        caption (diskArea, "DISK");
        value (diskArea, juce::String (diskMBs, 1) + " MB/s", theme::text, 64);

        auto memArea = area.removeFromLeft (84);
        caption (memArea, "RAM");
        value (memArea, juce::String ((int) (memory / (1024 * 1024))) + " MB", theme::text, 56);

        auto latArea = area;
        caption (latArea, "GEC.");
        value (latArea, juce::String (latencyMs, 1) + " ms", theme::text, 60);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        auto* text = new juce::Label();
        text->setText (details(), juce::dontSendNotification);
        text->setFont (Fonts::regular (12.5f));
        text->setJustificationType (juce::Justification::topLeft);
        text->setColour (juce::Label::textColourId, theme::text);
        text->setSize (330, 190);
        juce::CallOutBox::launchAsynchronously (std::unique_ptr<juce::Component> (text), getScreenBounds(), nullptr);
    }

private:
    juce::String details() const
    {
        juce::String s;
        auto* dev = devices.getCurrentAudioDevice();
        if (dev == nullptr) return tr ("Ses aygıtı açık değil.\nAyarlar > Ses sayfasından bir aygıt seçin.");
        const double rate = dev->getCurrentSampleRate();
        const int block = dev->getCurrentBufferSizeSamples();
        s << tr ("Aygıt: ") << dev->getName() << " (" << dev->getTypeName() << ")\n";
        s << tr ("Örnekleme hızı: ") << juce::String (rate / 1000.0, 1) << " kHz\n";
        s << "Buffer: " << block << tr (" örnek (") << juce::String (block * 1000.0 / rate, 1) << " ms)\n";
        s << tr ("Giriş gecikmesi: ") << juce::String (dev->getInputLatencyInSamples() * 1000.0 / rate, 1) << " ms\n";
        s << tr ("Çıkış gecikmesi: ") << juce::String (dev->getOutputLatencyInSamples() * 1000.0 / rate, 1) << " ms\n";
        s << tr ("Plug-in gecikme telafisi: ") << engine.latency.load() << tr (" örnek (")
          << juce::String (engine.latency.load() * 1000.0 / rate, 1) << " ms)\n";
        s << "CPU (ses thread'i): " << juce::roundToInt (cpu * 100.0) << "%\n";
        s << tr ("Bellek: ") << (int) (memory / (1024 * 1024)) << " MB\n";
        s << tr ("Disk (kayıt yazma): ") << juce::String (diskMBs, 2) << " MB/s";
        return s;
    }

    void timerCallback() override
    {
        cpu = juce::jmax (devices.getCpuUsage(), engine.renderLoad.load());
        memory = processMemoryBytes();

        // disk: what recording writes (24-bit stereo per armed track); playback comes from memory
        int writing = 0;
        if (engine.recording)
            for (auto& c : engine.tracks) writing += c->recorder != nullptr ? 1 : 0;
        auto* dev = devices.getCurrentAudioDevice();
        const double rate = dev != nullptr ? dev->getCurrentSampleRate() : 0.0;
        diskMBs = writing * rate * 2.0 * 3.0 / (1024.0 * 1024.0);
        latencyMs = dev != nullptr && rate > 0.0
                        ? (dev->getInputLatencyInSamples() + dev->getOutputLatencyInSamples() + engine.latency.load()) * 1000.0 / rate
                        : 0.0;

        const auto key = std::make_tuple (juce::roundToInt (cpu * 100.0), (int) (memory >> 20), juce::roundToInt (diskMBs * 10.0),
                                          juce::roundToInt (latencyMs * 10.0));
        if (key != shown) { shown = key; repaint(); }
    }

    Engine& engine;
    juce::AudioDeviceManager& devices;
    double cpu = 0.0, diskMBs = 0.0, latencyMs = 0.0;
    juce::int64 memory = 0;
    std::tuple<int, int, int, int> shown;
};
