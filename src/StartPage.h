#pragma once
#include "Settings.h"

// the start page (Studio One style): New Project, Open, templates on the left, recent projects with a small preview of
// their tracks and their date on the right, the audio device at the bottom. picking anything opens the main view
class StartPage : public juce::Component
{
public:
    std::function<void (const juce::String&)> onNew; // template name ("" = empty)
    std::function<void()> onOpen, onSettings;
    std::function<void (const juce::File&)> onRecent;

    StartPage (juce::RecentlyOpenedFilesList& r, juce::AudioDeviceManager& d) : recent (r), devices (d)
    {
        newBtn.onClick = [this] { if (onNew) onNew (selectedTemplate()); };
        openBtn.onClick = [this] { if (onOpen) onOpen(); };
        settingsBtn.onClick = [this] { if (onSettings) onSettings(); };
        newBtn.setColour (juce::TextButton::buttonColourId, theme::accent);
        for (auto* b : { &newBtn, &openBtn, &settingsBtn })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        }
        setWantsKeyboardFocus (false);
        refresh();
    }

    void refresh()
    {
        items.clear();
        for (int i = 0; i < recent.getNumFiles(); ++i)
        {
            const auto f = recent.getFile (i);
            if (! f.existsAsFile()) continue;
            Item it;
            it.file = f;
            it.when = f.getLastModificationTime();
            readPreview (f, it);
            items.push_back (std::move (it));
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        const auto r = getLocalBounds();

        // side panel
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a2f36), 0.0f, 0.0f, juce::Colour (0xff20242a), 0.0f,
                                                 (float) getHeight(), false));
        g.fillRect (side);
        g.setColour (theme::seam);
        g.fillRect (side.getRight() - 1, 0, 1, getHeight());

        // logo and name
        DeskLook::drawLogo (g, juce::Rectangle<float> (32.0f, 36.0f, 40.0f, 40.0f));
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (24.0f));
        g.drawText (APP_NAME, 84, 34, 260, 28, juce::Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (12.0f));
        g.drawText (tr ("Sürüm ") + APP_VERSION, 84, 60, 260, 18, juce::Justification::centredLeft);

        // templates
        g.setColour (theme::dim);
        g.setFont (Fonts::semibold (10.5f));
        g.drawText (tr ("ŞABLON"), templateArea.getX(), templateArea.getY() - 22, 200, 16, juce::Justification::centredLeft);
        for (int i = 0; i < numTemplates; ++i)
        {
            const auto t = templateRect (i).toFloat();
            const bool on = i == chosenTemplate, over = t.contains (getMouseXYRelative().toFloat());
            g.setColour (on ? theme::accent.withAlpha (0.22f) : over ? juce::Colours::white.withAlpha (0.05f) : juce::Colours::transparentBlack);
            g.fillRoundedRectangle (t, 6.0f);
            if (on)
            {
                g.setColour (theme::accent);
                g.drawRoundedRectangle (t.reduced (0.5f), 6.0f, 1.0f);
            }
            g.setColour (theme::text);
            g.setFont (on ? Fonts::medium (13.5f) : Fonts::regular (13.5f));
            g.drawText (tr (templates[i].name), t.reduced (12.0f, 0.0f).withTrimmedBottom (t.getHeight() * 0.45f), juce::Justification::bottomLeft);
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (11.5f));
            g.drawText (tr (templates[i].detail), t.reduced (12.0f, 0.0f).withTrimmedTop (t.getHeight() * 0.55f), juce::Justification::topLeft);
        }

        // recent projects
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (17.0f));
        g.drawText (tr ("Son projeler"), list.getX(), 34, 300, 26, juce::Justification::centredLeft);
        if (items.empty())
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (13.0f));
            g.drawText (tr ("Henüz proje yok. Soldan yeni bir proje başlatın."), list.withHeight (60), juce::Justification::centredLeft);
        }
        for (int i = 0; i < (int) items.size(); ++i)
        {
            const auto row = rowRect (i);
            if (row.getBottom() > list.getBottom()) break;
            paintItem (g, items[(size_t) i], row, row.contains (getMouseXYRelative()));
        }

        // audio status
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.5f));
        auto* dev = devices.getCurrentAudioDevice();
        const auto status = dev == nullptr ? tr ("Ses aygıtı açık değil")
                                           : dev->getTypeName() + tr ("  •  ") + dev->getName() + tr ("  •  ")
                                                 + juce::String (dev->getCurrentSampleRate() / 1000.0, 1) + tr (" kHz  •  ")
                                                 + juce::String (dev->getCurrentBufferSizeSamples()) + tr (" örnek");
        g.drawText (status, side.getX() + 32, r.getBottom() - 74, side.getWidth() - 48, 18, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        side = r.removeFromLeft (juce::jmin (360, getWidth() / 3));
        auto s = side.reduced (32, 0).withTrimmedTop (104);
        newBtn.setBounds (s.removeFromTop (38));
        s.removeFromTop (10);
        openBtn.setBounds (s.removeFromTop (34));
        s.removeFromTop (40);
        templateArea = s.removeFromTop (numTemplates * 58);
        settingsBtn.setBounds (side.getX() + 32, getHeight() - 50, 150, 30);
        list = r.reduced (40, 0).withTrimmedTop (74).withTrimmedBottom (30);
    }

    void mouseMove (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < numTemplates; ++i)
            if (templateRect (i).contains (e.getPosition()))
            {
                if (chosenTemplate == i && e.getNumberOfClicks() > 1 && onNew) onNew (selectedTemplate());
                chosenTemplate = i;
                repaint();
                return;
            }
        for (int i = 0; i < (int) items.size(); ++i)
            if (rowRect (i).contains (e.getPosition()) && onRecent)
            {
                onRecent (items[(size_t) i].file);
                return;
            }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < numTemplates; ++i)
            if (templateRect (i).contains (e.getPosition()) && onNew) { chosenTemplate = i; onNew (selectedTemplate()); return; }
    }

