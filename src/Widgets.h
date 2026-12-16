#pragma once
#include "Doc.h"

// small shared pieces of the UI: vector icons, the icon button, the automation mode button

namespace icons
{
    inline juce::Path play()
    {
        juce::Path p;
        p.addTriangle (0.22f, 0.12f, 0.22f, 0.88f, 0.88f, 0.5f);
        return p;
    }

    inline juce::Path stop()
    {
        juce::Path p;
        p.addRoundedRectangle (0.2f, 0.2f, 0.6f, 0.6f, 0.06f);
        return p;
    }

    inline juce::Path record()
    {
        juce::Path p;
        p.addEllipse (0.18f, 0.18f, 0.64f, 0.64f);
        return p;
    }

    // a pyramid metronome with its arm
    inline juce::Path metronome()
    {
        juce::Path p;
        p.startNewSubPath (0.34f, 0.1f);
        p.lineTo (0.66f, 0.1f);
        p.lineTo (0.86f, 0.9f);
        p.lineTo (0.14f, 0.9f);
        p.closeSubPath();
        p.startNewSubPath (0.24f, 0.72f);
        p.lineTo (0.76f, 0.72f);
        juce::Path arm;
        arm.startNewSubPath (0.5f, 0.72f);
        arm.lineTo (0.78f, 0.2f);
        juce::Path out;
        juce::PathStrokeType (0.075f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        juce::PathStrokeType (0.075f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (arm, arm);
        out.addPath (arm);
        out.addEllipse (0.71f, 0.27f, 0.14f, 0.14f);
        return out;
    }

    // the arrow pointer (Select tool)
    inline juce::Path pointer()
    {
        juce::Path p;
        p.startNewSubPath (0.26f, 0.06f);
        p.lineTo (0.26f, 0.8f);
        p.lineTo (0.43f, 0.64f);
        p.lineTo (0.56f, 0.94f);
        p.lineTo (0.67f, 0.89f);
        p.lineTo (0.54f, 0.6f);
        p.lineTo (0.77f, 0.6f);
        p.closeSubPath();
        return p;
    }

    // open scissors (Cut tool)
    inline juce::Path scissors()
    {
        juce::Path rings, blades, out;
        rings.addEllipse (0.08f, 0.6f, 0.3f, 0.3f);
        rings.addEllipse (0.62f, 0.6f, 0.3f, 0.3f);
        blades.startNewSubPath (0.32f, 0.64f);
        blades.lineTo (0.7f, 0.06f);
        blades.startNewSubPath (0.68f, 0.64f);
        blades.lineTo (0.3f, 0.06f);
        const juce::PathStrokeType stroke (0.085f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        stroke.createStrokedPath (out, rings);
        juce::Path b;
        stroke.createStrokedPath (b, blades);
        out.addPath (b);
        return out;
    }

    inline juce::Path power()
    {
        juce::Path ring, out;
        ring.addCentredArc (0.5f, 0.54f, 0.34f, 0.34f, 0.0f, 0.7f, juce::MathConstants<float>::twoPi - 0.7f, true);
        ring.startNewSubPath (0.5f, 0.08f);
        ring.lineTo (0.5f, 0.48f);
        juce::PathStrokeType (0.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, ring);
        return out;
    }

    inline juce::Path chevron (bool right)
    {
        juce::Path p, out;
        p.startNewSubPath (right ? 0.38f : 0.62f, 0.2f);
        p.lineTo (right ? 0.64f : 0.36f, 0.5f);
        p.lineTo (right ? 0.38f : 0.62f, 0.8f);
        juce::PathStrokeType (0.11f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        return out;
    }

    inline juce::Path cross()
    {
        juce::Path p, out;
        p.startNewSubPath (0.25f, 0.25f);
        p.lineTo (0.75f, 0.75f);
        p.startNewSubPath (0.75f, 0.25f);
        p.lineTo (0.25f, 0.75f);
        juce::PathStrokeType (0.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        return out;
    }

    inline juce::Path link()
    {
        juce::Path p, out;
        p.addRoundedRectangle (0.08f, 0.36f, 0.5f, 0.28f, 0.14f);
        p.addRoundedRectangle (0.42f, 0.36f, 0.5f, 0.28f, 0.14f);
        juce::PathStrokeType (0.085f).createStrokedPath (out, p);
        return out;
    }

    // three lanes (Tracks view)
    inline juce::Path tracks()
    {
        juce::Path p;
        for (int i = 0; i < 3; ++i)
        {
            p.addRoundedRectangle (0.1f, 0.16f + (float) i * 0.26f, 0.22f, 0.16f, 0.04f);
            p.addRoundedRectangle (0.38f, 0.16f + (float) i * 0.26f, 0.52f - (float) (i % 2) * 0.18f, 0.16f, 0.04f);
        }
        return p;
    }

    // three faders (Mixer view)
    inline juce::Path mixer()
    {
        juce::Path p;
        const float caps[] { 0.62f, 0.34f, 0.5f };
        for (int i = 0; i < 3; ++i)
        {
            const float x = 0.2f + (float) i * 0.3f;
            p.addRectangle (x - 0.03f, 0.1f, 0.06f, 0.8f);
            p.addRoundedRectangle (x - 0.11f, caps[i] - 0.07f, 0.22f, 0.14f, 0.03f);
        }
        return p;
    }

    // a fingertip tapping (Tap Tempo)
    inline juce::Path tap()
    {
        juce::Path p, out;
        p.addEllipse (0.3f, 0.3f, 0.4f, 0.4f);
        p.startNewSubPath (0.5f, 0.04f); p.lineTo (0.5f, 0.16f);
        p.startNewSubPath (0.84f, 0.5f); p.lineTo (0.96f, 0.5f);
        p.startNewSubPath (0.04f, 0.5f); p.lineTo (0.16f, 0.5f);
        p.startNewSubPath (0.5f, 0.84f); p.lineTo (0.5f, 0.96f);
        juce::PathStrokeType (0.08f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        out.addEllipse (0.42f, 0.42f, 0.16f, 0.16f);
        return out;
    }

    // two arrows in opposite directions (swap)
    inline juce::Path swapArrows()
    {
        juce::Path p, out;
        p.startNewSubPath (0.15f, 0.35f); p.lineTo (0.8f, 0.35f);
        p.startNewSubPath (0.62f, 0.18f); p.lineTo (0.8f, 0.35f); p.lineTo (0.62f, 0.52f);
        p.startNewSubPath (0.85f, 0.68f); p.lineTo (0.2f, 0.68f);
        p.startNewSubPath (0.38f, 0.51f); p.lineTo (0.2f, 0.68f); p.lineTo (0.38f, 0.85f);
        juce::PathStrokeType (0.08f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        return out;
    }

    // stereo: two overlapping rings; mono: one ring
    inline juce::Path stereo (bool isMono)
    {
        juce::Path p, out;
        if (isMono) p.addEllipse (0.28f, 0.28f, 0.44f, 0.44f);
        else { p.addEllipse (0.1f, 0.28f, 0.44f, 0.44f); p.addEllipse (0.46f, 0.28f, 0.44f, 0.44f); }
        juce::PathStrokeType (0.09f).createStrokedPath (out, p);
        return out;
    }

    // two arrows in a loop (Cycle)
    inline juce::Path cycle()
    {
        juce::Path p, out;
        p.startNewSubPath (0.22f, 0.62f);
        p.lineTo (0.22f, 0.4f); p.quadraticTo (0.22f, 0.28f, 0.34f, 0.28f); p.lineTo (0.74f, 0.28f);
        p.startNewSubPath (0.78f, 0.38f);
        p.lineTo (0.78f, 0.6f); p.quadraticTo (0.78f, 0.72f, 0.66f, 0.72f); p.lineTo (0.26f, 0.72f);
        juce::PathStrokeType (0.08f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        out.addTriangle (0.66f, 0.16f, 0.82f, 0.28f, 0.66f, 0.4f);
        out.addTriangle (0.34f, 0.6f, 0.18f, 0.72f, 0.34f, 0.84f);
        return out;
    }

    // a folder with a waveform (the sample browser)
    inline juce::Path browser()
    {
        juce::Path p, out, wave;
        p.startNewSubPath (0.1f, 0.24f); p.lineTo (0.38f, 0.24f); p.lineTo (0.46f, 0.32f); p.lineTo (0.9f, 0.32f);
        p.lineTo (0.9f, 0.82f); p.lineTo (0.1f, 0.82f); p.closeSubPath();
        juce::PathStrokeType (0.07f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        const float hs[] { 0.06f, 0.14f, 0.22f, 0.1f, 0.18f, 0.08f };
        for (int i = 0; i < 6; ++i) wave.addRoundedRectangle (0.26f + (float) i * 0.09f, 0.57f - hs[i] * 0.7f, 0.05f, hs[i] * 1.4f, 0.02f);
        out.addPath (wave);
        return out;
    }

    // a five-pointed star (favourites)
    inline juce::Path star()
    {
        juce::Path p;
        p.addStar ({ 0.5f, 0.53f }, 5, 0.2f, 0.47f, 0.0f);
        return p;
    }

    // a microphone (voice commands)
    inline juce::Path mic()
    {
        juce::Path p, out, body;
        body.addRoundedRectangle (0.36f, 0.08f, 0.28f, 0.48f, 0.14f);
        p.startNewSubPath (0.22f, 0.42f);
        p.cubicTo (0.22f, 0.8f, 0.78f, 0.8f, 0.78f, 0.42f);
        p.startNewSubPath (0.5f, 0.72f); p.lineTo (0.5f, 0.9f);
        p.startNewSubPath (0.34f, 0.9f); p.lineTo (0.66f, 0.9f);
        juce::PathStrokeType (0.07f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (out, p);
        out.addPath (body);
        return out;
    }

    // the app mark: three short faders in a rounded square
    inline juce::Path logo()
    {
        juce::Path p;
        p.addRoundedRectangle (0.0f, 0.0f, 1.0f, 1.0f, 0.24f);
        return p;
    }
}

// fits a 0..1 icon path into `area`, keeping its proportions
inline juce::Path fitIcon (juce::Path p, juce::Rectangle<float> area)
{
    p.applyTransform (juce::AffineTransform::scale (area.getWidth(), area.getHeight()).translated (area.getX(), area.getY()));
    return p;
}

// a button that shows a vector icon; toggled buttons light up in their own colour (play green, record red ...)
class IconButton : public juce::Button
{
public:
    IconButton (const juce::String& name, juce::Path shape, juce::Colour onColour = juce::Colour (0xfff0a030))
        : Button (name), icon (std::move (shape)), on (onColour)
    {
        setTooltip (name);
        setWantsKeyboardFocus (false);
    }

    void setIcon (juce::Path p) { icon = std::move (p); repaint(); }
    void setFlat (bool f) { flat = f; repaint(); } // no button body, only the icon (title bars)
    void setIconScale (float s) { scale = s; repaint(); }

    void paintButton (juce::Graphics& g, bool hover, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool lit = getToggleState();
        const int edges = getConnectedEdgeFlags();
        if (! flat)
        {
            juce::Path body;
            body.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 5.0f, 5.0f,
                                      (edges & (ConnectedOnLeft | ConnectedOnTop)) == 0,
                                      (edges & (ConnectedOnRight | ConnectedOnTop)) == 0,
                                      (edges & (ConnectedOnLeft | ConnectedOnBottom)) == 0,
                                      (edges & (ConnectedOnRight | ConnectedOnBottom)) == 0);
            auto base = juce::Colour (0xff353b44);
            if (hover) base = base.brighter (0.12f);
            if (down) base = base.darker (0.25f);
            g.setGradientFill (juce::ColourGradient (base.brighter (0.08f), 0.0f, r.getY(), base.darker (0.12f), 0.0f, r.getBottom(), false));
            g.fillPath (body);
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 4.0f, r.getRight() - 4.0f);
            g.setColour (juce::Colour (0xff0b0d10));
            g.strokePath (body, juce::PathStrokeType (1.0f));
        }
        else if (hover || down)
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.12f : 0.07f));
            g.fillRoundedRectangle (r, 4.0f);
        }

        const float side = juce::jmin (r.getWidth(), r.getHeight()) * scale;
        const auto box = r.withSizeKeepingCentre (side, side);
        auto colour = lit ? on : juce::Colour (0xffc9d0d8);
        if (! isEnabled()) colour = colour.withAlpha (0.35f);
        if (lit && ! flat)
        {
            g.setColour (on.withAlpha (0.18f));
            g.fillEllipse (box.expanded (side * 0.25f));
        }
        g.setColour (colour);
        g.fillPath (fitIcon (icon, box));
    }

private:
    juce::Path icon;
    juce::Colour on;
    bool flat = false;
    float scale = 0.58f;
};

inline juce::Colour autoColour (int mode)
{
    static const juce::uint32 cols[] { 0xff5b626c, 0xff3fbf5a, 0xffe0a030, 0xffa678e8, 0xffe04848 };
    return juce::Colour (cols[juce::jlimit (0, 4, mode)]);
}

// Off / Read / Touch / Latch / Write for one channel's faders and plug-in knobs
inline void showAutoMenu (Engine& e, Doc& d, Channel& c, juce::Component& target, std::function<void()> done)
{
    juce::PopupMenu m;
    for (int i = 0; i < 5; ++i)
        m.addItem (autoName (i), true, c.autoMode == i, [&e, &d, &c, i, done]
        {
            e.setAutoMode (c, i);
            d.touch();
            done();
        });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

// the automation mode of one channel as a small pill: a coloured lamp and the mode's name; click for the menu.
// used in the track header, the mixer strip and the plug-in window
class AutoButton : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    AutoButton (Engine& e, Doc& d, Channel& c) : engine (e), doc (d), channel (c)
    {
        setTooltip (juce::String::fromUTF8 ("Otomasyon modu"));
        setRepaintsOnMouseActivity (true);
        startTimerHz (5);
    }

    std::function<void()> onChange;

    void paint (juce::Graphics& g) override
    {
        const int m = channel.autoMode;
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const auto c = autoColour (m);
        const bool active = m != autoOff;
        auto body = active ? c.withMultipliedSaturation (0.55f).darker (0.9f) : juce::Colour (0xff2b3037);
        if (isMouseOver()) body = body.brighter (0.12f);
        g.setGradientFill (juce::ColourGradient (body.brighter (0.08f), 0.0f, r.getY(), body.darker (0.15f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (active ? c.withAlpha (0.55f) : juce::Colour (0xff0b0d10));
        g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.0f);

        const float d = juce::jmin (6.0f, r.getHeight() * 0.42f);
        const auto lamp = juce::Rectangle<float> (d, d).withCentre ({ r.getX() + r.getHeight() * 0.5f + 1.0f, r.getCentreY() });
        if (active)
        {
            g.setColour (c.withAlpha (0.35f));
            g.fillEllipse (lamp.expanded (2.0f));
        }
        g.setColour (active ? c : juce::Colour (0xff6b737e));
        g.fillEllipse (lamp);

        g.setColour (active ? c.brighter (0.4f) : theme::dim);
        g.setFont (active ? Fonts::medium (10.5f) : Fonts::regular (10.5f));
        g.drawText (autoName (m), r.withTrimmedLeft (r.getHeight() * 0.5f + d).withTrimmedRight (4.0f),
                    juce::Justification::centred, false);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        juce::Component::SafePointer<AutoButton> safe (this);
        showAutoMenu (engine, doc, channel, *this, [safe]
        {
            if (safe == nullptr) return;
            safe->repaint();
            if (safe->onChange) safe->onChange();
        });
    }

private:
    void timerCallback() override // the mode can change elsewhere (header, strip, plug-in window)
    {
        if (shown != channel.autoMode.load()) { shown = channel.autoMode; repaint(); }
    }

    Engine& engine;
    Doc& doc;
    Channel& channel;
    int shown = -1;
};

// a grid of colours in a call-out (tracks, regions): 3 shades of 8 hues plus greys; click picks and closes
class ColourPalette : public juce::Component
{
public:
    ColourPalette (juce::Colour now, std::function<void (juce::Colour)> pick) : current (now), onPick (std::move (pick))
    {
        setSize (cols * cell + 12, rows * cell + 12);
        setRepaintsOnMouseActivity (true);
    }

    static const std::vector<juce::Colour>& colours()
    {
        static const std::vector<juce::Colour> list = []
        {
            std::vector<juce::Colour> v;
            const float hues[] { 0.0f, 0.06f, 0.12f, 0.2f, 0.33f, 0.47f, 0.58f, 0.7f, 0.8f, 0.9f };
            for (float bright : { 0.92f, 0.78f, 0.58f })
                for (float h : hues) v.push_back (juce::Colour::fromHSV (h, bright > 0.9f ? 0.55f : 0.7f, bright, 1.0f));
            for (float g : { 0.85f, 0.65f, 0.5f, 0.38f, 0.28f, 0.2f, 0.75f, 0.55f, 0.45f, 0.32f })
                v.push_back (juce::Colour::fromFloatRGBA (g, g, g * 1.04f, 1.0f));
            return v;
        }();
        return list;
    }

    void paint (juce::Graphics& g) override
    {
        const auto& list = colours();
        const auto mouse = getMouseXYRelative();
        for (int i = 0; i < (int) list.size(); ++i)
        {
            const auto r = cellRect (i).toFloat().reduced (2.0f);
            g.setColour (list[(size_t) i]);
            g.fillRoundedRectangle (r, 3.0f);
            const bool hover = cellRect (i).contains (mouse);
            const bool chosen = list[(size_t) i].getARGB() == current.getARGB();
            if (hover || chosen)
            {
                g.setColour (chosen ? juce::Colours::white : juce::Colours::white.withAlpha (0.6f));
                g.drawRoundedRectangle (r.expanded (1.0f), 3.0f, chosen ? 2.0f : 1.0f);
            }
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto& list = colours();
        for (int i = 0; i < (int) list.size(); ++i)
            if (cellRect (i).contains (e.getPosition()))
            {
                auto f = onPick;
                const auto c = list[(size_t) i];
                if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
                if (f) f (c);
                return;
            }
    }

private:
    juce::Rectangle<int> cellRect (int i) const { return { 6 + (i % cols) * cell, 6 + (i / cols) * cell, cell, cell }; }

    static constexpr int cols = 10, rows = 4, cell = 22;
    juce::Colour current;
    std::function<void (juce::Colour)> onPick;
};

inline void showColourPalette (juce::Component& target, juce::Colour current, std::function<void (juce::Colour)> pick)
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<ColourPalette> (current, std::move (pick)),
                                            target.getScreenBounds(), nullptr);
}

// a labelled knob: caption above, the knob, its value below (click the value to type one). drag up/down, double-click
// resets, Shift drags finely
class Knob : public juce::Component
{
public:
    juce::Slider slider;

    Knob (const juce::String& caption, double lo, double hi, double value, double step = 0.0, const juce::String& unit = {},
          double resetTo = std::numeric_limits<double>::quiet_NaN())
        : text (caption)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.setRange (lo, hi, step);
        slider.setValue (value, juce::dontSendNotification);
        slider.setTextValueSuffix (unit);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 20);
        slider.setColour (juce::Slider::textBoxTextColourId, theme::text);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, theme::well);
        slider.setColour (juce::Slider::textBoxOutlineColourId, theme::seam);
        slider.setDoubleClickReturnValue (true, std::isnan (resetTo) ? value : resetTo);
        slider.setVelocityModeParameters (1.0, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        addAndMakeVisible (slider);
    }

    void setCaption (const juce::String& c) { text = c; repaint(); }

    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::dim);
        g.setFont (Fonts::semibold (10.0f));
        g.drawText (upper (text), getLocalBounds().removeFromTop (14), juce::Justification::centred, false);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        r.removeFromTop (16);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, juce::jmin (90, r.getWidth()), 20);
        slider.setBounds (r);
    }

private:
    juce::String text;
};
