#pragma once
#include "Doc.h"

class PluginLibrary;

// the plug-in chooser that opens from an insert slot: a search box on top (filters as you type, by plug-in and maker
// name), makers on the left, their plug-ins on the right, all in one panel of limited height that scrolls inside.
// Enter picks the highlighted plug-in, Esc closes
class PluginPicker : public juce::Component, private juce::Timer
{
public:
    using Pick = std::function<void (const juce::PluginDescription&)>;

    struct Source // what to list; filled by the owner so this file does not need the library's insides
    {
        std::function<juce::Array<juce::PluginDescription>()> types;
        std::function<double()> progress;      // < 1 while a scan runs
        std::function<void()> rescan, addFolder;
    };

    PluginPicker (Source s, bool canRemove, bool instruments, Pick p, std::function<void()> remove)
        : source (std::move (s)), pick (std::move (p)), onRemove (std::move (remove)), wantInstruments (instruments)
    {
        search.setTextToShowWhenEmpty (tr ("Ara: plug-in ya da üretici"), theme::dim);
        search.setFont (Fonts::regular (13.0f));
        search.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff101317));
        search.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff2c333d));
        search.setColour (juce::TextEditor::focusedOutlineColourId, theme::accent);
        search.setColour (juce::TextEditor::textColourId, theme::text);
        search.setIndents (8, 5);
        search.onTextChange = [this] { refilter(); };
        search.onReturnKey = [this] { choose (plugins.getSelectedRow()); };
        search.onEscapeKey = [this] { close(); };
        addAndMakeVisible (search);

        for (auto* l : { &makers, &plugins })
        {
            l->setRowHeight (22);
            l->setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff15191e));
            l->setColour (juce::ListBox::outlineColourId, juce::Colour (0xff0a0c0e));
            l->setOutlineThickness (1);
            l->getViewport()->setScrollBarThickness (8);
            addAndMakeVisible (*l);
        }
        // list modelleri owner işaretçisini kullanır (getNumRows → owner->makerNames/shown),
        // dolayısıyla atama setModel'den önce olmalı: setModel eşzamanlı updateContent()->getNumRows()
        // çağırır ve henüz atanmamış owner üzerinden null işaretçi okunup program çöker
        makerModel.owner = pluginModel.owner = this;

        makers.setModel (&makerModel);
        plugins.setModel (&pluginModel);

        removeBtn.setVisible (canRemove);
        removeBtn.onClick = [this] { auto f = onRemove; close(); if (f) f(); };
        rescanBtn.onClick = [this] { if (source.rescan) source.rescan(); };
        folderBtn.onClick = [this] { if (source.addFolder) source.addFolder(); };
        for (auto* b : { &removeBtn, &rescanBtn, &folderBtn })
        {
            b->setWantsKeyboardFocus (false);
            addChildComponent (b);
        }
        rescanBtn.setVisible (true);
        folderBtn.setVisible (true);
        rescanBtn.setTooltip (tr ("Plug-in klasörlerini yeniden tara"));

        reload();
        const auto screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea;
        setSize (560, juce::jlimit (260, juce::jmax (260, screen.getHeight() / 2), 120 + 22 * juce::jmax (8, (int) all.size())));
        startTimerHz (4);
    }

    ~PluginPicker() override
    {
        makers.setModel (nullptr);
        plugins.setModel (nullptr);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1d2228));
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.0f));
        g.drawText (status, getLocalBounds().reduced (10, 8).removeFromBottom (24).withTrimmedLeft (250),
                    juce::Justification::centredRight);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        search.setBounds (r.removeFromTop (28));
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (26);
        r.removeFromBottom (6);
        makers.setBounds (r.removeFromLeft (180));
        r.removeFromLeft (6);
        plugins.setBounds (r);

        if (removeBtn.isVisible()) removeBtn.setBounds (bottom.removeFromLeft (96).reduced (0, 1));
        folderBtn.setBounds (bottom.removeFromLeft (110).withTrimmedLeft (6).reduced (0, 1));
        rescanBtn.setBounds (bottom.removeFromLeft (96).withTrimmedLeft (6).reduced (0, 1));
    }

    void visibilityChanged() override
    {
        if (isShowing()) juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PluginPicker> (this)]
        {
            if (safe != nullptr) safe->search.grabKeyboardFocus();
        });
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey)
        {
            const int row = juce::jlimit (0, juce::jmax (0, (int) shown.size() - 1),
                                          plugins.getSelectedRow() + (k == juce::KeyPress::upKey ? -1 : 1));
            plugins.selectRow (row);
            return true;
        }
        return false;
    }

