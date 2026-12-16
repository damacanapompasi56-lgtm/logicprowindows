#pragma once
// crash analysis and guarded calls into plug-in code (the JUCE side of Platform.h)
#include <juce_gui_basics/juce_gui_basics.h>
#include "AppInfo.h"
#include "Platform.h"
#include "Fonts.h"

namespace crash
{
    inline juce::File logFile() { return appDataFolder().getChildFile ("crash.log"); }

    // call first thing in the program (and in each sandbox process, with its role)
    inline void start (const juce::String& role)
    {
        const auto head = APP_NAME + " " + APP_VERSION + " (" + juce::SystemStats::getOperatingSystemName() + ")";
        install (logFile().getFullPathName().toRawUTF8(), head.toRawUTF8(), role.toRawUTF8());
    }

    inline void note (const juce::String& step) { note (step.toRawUTF8()); }

    // runs f; a structured exception (access violation...) or a C++ exception inside it is caught, written to crash.log
    // with its stack trace, and false comes back with a short reason in `error`. the program goes on
    template <typename F>
    bool guarded (const juce::String& what, F&& f, juce::String* error = nullptr)
    {
        note (what);
        auto fail = [&] (const juce::String& reason, const char* info)
        {
            writeHandled (what.toRawUTF8(), info);
            if (error != nullptr) *error = reason;
            return false;
        };
        try
        {
            using Body = std::remove_reference_t<F>;
            static thread_local char info[16 * 1024];
            info[0] = 0;
            const bool ok = sehRun ([] (void* p) { (*static_cast<Body*> (p))(); }, (void*) std::addressof (f), info, (int) sizeof (info));
            if (! ok)
            {
                const auto firstLine = juce::String::fromUTF8 (info).upToFirstOccurrenceOf ("\n", false, false).trim();
                return fail (juce::String::fromUTF8 ("Plug-in çöktü (") + firstLine + ")", info);
            }
            return true;
        }
        catch (const std::exception& e) { return fail (juce::String::fromUTF8 ("Plug-in hata verdi: ") + juce::String::fromUTF8 (e.what()), e.what()); }
        catch (...)                     { return fail (juce::String::fromUTF8 ("Plug-in bilinmeyen bir hata verdi"), "bilinmeyen C++ istisnası"); }
    }

    // a plug-in object that failed inside a guarded call is never deleted (its destructor would likely crash too)
    template <typename T>
    void abandon (std::unique_ptr<T>& p) { (void) p.release(); }
}

// short notices at the bottom of the main window that go away by themselves ("plug-in yüklenemedi", "kaydedildi").
// the main window sets host; anything may call toast() on the message thread
struct Toasts : private juce::Timer
{
    enum Kind { info, warning, error };

    static Toasts& get() { if (instance() == nullptr) instance() = new Toasts(); return *instance(); }

    // at the end of the program, while JUCE is still up (a Timer must not outlive it)
    static void shutdown() { delete instance(); instance() = nullptr; }

    juce::Component::SafePointer<juce::Component> host;

    void clear() { stopTimer(); bubbles.clear(); }

    void show (const juce::String& text, Kind kind = info, int ms = 4500)
    {
        if (host == nullptr) // no main window yet: fall back to a message box
        {
            juce::AlertWindow::showMessageBoxAsync (kind == info ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon,
                                                    APP_NAME, text);
            return;
        }
        auto t = std::make_unique<Bubble> (text, kind);
        t->until = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        host->addAndMakeVisible (*t);
        bubbles.push_back (std::move (t));
        while (bubbles.size() > 4) bubbles.erase (bubbles.begin());
        layout();
        startTimerHz (30);
    }

private:
    struct Bubble : juce::Component
    {
        Bubble (juce::String t, Kind k) : text (std::move (t)), kind (k)
        {
            setInterceptsMouseClicks (true, false);
            setAlpha (0.0f);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (6.0f);
            juce::DropShadow (juce::Colours::black.withAlpha (0.45f), 14, { 0, 4 }).drawForRectangle (g, r.toNearestInt());
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xf0343a43), 0.0f, r.getY(), juce::Colour (0xf0262a31), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);
            const auto accent = kind == error ? juce::Colour (0xffff5a52) : kind == warning ? juce::Colour (0xffffb340) : juce::Colour (0xff5aa8ff);
            g.setColour (accent);
            g.fillEllipse (r.getX() + 14.0f, r.getCentreY() - 4.0f, 8.0f, 8.0f);
            g.setColour (juce::Colour (0xffe9edf2));
            g.setFont (Fonts::regular (13.0f));
            g.drawFittedText (text, r.toNearestInt().withTrimmedLeft (32).withTrimmedRight (12), juce::Justification::centredLeft, 2);
        }

        void mouseUp (const juce::MouseEvent&) override { until = 0; }

        juce::String text;
        Kind kind;
        juce::uint32 until = 0;
    };

    void layout()
    {
        if (host == nullptr) return;
        int y = host->getHeight() - 24;
        for (auto it = bubbles.rbegin(); it != bubbles.rend(); ++it)
        {
            auto& b = **it;
            const int w = juce::jlimit (260, 560, 64 + (int) juce::GlyphArrangement::getStringWidth (Fonts::regular (13.0f), b.text));
            const int h = b.text.length() > 70 ? 66 : 50;
            y -= h;
            b.setBounds ((host->getWidth() - w) / 2, y, w, h);
            b.toFront (false);
        }
    }

    void timerCallback() override
    {
        const auto now = juce::Time::getMillisecondCounter();
        for (size_t i = 0; i < bubbles.size();)
        {
            auto& b = *bubbles[i];
            const bool going = now >= b.until;
            const float a = b.getAlpha();
            b.setAlpha (going ? juce::jmax (0.0f, a - 0.12f) : juce::jmin (1.0f, a + 0.15f));
            if (going && b.getAlpha() <= 0.0f) bubbles.erase (bubbles.begin() + (std::ptrdiff_t) i);
            else ++i;
        }
        if (bubbles.empty()) stopTimer();
        else layout();
    }

    static Toasts*& instance() { static Toasts* p = nullptr; return p; }

    std::vector<std::unique_ptr<Bubble>> bubbles;
};

inline void toast (const juce::String& text, Toasts::Kind kind = Toasts::info) { Toasts::get().show (text, kind); }