private:
    struct Item
    {
        juce::File file;
        juce::Time when;
        int tracks = 0, buses = 0;
        double bpm = 120.0, length = 0.0;
        std::vector<std::vector<std::pair<float, float>>> lanes; // per track: region start / end as 0..1 of the length
        std::vector<juce::Colour> colours;
    };

    struct Template { const char* id; const char* name; const char* detail; };
    static constexpr int numTemplates = 5;
    static constexpr Template templates[numTemplates] {
        { "", "Boş proje", "Hiç kanal yok" },
        { "vocal", "Vokal kayıt", "2 vokal, beat, Reverb ve Delay aux" },
        { "mix", "Miks", "8 audio kanal, Reverb ve Delay aux" },
        { "beat", "Beat", "Davul, bas, klavye (instrument) ve vokal" },
        { "record", "Kayıt (4 iz)", "4 audio iz, ilki kayda hazır" } };

    juce::String selectedTemplate() const { return templates[chosenTemplate].id; }

    juce::Rectangle<int> templateRect (int i) const { return templateArea.withHeight (52).translated (0, i * 58); }
    juce::Rectangle<int> rowRect (int i) const { return list.withHeight (64).translated (0, i * 70); }

    // reads just enough of the project file for the thumbnail: track count, region spans, colours
    static void readPreview (const juce::File& f, Item& it)
    {
        if (f.getSize() > 20 * 1024 * 1024) return;
        const auto v = juce::JSON::parse (f);
        if (! v.isObject()) return;
        it.bpm = (double) v.getProperty ("bpm", 120.0);
        if (auto* b = v.getProperty ("buses", juce::var()).getArray()) it.buses = b->size();
        auto* tracks = v.getProperty ("tracks", juce::var()).getArray();
        if (tracks == nullptr) return;
        it.tracks = tracks->size();
        std::vector<std::vector<std::pair<double, double>>> spans;
        for (auto& t : *tracks)
        {
            spans.emplace_back();
            it.colours.push_back (juce::Colour::fromString (t.getProperty ("colour", "ff3d7fd0").toString()));
            if (auto* clips = t.getProperty ("clips", juce::var()).getArray())
                for (auto& c : *clips)
                {
                    const double s = c.getProperty ("start", 0.0), l = juce::jmax ((double) c.getProperty ("length", 0.0),
                                                                                   (double) c.getProperty ("span", 0.0));
                    spans.back().push_back ({ s, s + l });
                    it.length = juce::jmax (it.length, s + l);
                }
        }
        for (auto& lane : spans)
        {
            it.lanes.emplace_back();
            for (auto& [a, b] : lane)
                it.lanes.back().push_back ({ (float) (a / juce::jmax (1.0, it.length)), (float) (b / juce::jmax (1.0, it.length)) });
        }
    }

    void paintItem (juce::Graphics& g, const Item& it, juce::Rectangle<int> row, bool over) const
    {
        const auto r = row.toFloat();
        g.setColour (over ? juce::Colour (0xff2a3038) : theme::panel.withAlpha (0.6f));
        g.fillRoundedRectangle (r, 6.0f);

        // thumbnail: one thin lane per track, regions as bars in the track colour
        auto thumb = r.reduced (8.0f).removeFromLeft (120.0f);
        g.setColour (theme::well);
        g.fillRoundedRectangle (thumb, 4.0f);
        const int n = juce::jmin (12, (int) it.lanes.size());
        if (n > 0)
        {
            const float lh = (thumb.getHeight() - 6.0f) / (float) n;
            for (int i = 0; i < n; ++i)
                for (auto& [a, b] : it.lanes[(size_t) i])
                {
                    g.setColour (it.colours[(size_t) i].withAlpha (0.85f));
                    g.fillRect (thumb.getX() + 3.0f + a * (thumb.getWidth() - 6.0f), thumb.getY() + 3.0f + (float) i * lh,
                                juce::jmax (1.5f, (b - a) * (thumb.getWidth() - 6.0f)), juce::jmax (1.0f, lh - 1.0f));
                }
        }

        auto text = r.reduced (8.0f).withTrimmedLeft (136.0f);
        g.setColour (theme::text);
        g.setFont (Fonts::medium (14.0f));
        g.drawText (it.file.getFileNameWithoutExtension(), text.removeFromTop (22.0f), juce::Justification::bottomLeft, true);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.5f));
        const int mins = (int) (it.length / 60.0), secs = (int) std::fmod (it.length, 60.0);
        g.drawText (juce::String (it.tracks) + tr (" iz, ") + juce::String (it.buses) + tr (" aux/bus  •  ") + juce::String (it.bpm, 0)
                        + tr (" BPM  •  ") + juce::String (mins) + ":" + juce::String (secs).paddedLeft ('0', 2)
                        + tr ("  •  ") + it.when.formatted ("%d.%m.%Y %H:%M"),
                    text.removeFromTop (18.0f), juce::Justification::centredLeft, true);
        g.drawText (it.file.getParentDirectory().getFullPathName(), text.removeFromTop (16.0f), juce::Justification::centredLeft, true);
    }

    juce::RecentlyOpenedFilesList& recent;
    juce::AudioDeviceManager& devices;
    std::vector<Item> items;
    juce::TextButton newBtn { tr ("Yeni Proje") }, openBtn { tr ("Proje Aç…") }, settingsBtn { tr ("Ayarlar…") };
    juce::Rectangle<int> side, list, templateArea;
    int chosenTemplate = 0;
};
