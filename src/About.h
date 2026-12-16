#pragma once
#include "Look.h"

// Maşallah Studio > Hakkında: the logo, the name and version, what the program is
class AboutView : public juce::Component
{
public:
    AboutView() { setSize (420, 300); }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2c3138), 0.0f, 0.0f, juce::Colour (0xff1c1f24), 0.0f, r.getHeight(), false));
        g.fillAll();
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRect (0.0f, 0.0f, r.getWidth(), 1.0f);

        DeskLook::drawLogo (g, juce::Rectangle<float> (0.0f, 28.0f, r.getWidth(), 112.0f));

        g.setColour (theme::text);
        g.setFont (Fonts::semibold (22.0f));
        g.drawText (APP_NAME, 0, 152, getWidth(), 30, juce::Justification::centred);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (12.5f));
        g.drawText (tr ("Sürüm ") + APP_VERSION, 0, 182, getWidth(), 18, juce::Justification::centred);

        g.setColour (theme::text.withAlpha (0.85f));
        g.setFont (Fonts::regular (13.0f));
        g.drawFittedText (tr ("Kişisel kullanım için kayıt, düzenleme ve miks yazılımı."), 24, 214, getWidth() - 48, 20,
                          juce::Justification::centred, 1);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.5f));
        const auto fonts = Fonts::available() ? "SF Pro (" + Fonts::describe().joinIntoString (", ") + ")" : tr ("sistem yazı tipi");
        g.drawFittedText (tr ("C++ / JUCE  ·  Yazı tipi: ") + fonts, 24, 244, getWidth() - 48, 32, juce::Justification::centred, 2);
    }

    static void show (juce::Component* over)
    {
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (new AboutView());
        o.dialogTitle = APP_NAME + tr (" hakkında");
        o.dialogBackgroundColour = juce::Colour (0xff1c1f24);
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.componentToCentreAround = over;
        o.launchAsync();
    }
};
