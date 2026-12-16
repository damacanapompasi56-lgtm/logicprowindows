#pragma once
#include "Look.h"

// the control bar's display: bar and beat, the clock, tempo and time signature. digits sit in fixed cells (tabular
// figures), so running numbers do not jitter. the static parts are cached in an image; only the values are drawn per
// frame. tempo: drag up/down, double-click to type, right-click for Tap Tempo, time signature and snap
class Lcd : public juce::Component, private juce::Timer
{
public:
    std::function<void (double)> onTempo;     // new BPM from the display (drag, typed, tap)
    std::function<void (juce::Component&)> onMenu; // right-click: the owner shows Tap Tempo / signature / snap

    explicit Lcd (Engine& e) : engine (e)
    {
        setOpaque (false);
        setWantsKeyboardFocus (false);
        startTimerHz (30);
    }

    // one tap; four or more taps in a row set the tempo from their average spacing
    void tap()
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        tapFlash = 6;
        if (taps.size() >= 3)
        {
            const double gap = (taps.back() - taps.front()) / (double) (taps.size() - 1);
            if (gap > 0.0 && onTempo) onTempo (juce::jlimit (20.0, 300.0, std::round (60000.0 / gap * 10.0) / 10.0));
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        // the glass body is cached at the screen's real pixel size, so it is as sharp as the vector digits drawn on top
        const float pixelScale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (cache.isNull() || cacheSize != getLocalBounds().getBottomRight() || ! juce::approximatelyEqual (cacheScale, pixelScale))
            renderCache (pixelScale);
        g.drawImage (cache, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);

        const auto parts = layout();
        const double pos = engine.position.load();
        const int beats = juce::jmax (1, engine.beats.load());
        const double beat = pos / engine.beatSeconds();
        const int bar = (int) (beat / beats) + 1, inBar = (int) std::fmod (beat, (double) beats) + 1;
        const auto ms = (juce::int64) (pos * 1000.0);

        g.setColour (ink);
        Fonts::drawTabular (g, juce::String (bar).paddedLeft ('0', 3), parts.bar, juce::Justification::centred, Fonts::light (25.0f));
        Fonts::drawTabular (g, juce::String (inBar), parts.beat, juce::Justification::centred, Fonts::light (25.0f));
        g.setColour (ink.withAlpha (0.85f));
        Fonts::drawTabular (g, juce::String::formatted ("%02d:%02d.%03d", (int) (ms / 60000), (int) (ms / 1000 % 60), (int) (ms % 1000)),
                            parts.time, juce::Justification::centred, Fonts::regular (14.0f));

        g.setColour (tapFlash > 0 ? accent : ink);
        Fonts::drawTabular (g, juce::String (engine.bpm.load(), 1), parts.tempo, juce::Justification::centred, Fonts::light (25.0f));
        g.setColour (ink.withAlpha (0.85f));
        Fonts::drawTabular (g, juce::String (engine.beats.load()) + "/" + juce::String (engine.unit.load()), parts.sig,
                            juce::Justification::centred, Fonts::regular (14.0f));
    }

    void resized() override { cache = {}; }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { if (onMenu) onMenu (*this); return; }
        dragTempo = layout().tempoZone.contains (e.position);
        startBpm = engine.bpm.load();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragTempo || onTempo == nullptr) return;
        const double step = e.mods.isShiftDown() ? 0.02 : 0.25;
        onTempo (juce::jlimit (20.0, 300.0, std::round ((startBpm - e.getDistanceFromDragStartY() * step) * 10.0) / 10.0));
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! layout().tempoZone.contains (e.position)) return;
        editor = std::make_unique<juce::TextEditor>();
        auto& ed = *editor;
        ed.setFont (Fonts::medium (15.0f));
        ed.setJustification (juce::Justification::centred);
        ed.setText (juce::String (engine.bpm.load(), 1), false);
        ed.setInputRestrictions (6, "0123456789.,");
        ed.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff0b0d10));
        ed.setColour (juce::TextEditor::textColourId, ink);
        ed.setColour (juce::TextEditor::outlineColourId, accent);
        ed.setColour (juce::TextEditor::focusedOutlineColourId, accent);
        addAndMakeVisible (ed);
        ed.setBounds (layout().tempo.toNearestInt().expanded (2, 0));
        ed.selectAll();
        ed.grabKeyboardFocus();
        auto commit = [this] (bool apply)
        {
            if (editor == nullptr) return;
            const double v = editor->getText().replaceCharacter (',', '.').getDoubleValue();
            if (apply && v >= 20.0 && v <= 300.0 && onTempo) onTempo (v);
            juce::Component::SafePointer<Lcd> safe (this);
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->editor.reset(); });
        };
        ed.onReturnKey = [commit] { commit (true); };
        ed.onFocusLost = [commit] { commit (true); };
        ed.onEscapeKey = [commit] { commit (false); };
    }

