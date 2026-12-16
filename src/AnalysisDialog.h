#pragma once
#include "Analysis.h"
#include "Look.h"

// Region > "BPM ve Key Bul…": analyses the whole region in the background and shows the tempo (to 0.01 BPM), the key,
// how sure it is, and the alternatives (half / double tempo, the relative key, the runner-up). the values can be
// corrected by hand or by tapping, and checked against the metronome from the region's start. "Projeye uygula" sets
// the project tempo; the region gets a label such as "128 BPM · F# min". low confidence is said plainly.
class AnalysisView : public juce::Component, private juce::Timer
{
public:
    std::function<void (double)> onTempo;               // Projeye uygula
    std::function<void (const juce::String&)> onTag;    // the region's label

    AnalysisView (const Clip& region, Engine& e) : engine (e), start (region.start)
    {
        bpm.setRange (30.0, 300.0, 0.01);
        bpm.setSliderStyle (juce::Slider::IncDecButtons);
        bpm.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 80, 26);
        bpm.onValueChange = [this] { repaint(); };
        for (int k = 0; k < 24; ++k) keyBox.addItem (analysis::keyName (k % 12, k >= 12), k + 1);
        keyBox.onChange = [this] { repaint(); };

        tap.onClick = [this] { tapped(); };
        metro.setButtonText (tr ("Metronomla dinle"));
        metro.setClickingTogglesState (true);
        metro.onClick = [this] { listen (metro.getToggleState()); };
        apply.onClick = [this] { if (onTempo) onTempo (bpm.getValue()); };
        apply.setColour (juce::TextButton::buttonColourId, theme::accent);
        tagBtn.onClick = [this] { if (onTag) onTag (label()); };

        for (auto* c : std::initializer_list<juce::Component*> { &bpm, &keyBox, &tap, &metro, &apply, &tagBtn })
        {
            addAndMakeVisible (c);
            c->setEnabled (false);
        }

        // the analysis runs on its own thread; the window shows a note until it is done
        juce::Component::SafePointer<AnalysisView> safe (this);
        Clip c = region;
        c.start = 0.0;
        c.mute = false;
        juce::Thread::launch ([safe, c]
        {
            const auto audio = renderClips ({ c }, 0.0, c.total(), c.src->rate);
            auto r = std::make_shared<analysis::Result> (analysis::analyse (audio, c.src->rate));
            juce::MessageManager::callAsync ([safe, r] { if (safe != nullptr) safe->show (*r); });
        });
        setSize (540, 400);
        startTimerHz (8);
    }

    ~AnalysisView() override { if (listening) { engine.playing = false; engine.metronome = wasMetronome; } }

    juce::String label() const
    {
        return juce::String (bpm.getValue(), std::abs (bpm.getValue() - std::round (bpm.getValue())) < 0.005 ? 0 : 2)
               + " BPM " + juce::String::fromUTF8 ("· ") + keyBox.getText();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        if (! done)
        {
            g.setColour (theme::text);
            g.setFont (Fonts::medium (14.0f));
            static const char* dots[] { "", ".", "..", "..." };
            g.drawText (tr ("Analiz ediliyor") + dots[(spin / 2) % 4], getLocalBounds().removeFromTop (120), juce::Justification::centred);
            return;
        }

        // the two values, large, with how sure each is
        auto big = [&] (juce::Rectangle<int> r, const juce::String& caption, const juce::String& value, float conf)
        {
            DeskLook::drawGlass (g, r.toFloat(), 10.0f);
            auto in = r.reduced (16, 10);
            g.setColour (theme::dim);
            g.setFont (Fonts::semibold (10.5f));
            g.drawText (caption, in.removeFromTop (16), juce::Justification::centredLeft);
            g.setColour (theme::text);
            Fonts::drawTabular (g, value, in.removeFromTop (44).toFloat(), juce::Justification::centredLeft, Fonts::light (38.0f));
            auto bar = in.removeFromTop (14).toFloat().withHeight (5.0f).translated (0.0f, 4.0f);
            g.setColour (theme::well);
            g.fillRoundedRectangle (bar, 2.5f);
            const auto col = conf >= 0.7f ? juce::Colour (0xff3fcf5f) : conf >= 0.45f ? juce::Colour (0xffe6c02a) : juce::Colour (0xffe8432f);
            g.setColour (col);
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * conf), 2.5f);
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (11.5f));
            g.drawText (tr ("Güven %") + juce::String (juce::roundToInt (conf * 100.0f)), in.removeFromTop (18), juce::Justification::centredLeft);
        };
        big (bpmCard, "TEMPO", juce::String (bpm.getValue(), 2), result.bpmConfidence);
        big (keyCard, tr ("TONALİTE"), keyBox.getText(), result.keyConfidence);

        // alternatives
        g.setColour (theme::dim);
        g.setFont (Fonts::semibold (10.5f));
        g.drawText (tr ("ALTERNATİFLER"), altArea.withHeight (16), juce::Justification::centredLeft);

        // an honest note when it is unsure
        if (result.bpmConfidence < 0.5f || result.keyConfidence < 0.5f || ! result.ok())
        {
            g.setColour (juce::Colour (0xffe6c02a));
            g.setFont (Fonts::regular (12.0f));
            const auto text = ! result.ok() ? tr ("Tempo bulunamadı (çok kısa ya da ritmik değil). Elle girin ya da tap ile ölçün.")
                            : result.bpmConfidence < 0.5f
                                ? tr ("Tempo emin değil: metronomla dinleyip doğrulayın; gerekirse alternatiflerden seçin ya da tap ile düzeltin.")
                                : tr ("Tonalite emin değil (az armoni ya da modal/atonal malzeme): kulakla doğrulayın.");
            g.drawFittedText (text, warnArea, juce::Justification::centredLeft, 2);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18, 14);
        auto cards = r.removeFromTop (112);
        bpmCard = cards.removeFromLeft (cards.getWidth() / 2 - 6);
        keyCard = cards.withTrimmedLeft (12);
        r.removeFromTop (10);
        auto edit = r.removeFromTop (28);
        bpm.setBounds (edit.removeFromLeft (bpmCard.getWidth()).removeFromLeft (170));
        keyBox.setBounds (keyCard.getX(), edit.getY(), 150, edit.getHeight());
        r.removeFromTop (12);
        altArea = r.removeFromTop (82);
        auto rowA = altArea.withTrimmedTop (18).withHeight (26), rowB = rowA.translated (0, 32); // tempo / key
        for (int i = 0; i < alternatives.size(); ++i)
        {
            auto& row = i < numBpmAlternatives ? rowA : rowB;
            alternatives[i]->setBounds (row.removeFromLeft (118));
            row.removeFromLeft (6);
        }
        r.removeFromTop (6);
        warnArea = r.removeFromTop (34);
        auto buttons = r.removeFromBottom (30);
        tap.setBounds (buttons.removeFromLeft (70));
        buttons.removeFromLeft (8);
        metro.setBounds (buttons.removeFromLeft (150));
        apply.setBounds (buttons.removeFromRight (130));
        buttons.removeFromRight (8);
        tagBtn.setBounds (buttons.removeFromRight (120));
    }

