#pragma once
#include "PianoRoll.h"
#include "Library.h"
#include <thread>

// the sample browser of the drum editor: a folder (remembered), a search box (folder and kit names count too), the
// samples grouped by kit (their folder), click = listen, double-click = put it on the selected pad
class SampleBrowser : public juce::Component, private juce::ListBoxModel
{
public:
    std::function<void (const juce::File&)> onPreview, onAssign;

    SampleBrowser()
    {
        search.setTextToShowWhenEmpty (tr ("Ara: sample, kit, klasör"), theme::dim);
        search.onTextChange = [this] { filter(); };
        search.setFont (Fonts::regular (12.5f));
        folderBtn.onClick = [this] { chooseFolder(); };
        assignBtn.onClick = [this] { if (auto f = selectedFile(); f.existsAsFile() && onAssign) onAssign (f); };
        list.setModel (this);
        list.setRowHeight (22);
        list.setColour (juce::ListBox::backgroundColourId, theme::well);
        for (auto* c : std::initializer_list<juce::Component*> { &search, &folderBtn, &list, &assignBtn }) addAndMakeVisible (c);
        auto saved = juce::File (appFile ("drumfolder.txt").loadFileAsString().trim());
        if (! saved.isDirectory())
        {
            const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
            saved = home.getChildFile ("Splice").isDirectory() ? home.getChildFile ("Splice")
                                                               : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        }
        setFolder (saved);
    }

    ~SampleBrowser() override { if (scanner.joinable()) { stop = true; scanner.join(); } }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.0f));
        g.drawText (folder.getFullPathName() + (scanning ? tr ("  (taranıyor…)") : tr ("  •  ") + juce::String ((int) files.size()) + " sample"),
                    getLocalBounds().reduced (8, 0).withTrimmedTop (34).withHeight (16), juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto top = r.removeFromTop (26);
        folderBtn.setBounds (top.removeFromRight (80));
        top.removeFromRight (6);
        search.setBounds (top);
        r.removeFromTop (22);
        assignBtn.setBounds (r.removeFromBottom (28));
        r.removeFromBottom (6);
        list.setBounds (r);
    }

private:
    struct Row { juce::String kit; juce::File file; bool header = false; };

    void setFolder (const juce::File& f)
    {
        folder = f;
        appFile ("").createDirectory();
        appFile ("drumfolder.txt").replaceWithText (f.getFullPathName());
        if (scanner.joinable()) { stop = true; scanner.join(); }
        stop = false;
        scanning = true;
        files.clear();
        filter();
        juce::Component::SafePointer<SampleBrowser> safe (this);
        scanner = std::thread ([this, safe, f]
        {
            std::vector<juce::File> found;
            for (const auto& entry : juce::RangedDirectoryIterator (f, true, "*.wav;*.aif;*.aiff;*.flac", juce::File::findFiles))
            {
                if (stop || found.size() >= 20000) break;
                found.push_back (entry.getFile());
            }
            juce::MessageManager::callAsync ([safe, found]
            {
                if (safe == nullptr) return;
                safe->files = found;
                safe->scanning = false;
                safe->filter();
            });
        });
    }

    void chooseFolder()
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Sample klasörü"), folder);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc) { if (fc.getResult().isDirectory()) setFolder (fc.getResult()); });
    }

    // rows grouped by kit (the sample's folder); every word of the search must appear in the path below the root
    void filter()
    {
        const auto words = juce::StringArray::fromTokens (search.getText().trim(), " ", "");
        std::map<juce::String, std::vector<juce::File>> kits;
        for (auto& f : files)
        {
            const auto rel = f.getRelativePathFrom (folder);
            bool ok = true;
            for (auto& w : words) ok = ok && rel.containsIgnoreCase (w);
            if (ok) kits[f.getParentDirectory().getRelativePathFrom (folder)].push_back (f);
        }
        rows.clear();
        for (auto& [kit, list2] : kits)
        {
            rows.push_back ({ kit == "." ? folder.getFileName() : kit, {}, true });
            for (auto& f : list2) rows.push_back ({ kit, f, false });
            if (rows.size() > 6000) break;
        }
        list.updateContent();
        list.repaint();
        repaint();
    }

    // rows drag onto a pad row (the step sequencer) or a track
    juce::var getDragSourceDescription (const juce::SparseSet<int>& sel) override
    {
        const int r = sel.isEmpty() ? -1 : sel[0];
        return juce::isPositiveAndBelow (r, (int) rows.size()) && ! rows[(size_t) r].header
                   ? juce::var ("file:" + rows[(size_t) r].file.getFullPathName()) : juce::var();
    }
    bool mayDragToExternalWindows() const override { return true; }

    juce::File selectedFile() const
    {
        const int r = list.getSelectedRow();
        return juce::isPositiveAndBelow (r, (int) rows.size()) && ! rows[(size_t) r].header ? rows[(size_t) r].file : juce::File();
    }

    int getNumRows() override { return (int) rows.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
        const auto& r = rows[(size_t) row];
        if (r.header)
        {
            g.setColour (theme::panel);
            g.fillRect (0, 0, w, h);
            g.setColour (theme::dim);
            g.setFont (Fonts::semibold (10.5f));
            g.drawText (upper (r.kit), 8, 0, w - 16, h, juce::Justification::centredLeft, true);
            return;
        }
        if (sel) { g.setColour (theme::accent); g.fillRect (0, 0, w, h); }
        g.setColour (sel ? juce::Colours::white : theme::text);
        g.setFont (Fonts::regular (12.0f));
        g.drawText (r.file.getFileNameWithoutExtension(), 18, 0, w - 24, h, juce::Justification::centredLeft, true);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (row, (int) rows.size()) && ! rows[(size_t) row].header && onPreview) onPreview (rows[(size_t) row].file);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (row, (int) rows.size()) && ! rows[(size_t) row].header && onAssign) onAssign (rows[(size_t) row].file);
    }

    juce::TextEditor search;
    juce::TextButton folderBtn { tr ("Klasör…") }, assignBtn { tr ("Seçili satıra ata") };
    juce::ListBox list;
    juce::File folder;
    std::vector<juce::File> files;
    std::vector<Row> rows;
    std::unique_ptr<juce::FileChooser> chooser;
    std::thread scanner;
    std::atomic<bool> stop { false };
    bool scanning = false;
};

