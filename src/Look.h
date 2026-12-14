#pragma once
#include "Doc.h"

// MixDesk's own look: slate surfaces, amber controls, teal signal. Everything is drawn here,
// so the controls themselves stay the plain JUCE ones.
class DeskLook : public juce::LookAndFeel_V4
{
public:
    DeskLook()
    {
        setColourScheme (ColourScheme (theme::bg, theme::panel, theme::panel,
                                       theme::seam, theme::text, theme::accent,
                                       juce::Colours::white, theme::accent, theme::text));
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff23272d));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, theme::accent);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::PopupMenu::textColourId, theme::text);
        setColour (juce::PopupMenu::headerTextColourId, theme::dim);
        setColour (juce::ComboBox::backgroundColourId, theme::slot);
        setColour (juce::ComboBox::textColourId, theme::text);
        setColour (juce::ComboBox::outlineColourId, theme::seam);
        setColour (juce::ComboBox::arrowColourId, theme::dim);
        setColour (juce::TextEditor::backgroundColourId, theme::well);
        setColour (juce::TextEditor::textColourId, theme::text);
        setColour (juce::TextEditor::outlineColourId, theme::seam);
        setColour (juce::TextEditor::focusedOutlineColourId, theme::accent);
        setColour (juce::TextEditor::highlightColourId, theme::accent.withAlpha (0.4f));
        setColour (juce::CaretComponent::caretColourId, theme::accent);
        setColour (juce::ListBox::backgroundColourId, theme::well);
        setColour (juce::ListBox::textColourId, theme::text);
        setColour (juce::ToggleButton::textColourId, theme::text);
        setColour (juce::ToggleButton::tickColourId, theme::accent);
        setColour (juce::ToggleButton::tickDisabledColourId, theme::dim);
        setColour (juce::AlertWindow::backgroundColourId, theme::panel);
        setColour (juce::AlertWindow::textColourId, theme::text);
        setColour (juce::AlertWindow::outlineColourId, theme::seam);
        setColour (juce::ResizableWindow::backgroundColourId, theme::bg);
        setColour (juce::DocumentWindow::textColourId, theme::text);
        setColour (juce::Label::outlineWhenEditingColourId, theme::accent);
        setColour (juce::Label::backgroundWhenEditingColourId, theme::well);
        setColour (juce::Label::textWhenEditingColourId, theme::text);

        setColour (juce::TextButton::buttonColourId, theme::slot);
        setColour (juce::TextButton::buttonOnColourId, theme::accent);
        setColour (juce::TextButton::textColourOffId, theme::text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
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

    // every font that asks for the default sans gets the embedded SF Pro (bold = semibold), so no system font is used
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
    {
        if (Fonts::available() && (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName()
                                   || f.getTypefaceName().isEmpty()))
            return Fonts::forDefault (f);
        return LookAndFeel_V4::getTypefaceForFont (f);
    }

    juce::Font getTextButtonFont (juce::TextButton& b, int) override
    {
        return b.getToggleState() ? Fonts::medium (11.5f) : Fonts::regular (11.5f);
    }
    juce::Font getLabelFont (juce::Label& l) override               { return Fonts::regular (l.getFont().getHeight()); }
    juce::Font getPopupMenuFont() override                          { return Fonts::regular (13.0f); }
    juce::Font getMenuBarFont (juce::MenuBarComponent&, int, const juce::String&) override { return Fonts::regular (13.0f); }
    juce::Font getAlertWindowTitleFont() override                   { return Fonts::semibold (15.0f); }
    juce::Font getAlertWindowMessageFont() override                 { return Fonts::regular (13.0f); }
    juce::Font getAlertWindowFont() override                        { return Fonts::regular (12.5f); }
    juce::Font getComboBoxFont (juce::ComboBox&) override          { return Fonts::regular (11.0f); }

    int getSliderThumbRadius (juce::Slider& s) override
    {
        return s.getSliderStyle() == juce::Slider::LinearVertical ? 9 : LookAndFeel_V4::getSliderThumbRadius (s);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base,
                               bool hover, bool down) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const int edges = b.getConnectedEdgeFlags();
        const float corner = juce::jmin (4.0f, r.getHeight() * 0.3f);

        juce::Path p;
        p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), corner, corner,
                               (edges & (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnTop)) == 0,
                               (edges & (juce::Button::ConnectedOnRight | juce::Button::ConnectedOnTop)) == 0,
                               (edges & (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnBottom)) == 0,
                               (edges & (juce::Button::ConnectedOnRight | juce::Button::ConnectedOnBottom)) == 0);

        auto fill = hover ? base.brighter (0.12f) : base;
        if (down) fill = fill.darker (0.2f);
        if (! b.isEnabled()) fill = fill.withMultipliedAlpha (0.5f);

        g.setGradientFill (juce::ColourGradient (fill.brighter (0.1f), 0.0f, r.getY(),
                                                 fill.darker (0.12f), 0.0f, r.getBottom(), false));
        g.fillPath (p);
        g.setColour (juce::Colours::white.withAlpha (b.getToggleState() ? 0.18f : 0.07f));
        g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 3.0f, r.getRight() - 3.0f);
        g.setColour (theme::seam);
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
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a2e35), 0.0f, 0.0f, juce::Colour (0xff22262b), 0.0f,
                                                 (float) height, false));
        g.fillRect (0, 0, width, height);
        g.setColour (theme::seam);
        g.fillRect (0, height - 1, width, 1);
    }

    // the first menu is the app's own: its mark and its name in semibold, like an app menu
    int getMenuBarItemWidth (juce::MenuBarComponent&, int index, const juce::String& text) override
    {
        const auto f = index == 0 ? Fonts::semibold (13.0f) : Fonts::regular (13.0f);
        return (int) juce::GlyphArrangement::getStringWidth (f, text) + (index == 0 ? 40 : 22);
    }

    void drawMenuBarItem (juce::Graphics& g, int width, int height, int index, const juce::String& text, bool over,
                          bool open, bool, juce::MenuBarComponent&) override
    {
        auto r = juce::Rectangle<int> (0, 0, width, height);
        if (open || over)
        {
            g.setColour (open ? theme::accent : juce::Colours::white.withAlpha (0.08f));
            g.fillRoundedRectangle (r.reduced (2, 3).toFloat(), 4.0f);
        }
        if (index == 0)
        {
            auto mark = r.removeFromLeft (28).toFloat().withSizeKeepingCentre (15.0f, 15.0f);
            drawLogo (g, mark);
            g.setFont (Fonts::semibold (13.0f));
        }
        else
        {
            r.removeFromLeft (11);
            g.setFont (Fonts::regular (13.0f));
        }
        g.setColour (open ? juce::Colours::white : theme::text);
        g.drawText (text, r, juce::Justification::centredLeft, false);
    }

    // the app mark: a graphite tile with three fader caps
    static void drawLogo (juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a525e), r.getX(), r.getY(), juce::Colour (0xff23282f),
                                                 r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, r.getWidth() * 0.22f);
        const float caps[] { 0.62f, 0.36f, 0.5f };
        for (int i = 0; i < 3; ++i)
        {
            const float x = r.getX() + r.getWidth() * (0.25f + 0.25f * (float) i);
            g.setColour (juce::Colour (0xff101317));
            g.fillRect (x - 0.6f, r.getY() + r.getHeight() * 0.18f, 1.2f, r.getHeight() * 0.64f);
            g.setColour (i == 1 ? theme::amber : juce::Colour (0xffe1e4e8));
            g.fillRoundedRectangle (x - r.getWidth() * 0.09f, r.getY() + r.getHeight() * caps[i] - 1.2f, r.getWidth() * 0.18f, 2.4f, 0.8f);
        }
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
            g.setColour (juce::Colour (0xff15181c));
            g.fillRoundedRectangle (r, 3.0f);

            if ((bool) s.getProperties().getWithDefault ("fill", false) && pos > (float) x + 1.0f)
            {
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a7fd6), 0.0f, r.getY(), juce::Colour (0xff275fae), 0.0f,
                                                         r.getBottom(), false));
                g.fillRoundedRectangle (r.withRight (juce::jmin (pos, r.getRight())), 3.0f);
            }
            g.setColour (theme::seam);
            g.drawRoundedRectangle (r, 3.0f, 1.0f);
            return;
        }

        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, pos, minPos, maxPos, style, s);
    }

    // pan knob (Logic style): a dark round knob with a soft top light, a groove ring, a lit arc from the centre to the
    // value and a white pointer; the value under it
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                           float start, float end, juce::Slider& s) override
    {
        const auto area = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (1.0f);
        const float d = juce::jmin (area.getWidth(), area.getHeight());
        const auto knob = juce::Rectangle<float> (d, d).withCentre (area.getCentre());
        const auto c = knob.getCentre();
        const float angle = start + pos * (end - start), mid = 0.5f * (start + end);
        const float ringR = d * 0.5f - 1.5f;
        const juce::PathStrokeType stroke (d > 60.0f ? 4.0f : 2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

        // pan-like knobs light the arc from the centre; the others (size, depth ...) from the start
        const bool bipolar = (bool) s.getProperties().getWithDefault ("bipolar", s.getMinimum() < 0.0 && s.getMaximum() > 0.0);
        const float from = bipolar ? mid : start;
        juce::Path track, arc;
        track.addCentredArc (c.x, c.y, ringR, ringR, 0.0f, start, end, true);
        arc.addCentredArc (c.x, c.y, ringR, ringR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (juce::Colour (0xff121417));
        g.strokePath (track, stroke);
        g.setColour (s.isEnabled() ? juce::Colour (0xff5aa8ff) : theme::slot);
        g.strokePath (arc, stroke);

        const auto body = knob.reduced (4.5f);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillEllipse (body.translated (0.0f, 1.0f));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5a616b), c.x, body.getY(), juce::Colour (0xff2a2e34), c.x,
                                                 body.getBottom(), false));
        g.fillEllipse (body);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.drawEllipse (body.reduced (0.5f), 1.0f);

        const float r1 = body.getWidth() * 0.5f;
        g.setColour (juce::Colours::white);
        g.drawLine (c.x + std::sin (angle) * (r1 * 0.3f), c.y - std::cos (angle) * (r1 * 0.3f),
                    c.x + std::sin (angle) * (r1 - 1.5f), c.y - std::cos (angle) * (r1 - 1.5f), 1.6f);
        juce::ignoreUnused (s);
    }

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override
    {
        g.fillAll (juce::Colour (0xff23272d));
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRect (1, 1, width - 2, 1);
        g.setColour (theme::seam);
        g.drawRect (0, 0, width, height);
    }

    void drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& text) override
    {
        g.setColour (juce::Colour (0xff0d1014));
        g.fillRect (area.getX() + 4, area.getY() + 1, area.getWidth() - 8, 1);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (8.5f));
        g.drawText (upper (text), area.reduced (12, 0), juce::Justification::centredLeft);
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
        g.setFont (Fonts::regular (10.0f));
        g.drawText (text, r, juce::Justification::centred);
    }