private:
    void show (const analysis::Result& r)
    {
        result = r;
        done = true;
        bpm.setValue (r.ok() ? r.bpm : engine.bpm.load(), juce::dontSendNotification);
        if (r.key >= 0) keyBox.setSelectedId (r.key + (r.minor ? 12 : 0) + 1, juce::dontSendNotification);
        for (auto& c : r.bpmAlternatives)
        {
            auto* b = alternatives.add (new juce::TextButton (juce::String (c.bpm, 2) + "  " + c.why));
            b->onClick = [this, v = c.bpm] { bpm.setValue (v); };
            addAndMakeVisible (b);
        }
        numBpmAlternatives = alternatives.size();
        for (auto& [name, score] : r.keyAlternatives)
        {
            auto* b = alternatives.add (new juce::TextButton (name));
            const auto plain = name.upToFirstOccurrenceOf (" (", false, false);
            b->onClick = [this, plain] { for (int i = 0; i < keyBox.getNumItems(); ++i) if (keyBox.getItemText (i) == plain) keyBox.setSelectedItemIndex (i); };
            addAndMakeVisible (b);
            juce::ignoreUnused (score);
        }
        for (auto* c : std::initializer_list<juce::Component*> { &bpm, &keyBox, &tap, &metro, &apply, &tagBtn }) c->setEnabled (true);
        if (onTag && r.ok()) onTag (label()); // the region is labelled right away; corrections can update it
        resized();
        repaint();
    }

    // tap tempo: the mean of the last taps (a pause of 2 s starts over)
    void tapped()
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        if (taps.size() >= 3) bpm.setValue (std::round (60000.0 / ((taps.back() - taps.front()) / (double) (taps.size() - 1)) * 100.0) / 100.0);
    }

    // plays from the region's start with the metronome at the value shown (the project tempo is put back afterwards)
    void listen (bool on)
    {
        if (on)
        {
            wasMetronome = engine.metronome;
            oldBpm = engine.bpm;
            engine.bpm = bpm.getValue();
            engine.metronome = true;
            engine.locate (start);
            engine.playing = true;
            listening = true;
        }
        else if (listening)
        {
            engine.playing = false;
            engine.metronome = wasMetronome;
            engine.bpm = oldBpm;
            listening = false;
        }
    }

    void timerCallback() override
    {
        if (! done) { ++spin; repaint (getLocalBounds().removeFromTop (120)); }
        if (listening && std::abs (engine.bpm.load() - bpm.getValue()) > 0.001) engine.bpm = bpm.getValue(); // follows edits
    }

    Engine& engine;
    const double start;
    analysis::Result result;
    bool done = false, listening = false, wasMetronome = false;
    double oldBpm = 120.0;
    int spin = 0, numBpmAlternatives = 0;
    std::vector<double> taps;
    juce::Rectangle<int> bpmCard, keyCard, altArea, warnArea;
    juce::Slider bpm;
    juce::ComboBox keyBox;
    juce::TextButton tap { "Tap" }, metro, apply { tr ("Projeye uygula") }, tagBtn { tr ("Etiketi güncelle") };
    juce::OwnedArray<juce::TextButton> alternatives;
};