private:
    struct MakerModel : juce::ListBoxModel
    {
        PluginPicker* owner = nullptr;
        int getNumRows() override { return (int) owner->makerNames.size(); }
        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, (int) owner->makerNames.size())) return;
            owner->paintRow (g, w, h, selected, owner->makerNames[(size_t) row], owner->makerCounts[(size_t) row], {});
        }
        void selectedRowsChanged (int) override { owner->refilter (false); }
    };

    struct PluginModel : juce::ListBoxModel
    {
        PluginPicker* owner = nullptr;
        int getNumRows() override { return (int) owner->shown.size(); }
        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, (int) owner->shown.size())) return;
            const auto& d = owner->all[(size_t) owner->shown[(size_t) row]];
            owner->paintRow (g, w, h, selected, d.name, -1, owner->searching() ? d.manufacturerName : juce::String());
        }
        void listBoxItemClicked (int row, const juce::MouseEvent&) override { owner->choose (row); }
        void returnKeyPressed (int row) override { owner->choose (row); }
    };

    void paintRow (juce::Graphics& g, int w, int h, bool selected, const juce::String& text, int count,
                   const juce::String& detail) const
    {
        if (selected)
        {
            g.setColour (juce::Colour (0xff2b6cc4));
            g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 1.0f, (float) w - 4.0f, (float) h - 2.0f), 3.0f);
        }
        g.setColour (selected ? juce::Colours::white : theme::text);
        g.setFont (selected ? Fonts::medium (12.5f) : Fonts::regular (12.5f));
        auto r = juce::Rectangle<int> (10, 0, w - 18, h);
        if (count >= 0)
        {
            g.setColour (selected ? juce::Colours::white.withAlpha (0.7f) : theme::dim);
            g.setFont (Fonts::regular (11.0f));
            g.drawText (juce::String (count), r.removeFromRight (34), juce::Justification::centredRight);
            g.setColour (selected ? juce::Colours::white : theme::text);
            g.setFont (selected ? Fonts::medium (12.5f) : Fonts::regular (12.5f));
        }
        if (detail.isNotEmpty())
        {
            g.setColour (selected ? juce::Colours::white.withAlpha (0.7f) : theme::dim);
            g.setFont (Fonts::regular (11.0f));
            g.drawText (detail, r.removeFromRight (juce::jmin (170, r.getWidth() / 2)), juce::Justification::centredRight, true);
            g.setColour (selected ? juce::Colours::white : theme::text);
            g.setFont (selected ? Fonts::medium (12.5f) : Fonts::regular (12.5f));
        }
        g.drawText (text, r, juce::Justification::centredLeft, true);
    }

    bool searching() const { return search.getText().trim().isNotEmpty(); }

    // all types of the wanted kind, the built-ins first; makers sorted, "All" on top
    void reload()
    {
        all.clear();
        size_t builtins = 0;
        juce::PluginDescription eq;
        eq.name = "Channel EQ";
        eq.pluginFormatName = eq.manufacturerName = eq.fileOrIdentifier = BUILTIN_FORMAT;
        if (! wantInstruments) all.push_back (eq);
        if (wantInstruments && builtinInstruments) for (auto& d : builtinInstruments()) all.push_back (d);
        builtins = all.size();

        if (source.types)
            for (auto& d : source.types())
                if (d.isInstrument == wantInstruments) all.push_back (d);

        std::stable_sort (all.begin() + (std::ptrdiff_t) builtins, all.end(), [] (const auto& a, const auto& b)
        {
            const int m = a.manufacturerName.compareIgnoreCase (b.manufacturerName);
            return m != 0 ? m < 0 : a.name.compareIgnoreCase (b.name) < 0;
        });

        std::map<juce::String, int> counts;
        for (auto& d : all) ++counts[d.manufacturerName.isEmpty() ? juce::String ("?") : d.manufacturerName];
        const auto keep = selectedMaker();
        makerNames = { tr ("Tümü") };
        makerCounts = { (int) all.size() };
        for (auto& [m, c] : counts) { makerNames.push_back (m); makerCounts.push_back (c); }
        makers.updateContent();
        int row = 0;
        for (size_t i = 0; i < makerNames.size(); ++i)
            if (makerNames[i] == keep) row = (int) i;
        makers.selectRow (row, false, true);
        refilter (false);
        known = source.types ? (size_t) source.types().size() : 0;
        external = (int) (all.size() - builtins);
    }

    juce::String selectedMaker() const
    {
        const int r = makers.getSelectedRow();
        return r > 0 && r < (int) makerNames.size() ? makerNames[(size_t) r] : juce::String();
    }

    // search: every word must appear in "name maker"; while searching, the maker list only narrows the result
    void refilter (bool resetMaker = true)
    {
        if (resetMaker && searching() && makers.getSelectedRow() != 0) makers.selectRow (0, false, true);
        const auto words = juce::StringArray::fromTokens (search.getText().trim(), " ", "");
        const auto maker = selectedMaker();
        shown.clear();
        for (size_t i = 0; i < all.size(); ++i)
        {
            const auto& d = all[i];
            if (maker.isNotEmpty() && d.manufacturerName != maker) continue;
            const auto hay = d.name + " " + d.manufacturerName;
            bool ok = true;
            for (auto& w : words) ok = ok && hay.containsIgnoreCase (w);
            if (ok) shown.push_back ((int) i);
        }
        plugins.updateContent();
        plugins.selectRow (shown.empty() ? -1 : 0, false, true);
        plugins.repaint();
    }

    void choose (int row)
    {
        if (! juce::isPositiveAndBelow (row, (int) shown.size())) return;
        const auto d = all[(size_t) shown[(size_t) row]];
        auto f = pick;
        close();
        if (f) f (d);
    }

    void close()
    {
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
    }

    void timerCallback() override
    {
        const double p = source.progress ? source.progress() : 1.0;
        const auto now = p < 1.0 ? tr ("Taranıyor %") + juce::String (juce::roundToInt (p * 100.0))
                                 : juce::String (external) + " plug-in";
        if (now != status) { status = now; repaint(); }
        if (source.types && (size_t) source.types().size() != known && ! searching()) reload(); // a scan added some
    }

public:
    // the built-in instruments (drum rack); set where they are defined
    static inline std::function<std::vector<juce::PluginDescription>()> builtinInstruments;

private:
    Source source;
    Pick pick;
    std::function<void()> onRemove;
    const bool wantInstruments;
    juce::TextEditor search;
    juce::ListBox makers, plugins;
    MakerModel makerModel;
    PluginModel pluginModel;
    juce::TextButton removeBtn { tr ("Plug-in yok") }, rescanBtn { tr ("Yeniden tara") },
        folderBtn { tr ("Klasör ekle…") };
    std::vector<juce::PluginDescription> all;
    std::vector<juce::String> makerNames;
    std::vector<int> makerCounts, shown;
    size_t known = 0;
    int external = 0;
    juce::String status;
};