// the drum editor: sample browser on the left, one row per pad of the Drum Rack with 16 steps (1/16) per bar, quick
// fills per row (every step, every 2nd, every 4th, off-beats, clear). the steps are the notes of the MIDI region
// (pad row = note 36 + row), so the piano roll shows the same pattern
class StepSequencer : public juce::Component, public juce::DragAndDropContainer, public juce::DragAndDropTarget, private juce::Timer
{
    friend struct BeatTest;
public:
    StepSequencer (MidiHost h) : host (std::move (h))
    {
        browser.onPreview = [this] (const juce::File& f)
        {
            if (auto src = host.engine->readSource (f))
            {
                auto copy = std::make_shared<juce::AudioBuffer<float>> (src->audio);
                host.engine->playPreview (copy, src->rate);
            }
        };
        browser.onAssign = [this] (const juce::File& f) { assign (selectedRow, f); };
        addAndMakeVisible (browser);
        swing.setRange (0.0, 75.0, 1.0);
        swing.setTextValueSuffix (" %");
        swing.setSliderStyle (juce::Slider::LinearHorizontal);
        swing.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
        swing.setTooltip (tr ("Swing: çift numaralı 16'lıkları geciktirir (FL Studio gibi)"));
        swing.setColour (juce::Slider::trackColourId, theme::amber.withAlpha (0.8f));
        swing.setColour (juce::Slider::backgroundColourId, theme::well);
        swing.setColour (juce::Slider::thumbColourId, theme::text);
        swing.onDragEnd = [this] { applySwing(); };
        swing.onValueChange = [this] { if (! swing.isMouseButtonDown()) applySwing(); };
        addAndMakeVisible (swing);
        for (auto* b : { &steps16, &steps32 })
        {
            b->setClickingTogglesState (false);
            addAndMakeVisible (b);
        }
        steps16.setTooltip (tr ("16 adım (1 ölçü)"));
        steps32.setTooltip (tr ("32 adım (2 ölçü)"));
        steps16.onClick = [this] { setSteps (16); };
        steps32.onClick = [this] { setSteps (32); };
        setWantsKeyboardFocus (true);
        startTimerHz (20);
        setSize (1100, 520);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        auto* rack = drumRack();
        const auto clip = host.get ? host.get() : std::nullopt;
        if (rack == nullptr || ! clip.has_value())
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (14.0f));
            g.drawText (rack == nullptr ? tr ("Bu kanalda Drum Rack yok.") : tr ("Bu region artık yok."),
                        getLocalBounds().withTrimmedLeft (browserW), juce::Justification::centred);
            return;
        }

        const int n = numSteps (*clip);
        const auto playing = currentStep (*clip);
        static const juce::uint32 rowColours[] { 0xffc23aa8, 0xffd98a2b, 0xff5ccfcf, 0xff3f7fe0, 0xff57c05a, 0xffe6d34a, 0xff9b6ddf, 0xffe5534b };
        for (int row = 0; row < DrumRack::numPads; ++row)
        {
            const auto r = rowRect (row);
            const auto col = juce::Colour (rowColours[row]);
            g.setColour (row == selectedRow ? juce::Colour (0xff2c323a) : theme::panel);
            g.fillRoundedRectangle (r.toFloat(), 5.0f);
            if (row == selectedRow) { g.setColour (col.withAlpha (0.6f)); g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 5.0f, 1.0f); }
            if (row == dropRow) { g.setColour (theme::amber); g.drawRoundedRectangle (r.toFloat().reduced (1.0f), 5.0f, 2.0f); }

            auto info = r.withWidth (infoW).reduced (10, 4);
            g.setColour (theme::text);
            g.setFont (Fonts::medium (13.0f));
            g.drawText (rack->pads[row].name, info.removeFromTop (info.getHeight() / 2), juce::Justification::bottomLeft);
            g.setColour (rack->pads[row].sample != nullptr ? theme::dim : theme::rec.withAlpha (0.8f));
            g.setFont (Fonts::regular (10.5f));
            g.drawText (rack->pads[row].sample != nullptr ? rack->pads[row].file.getFileNameWithoutExtension() : tr ("sample yok (çift tıkla ata)"),
                        info, juce::Justification::topLeft, true);

            const auto fill = fillButton (row).toFloat();
            g.setColour (theme::slot);
            g.fillRoundedRectangle (fill, 4.0f);
            g.setColour (theme::text);
            g.setFont (Fonts::regular (11.0f));
            g.drawText (tr ("Doldur ▾"), fill, juce::Justification::centred);

            for (int s = 0; s < n; ++s)
            {
                const auto cell = stepRect (row, s, n).toFloat();
                const float vel = stepVelocity (*clip, row, s);
                const bool on = vel > 0.0f;
                auto base = on ? col.withMultipliedBrightness (0.6f + 0.4f * vel) : col.withAlpha (s / 4 % 2 == 0 ? 0.16f : 0.1f);
                if (s == playing) base = base.brighter (0.4f);
                g.setColour (base);
                g.fillRoundedRectangle (cell, 4.0f);
                if (on) { g.setColour (juce::Colours::white.withAlpha (0.25f)); g.drawRoundedRectangle (cell.reduced (0.5f), 4.0f, 1.0f); }
            }
        }

        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.5f));
        g.drawText (tr ("Tık: adım aç/kapat  •  Shift+tık: vurgulu  •  tekerlek / sağ tık: velocity  •  sample'ı sürükle ya da çift tıkla: ata"),
                    juce::Rectangle<int> (browserW + 12, getHeight() - 26, getWidth() - browserW - 430, 20), juce::Justification::centredLeft, true);
        g.drawText ("Swing", juce::Rectangle<int> (getWidth() - 300, getHeight() - 28, 50, 24), juce::Justification::centredRight);
    }

    void resized() override
    {
        browser.setBounds (getLocalBounds().removeFromLeft (browserW));
        swing.setBounds (getWidth() - 244, getHeight() - 28, 230, 24);
        steps32.setBounds (getWidth() - 360, getHeight() - 28, 44, 24);
        steps16.setBounds (getWidth() - 408, getHeight() - 28, 44, 24);
    }

    // wheel over a lit step: its velocity in 5 % steps
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const auto clip = host.get ? host.get() : std::nullopt;
        if (! clip.has_value() || drumRack() == nullptr) return;
        const int n = numSteps (*clip);
        for (int row = 0; row < DrumRack::numPads; ++row)
            for (int s = 0; s < n; ++s)
                if (stepRect (row, s, n).contains (e.getPosition()) && stepVelocity (*clip, row, s) > 0.0f)
                {
                    setVelocity (*clip, row, s, stepVelocity (*clip, row, s) + (w.deltaY > 0.0f ? 0.05f : -0.05f));
                    return;
                }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto clip = host.get ? host.get() : std::nullopt;
        if (! clip.has_value() || drumRack() == nullptr) return;
        const int n = numSteps (*clip);
        for (int row = 0; row < DrumRack::numPads; ++row)
        {
            if (fillButton (row).contains (e.getPosition())) { fillMenu (row); return; }
            if (rowRect (row).withWidth (infoW).contains (e.getPosition()))
            {
                selectedRow = row;
                previewPad (row);
                repaint();
                return;
            }
            for (int s = 0; s < n; ++s)
                if (stepRect (row, s, n).contains (e.getPosition()))
                {
                    if (e.mods.isPopupMenu() && stepVelocity (*clip, row, s) > 0.0f) { velocityMenu (*clip, row, s); return; }
                    toggle (*clip, row, s, e.mods.isShiftDown());
                    return;
                }
        }
    }

    // a sample dragged here (from this browser or the main one) onto a pad row: that pad's sample
    bool isInterestedInDragSource (const SourceDetails& d) override { return ! dragFiles (d.description).isEmpty(); }
    void itemDragMove (const SourceDetails& d) override
    {
        int over = -1;
        for (int row = 0; row < DrumRack::numPads; ++row)
            if (rowRect (row).contains (d.localPosition)) over = row;
        if (std::exchange (dropRow, over) != over) repaint();
    }
    void itemDragExit (const SourceDetails&) override { dropRow = -1; repaint(); }
    void itemDropped (const SourceDetails& d) override
    {
        const auto files = dragFiles (d.description);
        for (int row = 0; row < DrumRack::numPads; ++row)
            if (rowRect (row).contains (d.localPosition) && ! files.isEmpty())
            {
                selectedRow = row;
                assign (row, juce::File (files[0]));
            }
        dropRow = -1;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        for (int row = 0; row < DrumRack::numPads; ++row)
            if (rowRect (row).withWidth (infoW).contains (e.getPosition())) { selectedRow = row; chooseSample (row); }
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress (' ')) { if (host.playStop) host.playStop(); return true; }
        return false;
    }