private:
    struct Parts
    {
        juce::Rectangle<float> bar, beat, time, tempo, sig, tempoZone;
        juce::Rectangle<float> barCap, beatCap, timeCap, tempoCap, sigCap, divider1, divider2;
    };

    Parts layout() const
    {
        auto r = getLocalBounds().toFloat().reduced (10.0f, 3.0f);
        Parts p;
        const float capH = 10.0f;
        auto column = [&] (float w, juce::Rectangle<float>& value, juce::Rectangle<float>& cap)
        {
            auto c = r.removeFromLeft (w);
            cap = c.removeFromBottom (capH);
            value = c;
        };
        const float total = r.getWidth();
        column (total * 0.20f, p.bar, p.barCap);
        column (total * 0.10f, p.beat, p.beatCap);
        p.divider1 = r.removeFromLeft (1.0f);
        column (total * 0.30f, p.time, p.timeCap);
        p.divider2 = r.removeFromLeft (1.0f);
        column (total * 0.24f, p.tempo, p.tempoCap);
        column (r.getWidth(), p.sig, p.sigCap);
        p.tempoZone = p.tempo.getUnion (p.tempoCap);
        return p;
    }

    void renderCache (float pixelScale)
    {
        cacheScale = pixelScale;
        cacheSize = getLocalBounds().getBottomRight();
        cache = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * pixelScale)),
                             juce::jmax (1, juce::roundToInt ((float) getHeight() * pixelScale)), true);
        juce::Graphics g (cache);
        g.addTransform (juce::AffineTransform::scale (pixelScale));
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff12161b), 0.0f, r.getY(), juce::Colour (0xff0a0c0f), 0.0f,
                                                 r.getBottom(), false));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawLine (r.getX() + 6.0f, r.getBottom() + 0.5f, r.getRight() - 6.0f, r.getBottom() + 0.5f, 1.0f);

        const auto p = layout();
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        for (auto d : { p.divider1, p.divider2 }) g.fillRect (d.withTrimmedTop (4.0f).withTrimmedBottom (4.0f));

        g.setColour (ink.withAlpha (0.45f));
        g.setFont (Fonts::semibold (8.5f));
        auto cap = [&g] (juce::Rectangle<float> a, const char* text) { g.drawText (text, a, juce::Justification::centred, false); };
        cap (p.barCap, "BAR");
        cap (p.beatCap, "BEAT");
        cap (p.timeCap, "TIME");
        cap (p.tempoCap, "TEMPO");
        cap (p.sigCap, "SIG");
    }

    void timerCallback() override
    {
        if (tapFlash > 0) --tapFlash;
        const auto key = std::make_tuple ((juce::int64) (engine.position.load() * 1000.0), engine.bpm.load(),
                                          engine.beats.load(), engine.unit.load(), tapFlash > 0);
        if (key != shown) { shown = key; repaint(); }
    }

    Engine& engine;
    const juce::Colour ink { 0xffe9edf2 }, accent { 0xfff0a030 };
    juce::Image cache;           // the static LCD body, at physical pixel size
    juce::Point<int> cacheSize;
    float cacheScale = 1.0f;
    std::tuple<juce::int64, double, int, int, bool> shown;
    std::vector<double> taps;
    int tapFlash = 0;
    bool dragTempo = false;
    double startBpm = 120.0;
    std::unique_ptr<juce::TextEditor> editor;
};
