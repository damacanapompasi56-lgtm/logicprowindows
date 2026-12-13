#pragma once
#include "Doc.h"

// MixDesk's own look: slate surfaces, amber controls, teal signal. Everything is drawn here,
// so the controls themselves stay the plain JUCE ones.
class DeskLook : public juce::LookAndFeel_V4
{
public:
    DeskLook()
    {
        setDefaultSansSerifTypefaceName ("Segoe UI");
        setColourScheme (ColourScheme (theme::bg, theme::panel, theme::panel,
                                       juce::Colour (0xff0d1014), theme::text, theme::accent,
                                       juce::Colour (0xff14181e), theme::accent, theme::text));

        setColour (juce::TextButton::buttonColourId, theme::slot);
        setColour (juce::TextButton::buttonOnColourId, theme::accent);
        setColour (juce::TextButton::textColourOffId, theme::text);
        setColour (juce::TextButton::textColourOnId, juce::Colour (0xff14181e));
        setColour (juce::Label::textColourId, theme::text);
        setColour (juce::Slider::thumbColourId, theme::text);
        setColour (juce::Slider::trackColourId, theme::accent);
        setColour (juce::Slider::backgroundColourId, theme::bg);
        setColour (juce::Slider::textBoxTextColourId, theme::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::ProgressBar::foregroundColourId, theme::accent);
        setColour (juce::ProgressBar::backgroundColourId, juce::Colour (0xff11151a));
        setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff566272));
        setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff11151a));
        setColour (juce::TooltipWindow::textColourId, theme::text);
        setColour (juce::TooltipWindow::outlineColourId, juce::Colour (0xff455161));
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::Font (juce::FontOptions (11.0f)); }
    juce::Font getComboBoxFont (juce::ComboBox&) override          { return juce::Font (juce::FontOptions (11.0f)); }

    int getSliderThumbRadius (juce::Slider& s) override
    {
        return s.getSliderStyle() == juce::Slider::LinearVertical ? 13 : LookAndFeel_V4::getSliderThumbRadius (s);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base,
                               bool hover, bool down) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const int edges = b.getConnectedEdgeFlags();
        constexpr float corner = 5.0f;

        juce::Path p;
        p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), corner, corner,
                               (edges & (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnTop)) == 0,
                               (edges & (juce::Button::ConnectedOnRight | juce::Button::ConnectedOnTop)) == 0,
                               (edges & (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnBottom)) == 0,
                               (edges & (juce::Button::ConnectedOnRight | juce::Button::ConnectedOnBottom)) == 0);

        auto fill = hover ? base.brighter (0.15f) : base;
        if (down) fill = fill.darker (0.2f);
        if (! b.isEnabled()) fill = fill.withMultipliedAlpha (0.5f);

        g.setGradientFill (juce::ColourGradient (fill.brighter (0.06f), 0.0f, r.getY(),
                                                 fill.darker (0.08f), 0.0f, r.getBottom(), false));
        g.fillPath (p);
        g.setColour (juce::Colour (0xff0d1014));
        g.strokePath (p, juce::PathStrokeType (1.0f));
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool down, int, int, int, int, juce::ComboBox&) override
    {
        const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
        g.setColour (down ? theme::slot.darker (0.2f) : theme::slot);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (juce::Colour (0xff0d1014));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);

        juce::Path chevron;
        const float cx = (float) width - 10.0f, cy = (float) height * 0.5f;
        chevron.startNewSubPath (cx - 3.0f, cy - 1.5f);
        chevron.lineTo (cx, cy + 1.5f);
        chevron.lineTo (cx + 3.0f, cy - 1.5f);
        g.setColour (theme::accent);
        g.strokePath (chevron, juce::PathStrokeType (1.4f));
    }

    void drawMenuBarBackground (juce::Graphics& g, int width, int height, bool, juce::MenuBarComponent&) override
    {
        g.setColour (theme::panel);
        g.fillRect (0, 0, width, height);
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (0, height - 1, width, 1);
    }

    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle style, juce::Slider& s) override
    {
        if (style == juce::Slider::LinearVertical)
        {
            drawFader (g, s, pos);
            return;
        }

        if (style == juce::Slider::LinearBar)
        {
            const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (0.5f);
            g.setColour (juce::Colour (0xff11151a));
            g.fillRoundedRectangle (r, 3.0f);

            if ((bool) s.getProperties().getWithDefault ("fill", false) && pos > (float) x + 1.0f)
            {
                g.setColour (theme::signal);
                g.fillRoundedRectangle (r.withRight (juce::jmin (pos, r.getRight())), 3.0f);
            }
            g.setColour (juce::Colour (0xff0d1014));
            g.drawRoundedRectangle (r, 3.0f, 1.0f);
            return;
        }

        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, pos, minPos, maxPos, style, s);
    }

    // pan knob: open track, amber arc from the centre, flat cap, value in the middle
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                           float start, float end, juce::Slider& s) override
    {
        const auto area = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (1.0f);
        const float d = juce::jmin (area.getWidth(), area.getHeight());
        const auto knob = juce::Rectangle<float> (d, d).withCentre (area.getCentre());
        const auto c = knob.getCentre();
        const float angle = start + pos * (end - start), mid = 0.5f * (start + end);
        const juce::PathStrokeType stroke (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        juce::Path track, arc;
        track.addCentredArc (c.x, c.y, d * 0.5f - 1.5f, d * 0.5f - 1.5f, 0.0f, start, end, true);
        arc.addCentredArc (c.x, c.y, d * 0.5f - 1.5f, d * 0.5f - 1.5f, 0.0f,
                           juce::jmin (mid, angle), juce::jmax (mid, angle), true);
        g.setColour (juce::Colour (0xff0d1014));
        g.strokePath (track, stroke);
        g.setColour (s.isEnabled() ? theme::accent : theme::slot);
        g.strokePath (arc, stroke);

        const auto body = knob.reduced (5.0f);
        g.setColour (theme::slot);
        g.fillEllipse (body);
        g.setColour (theme::text);
        const float r1 = body.getWidth() * 0.5f;
        g.drawLine (c.x + std::sin (angle) * (r1 - 3.0f), c.y - std::cos (angle) * (r1 - 3.0f),
                    c.x + std::sin (angle) * (r1 + 1.0f), c.y - std::cos (angle) * (r1 + 1.0f), 2.0f);

        const int v = juce::jlimit (-64, 63, juce::roundToInt (s.getValue() * 64.0));
        g.setFont (juce::Font (juce::FontOptions (8.0f)));
        g.drawText (v > 0 ? "+" + juce::String (v) : juce::String (v), body.toNearestInt(), juce::Justification::centred);
    }

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override
    {
        g.fillAll (theme::panel);
        g.setColour (juce::Colour (0xff0d1014));
        g.drawRect (0, 0, width, height);
    }

    void drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& text) override
    {
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (area.getX() + 4, area.getY() + 1, area.getWidth() - 8, 1);
        g.setColour (theme::dim);
        g.setFont (juce::Font (juce::FontOptions (8.5f)));
        g.drawText (text.toUpperCase(), area.reduced (12, 0), juce::Justification::centredLeft);
    }

    void drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height, bool vertical,
                        int thumbStart, int thumbSize, bool over, bool down) override
    {
        g.setColour (juce::Colour (0xff11151a));
        g.fillRect (x, y, width, height);
        if (thumbSize <= 0) return;

        const auto thumb = (vertical ? juce::Rectangle<int> (x, thumbStart, width, thumbSize)
                                     : juce::Rectangle<int> (thumbStart, y, thumbSize, height)).toFloat().reduced (2.0f);
        g.setColour (down ? theme::accent : theme::slot.brighter (over ? 0.5f : 0.25f));
        g.fillRoundedRectangle (thumb, 3.0f);
    }

    void drawProgressBar (juce::Graphics& g, juce::ProgressBar&, int width, int height, double progress,
                          const juce::String& text) override
    {
        const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
        g.setColour (juce::Colour (0xff11151a));
        g.fillRoundedRectangle (r, 4.0f);
        if (progress > 0.0 && progress <= 1.0)
        {
            g.setColour (theme::signal);
            g.fillRoundedRectangle (r.withWidth (r.getWidth() * (float) progress), 4.0f);
        }
        g.setColour (theme::text);
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText (text, r, juce::Justification::centred);
    }