private:
    static constexpr int browserW = 300, infoW = 170, rowH = 50, fillW = 74;

    DrumRack* drumRack() const
    {
        auto* ch = host.channel ? host.channel() : nullptr;
        return ch != nullptr && ch->instrument != nullptr ? dynamic_cast<DrumRack*> (ch->instrument->plugin.get()) : nullptr;
    }

    double spb() const { return 60.0 / host.engine->bpm.load(); }
    double regionBeats (const Clip& c) const { return c.length / spb(); }
    double firstBeat (const Clip& c) const { return c.offset / spb(); }
    int numSteps (const Clip& c) const { return juce::jlimit (4, 64, (int) std::round (regionBeats (c) * 4.0)); }

    juce::Rectangle<int> rowRect (int row) const { return { browserW + 12, 12 + row * (rowH + 6), getWidth() - browserW - 24, rowH }; }
    juce::Rectangle<int> fillButton (int row) const { auto r = rowRect (row); return { r.getRight() - fillW - 6, r.getY() + 12, fillW, r.getHeight() - 24 }; }

    juce::Rectangle<int> stepRect (int row, int s, int n) const
    {
        const auto r = rowRect (row);
        const int x0 = r.getX() + infoW, x1 = r.getRight() - fillW - 16;
        const float w = (float) (x1 - x0) / (float) n;
        const int gap = (s % 4 == 0 && s > 0) ? 4 : 2;
        return juce::Rectangle<float> ((float) x0 + w * (float) s + (float) gap, (float) r.getY() + 8.0f, w - (float) gap - 1.0f, (float) r.getHeight() - 16.0f).toNearestInt();
    }

    float stepVelocity (const Clip& c, int row, int s) const
    {
        if (c.midi == nullptr) return 0.0f;
        const double at = firstBeat (c) + s * 0.25;
        for (auto& n : c.midi->notes) // swung notes sit up to a 32nd later than their step
            if (n.pitch == DrumRack::firstNote + row && n.beat >= at - 0.02 && n.beat < at + 0.2) return n.vel;
        return 0.0f;
    }

    int currentStep (const Clip& c) const
    {
        if (! host.engine->playing) return -1;
        const double b = midiBeatOf (host, c, host.engine->position.load()) - firstBeat (c);
        const double len = regionBeats (c);
        if (b < 0.0 || len <= 0.0) return -1;
        const double within = std::fmod (b, len);
        return (int) (within / 0.25);
    }

    void write (const Clip& c, const std::function<void (std::vector<MidiNote>&)>& change)
    {
        auto data = std::make_shared<MidiData> (c.midi != nullptr ? *c.midi : MidiData());
        change (data->notes);
        data->sort();
        if (host.commit) host.commit (data);
        repaint();
    }

    // 16 or 32 steps: the region becomes one or two bars of 16ths
    void setSteps (int n)
    {
        if (host.resize) host.resize (n * 0.25 * spb());
        const auto clip = host.get ? host.get() : std::nullopt;
        steps16.setToggleState (clip.has_value() && numSteps (*clip) == 16, juce::dontSendNotification);
        steps32.setToggleState (clip.has_value() && numSteps (*clip) == 32, juce::dontSendNotification);
        repaint();
    }

    // where step s plays: on the grid, the odd 16ths pushed later by the swing (up to a 16th's half)
    double stepBeat (const Clip& c, int s) const { return firstBeat (c) + s * 0.25 + (s % 2 == 1 ? swing.getValue() / 100.0 * 0.125 : 0.0); }

    void setVelocity (const Clip& c, int row, int s, float v)
    {
        const int pitch = DrumRack::firstNote + row;
        const double at = firstBeat (c) + s * 0.25;
        write (c, [&] (std::vector<MidiNote>& notes)
        {
            for (auto& x : notes)
                if (x.pitch == pitch && x.beat >= at - 0.02 && x.beat < at + 0.2) x.vel = juce::jlimit (0.05f, 1.0f, v);
        });
    }

    void velocityMenu (const Clip& c, int row, int s)
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Velocity");
        for (int pct : { 100, 85, 70, 50, 30 })
            m.addItem (juce::String (pct) + " %", [this, c, row, s, pct] { setVelocity (c, row, s, (float) pct / 100.0f); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    // the swing value re-times the odd steps of every row
    void applySwing()
    {
        const auto clip = host.get ? host.get() : std::nullopt;
        if (! clip.has_value() || clip->midi == nullptr) return;
        const double first = firstBeat (*clip);
        write (*clip, [&] (std::vector<MidiNote>& notes)
        {
            for (auto& x : notes)
            {
                const int s = (int) std::floor ((x.beat - first + 0.02) / 0.25);
                if (s >= 0 && s % 2 == 1) x.beat = stepBeat (*clip, s);
            }
        });
    }

    void toggle (const Clip& c, int row, int s, bool accent)
    {
        const double at = stepBeat (c, s);
        const int pitch = DrumRack::firstNote + row;
        const bool on = stepVelocity (c, row, s) > 0.0f;
        write (c, [&] (std::vector<MidiNote>& notes)
        {
            notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const MidiNote& n) { return n.pitch == pitch && std::abs (n.beat - at) < 0.1; }),
                         notes.end());
            if (! on || accent) notes.push_back ({ at, 0.25, pitch, accent ? 1.0f : 0.8f });
        });
        if (! on) previewPad (row);
    }

    // quick fills: every step, every 2nd, every 4th, the off-beats, or nothing
    void fillMenu (int row)
    {
        juce::PopupMenu m;
        m.addItem (tr ("Her adım"), [this, row] { fill (row, 1, 0); });
        m.addItem (tr ("2'de 1"), [this, row] { fill (row, 2, 0); });
        m.addItem (tr ("4'te 1"), [this, row] { fill (row, 4, 0); });
        m.addItem (tr ("Offbeat (4'te 1, kaydırılmış)"), [this, row] { fill (row, 4, 2); });
        m.addItem (tr ("8'de 1"), [this, row] { fill (row, 8, 0); });
        m.addSeparator();
        m.addItem (tr ("Temizle"), [this, row] { fill (row, 0, 0); });
        m.addSeparator();
        m.addItem (tr ("Sample seç…"), [this, row] { chooseSample (row); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    void fill (int row, int every, int shift)
    {
        const auto clip = host.get ? host.get() : std::nullopt;
        if (! clip.has_value()) return;
        const int n = numSteps (*clip), pitch = DrumRack::firstNote + row;
        write (*clip, [&] (std::vector<MidiNote>& notes)
        {
            notes.erase (std::remove_if (notes.begin(), notes.end(), [pitch] (const MidiNote& x) { return x.pitch == pitch; }), notes.end());
            if (every > 0)
                for (int s = shift; s < n; s += every) notes.push_back ({ stepBeat (*clip, s), 0.25, pitch, s % 4 == 0 ? 0.9f : 0.75f });
        });
    }

    void chooseSample (int row)
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Sample seç"), juce::File(), "*.wav;*.aif;*.aiff;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, row] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) assign (row, fc.getResult()); });
    }

    void assign (int row, const juce::File& f)
    {
        auto* rack = drumRack();
        if (rack == nullptr) return;
        if (auto src = host.engine->readSource (f); src != nullptr && src->audio.getNumSamples() > 1)
        {
            rack->setSample (row, src, f, f.getFileNameWithoutExtension());
            crash::step (crash::u8 ("Drum Rack: pad ") + juce::String (row + 1) + " <- " + f.getFullPathName());
            previewPad (row);
        }
        else toast (f.getFileName() + tr (" okunamadı (desteklenen: WAV, AIFF, FLAC, MP3, OGG)"), Toasts::warning);
        repaint();
    }

    // the pad's sound through the channel (its Drum Rack, inserts, fader): triggered straight in the Drum Rack
    void previewPad (int row)
    {
        if (auto* ch = host.channel ? host.channel() : nullptr) host.engine->audition (*ch, DrumRack::firstNote + row, 0.9f, true);
    }

    void timerCallback() override
    {
        if (const auto clip = host.get ? host.get() : std::nullopt; clip.has_value())
        {
            steps16.setToggleState (numSteps (*clip) == 16, juce::dontSendNotification);
            steps32.setToggleState (numSteps (*clip) == 32, juce::dontSendNotification);
        }
        if (host.engine->playing || std::exchange (wasPlaying, host.engine->playing)) repaint();
        wasPlaying = host.engine->playing;
    }

    MidiHost host;
    SampleBrowser browser;
    juce::Slider swing;
    juce::TextButton steps16 { "16" }, steps32 { "32" };
    int dropRow = -1;
    std::unique_ptr<juce::FileChooser> chooser;
    int selectedRow = 0;
    bool wasPlaying = false;
};