private:
    // the fader (Logic style): a narrow dark groove with an inner shadow, a faint level fill, and a metallic cap with grip
    // lines and a dark centre line. the strip draws the scale and the meter
    static void drawFader (juce::Graphics& g, juce::Slider& s, float pos)
    {
        const float cx = (float) s.getWidth() * 0.5f;
        const auto groove = juce::Rectangle<float> (cx - 2.5f, 4.0f, 5.0f, (float) s.getHeight() - 8.0f);

        g.setColour (juce::Colour (0xff0c0e10));
        g.fillRoundedRectangle (groove, 2.5f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillRect (groove.withHeight (2.0f).translated (0.0f, 1.0f));
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.drawRoundedRectangle (groove.expanded (0.5f), 3.0f, 1.0f);
        g.setColour (juce::Colour (0xff3d8ef0).withAlpha (0.35f));
        g.fillRoundedRectangle (groove.reduced (1.5f, 0.0f).withTop (juce::jmin (pos, groove.getBottom())), 1.5f);

        const float w = juce::jmin (30.0f, (float) s.getWidth() - 2.0f), h = 15.0f;
        const juce::Rectangle<float> cap (cx - w * 0.5f, pos - h * 0.5f, w, h);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (cap.translated (0.0f, 2.0f).expanded (0.5f), 3.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffeceef0), 0.0f, cap.getY(), juce::Colour (0xff8d939a), 0.0f,
                                                 cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (juce::Colours::black.withAlpha (0.18f)); // grip lines
        for (float dy : { -4.5f, -2.5f, 2.5f, 4.5f })
            g.fillRect (cap.getX() + 4.0f, pos + dy, cap.getWidth() - 8.0f, 1.0f);
        g.setColour (juce::Colour (0xff1b1e22));
        g.fillRect (cap.getX() + 2.0f, pos - 0.75f, cap.getWidth() - 4.0f, 1.5f);
        g.setColour (juce::Colour (0xff17191c));
        g.drawRoundedRectangle (cap, 3.0f, 1.0f);
    }
};