private:
    // narrow slot, level fill below a dark cap with an amber line; the strip draws the scale and meter
    static void drawFader (juce::Graphics& g, juce::Slider& s, float pos)
    {
        const float cx = (float) s.getWidth() * 0.5f;
        const auto groove = juce::Rectangle<float> (cx - 2.0f, 2.0f, 4.0f, (float) s.getHeight() - 4.0f);

        g.setColour (juce::Colour (0xff0d1014));
        g.fillRoundedRectangle (groove, 2.0f);
        g.setColour (theme::accent.withAlpha (0.45f));
        g.fillRoundedRectangle (groove.withTop (juce::jmin (pos, groove.getBottom())), 2.0f);

        const juce::Rectangle<float> cap (cx - 11.0f, pos - 13.0f, 22.0f, 26.0f);
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (cap.translated (0.0f, 2.0f), 6.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5b6878), 0.0f, cap.getY(),
                                                 juce::Colour (0xff2b333e), 0.0f, cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 6.0f);
        g.setColour (theme::accent);
        g.fillRoundedRectangle (cap.getX() + 3.0f, pos - 1.0f, cap.getWidth() - 6.0f, 2.0f, 1.0f);
        g.setColour (juce::Colour (0xff0d1014));
        g.drawRoundedRectangle (cap, 6.0f, 1.0f);
    }
};
