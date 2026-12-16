#pragma once
#include "Doc.h"
#include <map>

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
        setColour (juce::PopupMenu::backgroundColourId, glassTop); // translucent: menu windows are made see-through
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
        setColour (juce::TooltipWindow::backgroundColourId, glassTop);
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
        const float size = b.getButtonText().length() <= 1 && b.getWidth() < 24 ? 10.5f : 11.5f; // M S I R in a narrow strip
        return b.getToggleState() ? Fonts::medium (size) : Fonts::regular (size);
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

    // the program's logo (referans/logo/logo.png, embedded), full size
    static const juce::Image& logoImage()
    {
        static const juce::Image logo = []
        {
            for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
            {
                const juce::String file (BinaryData::getNamedResourceOriginalFilename (BinaryData::namedResourceList[i]));
                if (! file.endsWithIgnoreCase ("logo.png") && ! file.endsWithIgnoreCase ("icon.png")) continue;
                int size = 0;
                if (const auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size))
                    return juce::ImageFileFormat::loadFrom (data, (size_t) size);
            }
            return juce::Image();
        }();
        return logo;
    }

    // the logo inside r, proportions kept, sharp at any display scale: scaled down in halving steps to the real
    // pixel size once, then reused
    static void drawLogo (juce::Graphics& g, juce::Rectangle<float> r)
    {
        const auto& logo = logoImage();
        if (logo.isNull()) return;
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int px = juce::jlimit (8, 1024, juce::roundToInt (juce::jmin (r.getWidth(), r.getHeight()) * scale));
        static std::map<int, juce::Image> sizes;
        auto& img = sizes[px];
        if (img.isNull())
        {
            img = logo;
            while (img.getWidth() / 2 >= px)
                img = img.rescaled (img.getWidth() / 2, img.getHeight() / 2, juce::Graphics::highResamplingQuality);
            const float k = (float) px / (float) juce::jmax (img.getWidth(), img.getHeight());
            img = img.rescaled (juce::jmax (1, juce::roundToInt ((float) img.getWidth() * k)),
                                juce::jmax (1, juce::roundToInt ((float) img.getHeight() * k)), juce::Graphics::highResamplingQuality);
        }
        const juce::Graphics::ScopedSaveState keep (g);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (img, r, juce::RectanglePlacement::centred);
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

    // --- glass surfaces: menus, tooltips, the plug-in chooser ---------------------------------------------------
    // a dark translucent body with a soft vertical gradient, a 1 px light line inside the top edge, a thin outline and
    // rounded corners. menu windows are see-through (their background colour has alpha), so the corners stay clear

    static constexpr float glassRadius = 8.0f;
    static inline const juce::Colour glassTop { 0xf0343941 }, glassBottom { 0xf422262c };

    static void drawGlass (juce::Graphics& g, juce::Rectangle<float> r, float radius = glassRadius)
    {
        g.setGradientFill (juce::ColourGradient (glassTop, 0.0f, r.getY(), glassBottom, 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, radius);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.07f), 0.0f, r.getY(),
                                                 juce::Colours::transparentWhite, 0.0f, r.getY() + 28.0f, false));
        g.fillRoundedRectangle (r.reduced (1.0f), radius - 1.0f);          // a faint sheen at the top
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.drawHorizontalLine (juce::roundToInt (r.getY() + 1.0f), r.getX() + radius, r.getRight() - radius); // inner light line
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);           // outline
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawRoundedRectangle (r.reduced (1.5f), radius - 1.0f, 1.0f);    // inner light edge
    }

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override
    {
        g.fillAll (juce::Colours::transparentBlack);
        drawGlass (g, juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height));
    }

    int getPopupMenuBorderSize() override { return 6; }

    void getIdealPopupMenuItemSize (const juce::String& text, bool separator, int standardHeight, int& w, int& h) override
    {
        if (separator) { w = 50; h = 9; return; }
        h = standardHeight > 0 ? juce::jmax (standardHeight, 24) : 26;
        // JUCE measures the text with the shortcut appended: room for both, plus the icon column and the margins
        w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (Fonts::regular (13.0f), text)) + 30 + 24 + h;
    }

    // item: soft rounded highlight, an icon (or tick) column on the left, the shortcut dimmed on the right
    void drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool separator, bool active, bool highlighted,
                            bool ticked, bool hasSubMenu, const juce::String& text, const juce::String& shortcut,
                            const juce::Drawable* icon, const juce::Colour* textColour) override
    {
        if (separator)
        {
            g.setColour (juce::Colours::white.withAlpha (0.08f));
            g.fillRect (area.reduced (10, 0).withHeight (1).withY (area.getCentreY()));
            return;
        }

        auto r = area.reduced (4, 1).toFloat();
        if (highlighted && active)
        {
            g.setGradientFill (juce::ColourGradient (theme::accent.brighter (0.12f), 0.0f, r.getY(), theme::accent.darker (0.08f),
                                                     0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.drawHorizontalLine (juce::roundToInt (r.getY() + 1.0f), r.getX() + 4.0f, r.getRight() - 4.0f);
        }

        const auto textCol = ! active ? theme::dim.withAlpha (0.6f)
                           : highlighted ? juce::Colours::white
                           : textColour != nullptr ? *textColour : theme::text;
        auto line = area.reduced (12, 0);
        auto iconArea = line.removeFromLeft (18).toFloat();
        if (icon != nullptr)
            icon->drawWithin (g, iconArea.withSizeKeepingCentre (14.0f, 14.0f), juce::RectanglePlacement::centred, active ? 1.0f : 0.5f);
        else if (ticked)
        {
            juce::Path tick;
            const auto c = iconArea.withSizeKeepingCentre (10.0f, 10.0f);
            tick.startNewSubPath (c.getX(), c.getCentreY());
            tick.lineTo (c.getX() + c.getWidth() * 0.38f, c.getBottom() - 1.0f);
            tick.lineTo (c.getRight(), c.getY() + 1.0f);
            g.setColour (highlighted ? juce::Colours::white : theme::accent.brighter (0.3f));
            g.strokePath (tick, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        line.removeFromLeft (6);

        if (hasSubMenu)
        {
            const auto a = line.removeFromRight (12).toFloat().withSizeKeepingCentre (5.0f, 9.0f);
            juce::Path arrow;
            arrow.startNewSubPath (a.getX(), a.getY());
            arrow.lineTo (a.getRight(), a.getCentreY());
            arrow.lineTo (a.getX(), a.getBottom());
            g.setColour (textCol.withMultipliedAlpha (0.8f));
            g.strokePath (arrow, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (shortcut.isNotEmpty())
        {
            g.setFont (Fonts::regular (12.0f));
            g.setColour (highlighted && active ? juce::Colours::white.withAlpha (0.75f) : theme::dim);
            g.drawText (shortcut, line, juce::Justification::centredRight, false);
        }

        g.setFont (ticked ? Fonts::medium (13.0f) : Fonts::regular (13.0f));
        g.setColour (textCol);
        g.drawFittedText (text, line, juce::Justification::centredLeft, 1, 0.9f);
    }

    // a short fade when a menu opens (150 ms)
    void preparePopupMenuWindow (juce::Component& w) override
    {
        w.setAlpha (0.0f);
        juce::Desktop::getInstance().getAnimator().animateComponent (&w, w.getBounds(), 1.0f, 150, false, 1.0, 0.0);
    }

    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent) override
    {
        const int w = juce::jmin (420, juce::roundToInt (juce::GlyphArrangement::getStringWidth (Fonts::regular (12.0f), text)) + 24);
        const int h = text.length() * 7 > 400 ? 44 : 28;
        return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 18,
                                     pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 8, w, h).constrainedWithin (parent);
    }

    void drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height) override
    {
        g.fillAll (juce::Colours::transparentBlack);
        drawGlass (g, juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height), 6.0f);
        g.setColour (theme::text);
        g.setFont (Fonts::regular (12.0f));
        g.drawFittedText (text, juce::Rectangle<int> (0, 0, width, height).reduced (10, 4), juce::Justification::centredLeft, 2);
    }

    // the call-out box of the plug-in chooser and other pop-up panels: the same glass, with its pointer
    void drawCallOutBoxBackground (juce::CallOutBox&, juce::Graphics& g, const juce::Path& path, juce::Image& cache) override
    {
        if (cache.isNull())
        {
            const auto b = path.getBounds().expanded (12.0f).getSmallestIntegerContainer();
            cache = juce::Image (juce::Image::ARGB, juce::jmax (1, b.getRight()), juce::jmax (1, b.getBottom()), true);
            juce::Graphics s (cache);
            juce::DropShadow (juce::Colours::black.withAlpha (0.5f), 16, { 0, 5 }).drawForPath (s, path);
        }
        g.drawImageAt (cache, 0, 0);
        const auto r = path.getBounds();
        g.setGradientFill (juce::ColourGradient (glassTop, 0.0f, r.getY(), glassBottom, 0.0f, r.getBottom(), false));
        g.fillPath (path);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.strokePath (path, juce::PathStrokeType (1.0f));
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.strokePath (path, juce::PathStrokeType (1.0f), juce::AffineTransform::translation (0.0f, 1.0f));
    }

    int getCallOutBoxBorderSize (const juce::CallOutBox&) override { return 14; }
    float getCallOutBoxCornerSize (const juce::CallOutBox&) override { return glassRadius; }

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

    // message boxes: the glass panel and a small vector badge instead of JUCE's large circle icon
    void drawAlertBox (juce::Graphics& g, juce::AlertWindow& alert, const juce::Rectangle<int>& textArea,
                       juce::TextLayout& textLayout) override
    {
        g.fillAll (theme::panel); // the box is an opaque window: square corners in the panel colour, not black
        drawGlass (g, alert.getLocalBounds().toFloat(), glassRadius);
        int iconSpace = 0;
        if (const auto type = alert.getAlertType(); type != juce::MessageBoxIconType::NoIcon)
        {
            const auto col = type == juce::MessageBoxIconType::WarningIcon ? juce::Colour (0xfff0a030) : theme::accent;
            const auto badge = juce::Rectangle<float> ((float) textArea.getX(), (float) textArea.getY() + 2.0f, 30.0f, 30.0f);
            g.setColour (col.withAlpha (0.16f));
            g.fillEllipse (badge);
            g.setColour (col);
            g.drawEllipse (badge.reduced (0.75f), 1.5f);
            g.setFont (Fonts::semibold (17.0f));
            g.drawText (type == juce::MessageBoxIconType::WarningIcon ? "!" : type == juce::MessageBoxIconType::QuestionIcon ? "?" : "i",
                        badge, juce::Justification::centred);
            iconSpace = 46;
        }
        textLayout.draw (g, textArea.withTrimmedLeft (iconSpace).toFloat());
    }

    int getAlertWindowButtonHeight() override { return 30; }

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