// one window for the MIDI editors of a region (piano roll, or the step sequencer for a Drum Rack) with a switch
class MidiEditorWindow : public juce::DocumentWindow
{
public:
    MidiEditorWindow (MidiHost h, bool drums, const juce::String& title)
        : DocumentWindow (title, theme::bg, allButtons), host (std::move (h))
    {
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        show (drums);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void show (bool drums)
    {
        auto* holder = new Holder (*this, drums);
        if (drums) holder->editor = std::make_unique<StepSequencer> (host);
        else holder->editor = std::make_unique<PianoRoll> (host);
        holder->addAndMakeVisible (*holder->editor);
        holder->setSize (holder->editor->getWidth(), holder->editor->getHeight() + 30);
        setContentOwned (holder, true);
    }

    void closeButtonPressed() override { setVisible (false); }

private:
    // a slim bar to switch between the two editors, then the editor
    struct Holder : juce::Component
    {
        Holder (MidiEditorWindow& w, bool d) : owner (w), drums (d)
        {
            swap.setButtonText (drums ? tr ("Piyano Roll'a geç") : tr ("Step Sequencer'a geç"));
            swap.onClick = [this] { auto& o = owner; const bool next = ! drums; juce::MessageManager::callAsync ([&o, next] { o.show (next); }); };
            addAndMakeVisible (swap);
        }
        void paint (juce::Graphics& g) override { g.fillAll (theme::panel); }
        void resized() override
        {
            auto r = getLocalBounds();
            swap.setBounds (r.removeFromTop (30).reduced (6, 3).removeFromRight (180));
            if (editor != nullptr) editor->setBounds (r);
        }
        MidiEditorWindow& owner;
        const bool drums;
        juce::TextButton swap;
        std::unique_ptr<juce::Component> editor;
    };

    MidiHost host;
};
