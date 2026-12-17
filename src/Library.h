#pragma once
#include "Settings.h"
#include "Widgets.h"
#include <thread>
#include <atomic>
#include <map>
#include <set>

// --- Sample browser (FL Studio style) ----------------------------------------------------------------------------
// the panel on the left of the main window: the library folders (Settings > Dosyalar) as a tree, a Favoriler node,
// one search box over an index of every sample (file, kit and folder names count; the index is cached on disk so the
// search works at once on the next start), click = listen, drag = drop on a track (new region) or on a step
// sequencer row (sample of that pad). drags carry "file:<path>\n<path>..." (dragFiles() reads it back)

inline juce::StringArray dragFiles (const juce::var& description)
{
    const auto s = description.toString();
    if (! s.startsWith ("file:")) return {};
    return juce::StringArray::fromLines (s.substring (5));
}

inline bool isSampleFile (const juce::File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;mp3;ogg"); }

class SoundBrowser : public juce::Component, private juce::ListBoxModel
{
public:
    std::function<void (const juce::File&)> onPreview;

    explicit SoundBrowser (Prefs& p) : prefs (p)
    {
        search.setTextToShowWhenEmpty (tr ("Ara: sample, kit, klasör"), theme::dim);
        search.setFont (Fonts::regular (12.5f));
        search.onTextChange = [this] { rebuild(); };
        search.onEscapeKey = [this] { search.clear(); rebuild(); };
        addBtn.setTooltip (tr ("Kütüphaneye klasör ekle"));
        addBtn.onClick = [this] { addFolder(); };
        favBtn.setTooltip (tr ("Yalnızca favoriler"));
        favBtn.setClickingTogglesState (true);
        favBtn.onClick = [this] { rebuild(); };
        list.setModel (this);
        list.setRowHeight (22);
        list.setMultipleSelectionEnabled (true);
        list.setColour (juce::ListBox::backgroundColourId, theme::well);
        list.setColour (juce::ListBox::outlineColourId, theme::seam);
        for (auto* c : std::initializer_list<juce::Component*> { &search, &addBtn, &favBtn, &list }) addAndMakeVisible (c);

        for (auto& line : juce::StringArray::fromLines (appFile ("favorites.txt").loadFileAsString()))
            if (line.isNotEmpty()) favourites.insert (line);
        for (auto& r : prefs.libraryFolders()) opened.insert (r); // the library roots start open
        loadIndex();
        reindex();
    }

    ~SoundBrowser() override { stopScan(); }

    // the folders changed in Settings: a fresh index
    void refresh() { reindex(); }

    // for tests: index now, on this thread
    void indexNow()
    {
        stopScan();
        index = scan (prefs.libraryFolders(), stop);
        scanning = false;
        rebuild();
    }

    int indexedCount() const { return (int) index.size(); }
    bool isScanning() const { return scanning; }

    // for tests: the files a search finds
    std::vector<juce::File> find (const juce::String& text) const
    {
        std::vector<juce::File> out;
        const auto words = juce::StringArray::fromTokens (text.toLowerCase().trim(), " ", "");
        for (auto& e : index)
        {
            bool ok = true;
            for (auto& w : words) ok = ok && e.key.contains (w);
            if (ok) out.push_back (e.file);
        }
        return out;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (13.0f));
        g.drawText (tr ("Tarayıcı"), 10, 6, getWidth() - 90, 22, juce::Justification::centredLeft);

        g.setColour (theme::dim);
        g.setFont (Fonts::regular (10.5f));
        juce::String info = scanning ? tr ("dizinleniyor…") : juce::String ((int) index.size()) + " sample";
        if (search.getText().isNotEmpty()) info = juce::String (found) + tr (" sonuç  •  ") + info;
        g.drawText (info, 10, getHeight() - 20, getWidth() - 20, 16, juce::Justification::centredLeft, true);

        if (prefs.libraryFolders().isEmpty())
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (12.0f));
            g.drawFittedText (tr ("Kütüphane boş.\n+ ile sample klasörlerini ekleyin\n(Ayarlar > Dosyalar'dan da eklenir)."),
                              list.getBounds().reduced (12).withHeight (80), juce::Justification::centredTop, 4);
        }
        g.setColour (theme::seam);
        g.fillRect (getWidth() - 1, 0, 1, getHeight());
    }

    void resized() override
    {
        auto r = getLocalBounds().withTrimmedRight (1).reduced (8, 6);
        auto top = r.removeFromTop (22);
        addBtn.setBounds (top.removeFromRight (26));
        top.removeFromRight (4);
        favBtn.setBounds (top.removeFromRight (26));
        r.removeFromTop (6);
        search.setBounds (r.removeFromTop (26));
        r.removeFromTop (6);
        r.removeFromBottom (18);
        list.setBounds (r);
    }

private:
    struct Entry { juce::File file; juce::String key; };
    struct Row { juce::File file; int depth = 0; bool dir = false, open = false, header = false, favRoot = false; juce::String label; };

    // --- index -------------------------------------------------------------------------------------------------------
    static juce::String keyOf (const juce::File& root, const juce::File& f)
    {
        return (root.getFileName() + "/" + f.getRelativePathFrom (root)).replaceCharacter ('\\', '/').toLowerCase();
    }

    void loadIndex()
    {
        const auto roots = prefs.libraryFolders();
        for (auto& line : juce::StringArray::fromLines (appFile ("library-index.txt").loadFileAsString()))
        {
            const juce::File f (line);
            for (auto& r : roots)
                if (f.isAChildOf (juce::File (r))) { index.push_back ({ f, keyOf (juce::File (r), f) }); break; }
        }
        rebuild();
    }

    void stopScan()
    {
        if (scanner.joinable()) { stop = true; scanner.join(); }
        stop = false;
    }

    static std::vector<Entry> scan (const juce::StringArray& roots, const std::atomic<bool>& cancel)
    {
        std::vector<Entry> list;
        for (auto& r : roots)
        {
            const juce::File root (r);
            if (! root.isDirectory()) continue;
            for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg", juce::File::findFiles))
            {
                if (cancel || list.size() >= 200000) break;
                list.push_back ({ entry.getFile(), keyOf (root, entry.getFile()) });
            }
        }
        return list;
    }

    void reindex()
    {
        stopScan();
        scanning = true;
        juce::Component::SafePointer<SoundBrowser> safe (this);
        const auto roots = prefs.libraryFolders();
        scanner = std::thread ([this, safe, roots]
        {
            const auto entries = scan (roots, stop);
            if (stop) return;
            juce::StringArray lines;
            for (auto& e : entries) lines.add (e.file.getFullPathName());
            appFile ("").createDirectory();
            appFile ("library-index.txt").replaceWithText (lines.joinIntoString ("\n"));
            juce::MessageManager::callAsync ([safe, entries]
            {
                if (safe == nullptr) return;
                safe->index = entries;
                safe->scanning = false;
                safe->rebuild();
            });
        });
    }

    // --- rows ----------------------------------------------------------------------------------------------------------
    void rebuild()
    {
        rows.clear();
        found = 0;
        const auto text = search.getText().trim();
        if (text.isNotEmpty()) // search: the hits grouped by kit (folder)
        {
            std::map<juce::String, std::vector<juce::File>> kits;
            for (auto& f : find (text))
            {
                if (favBtn.getToggleState() && favourites.count (f.getFullPathName()) == 0) continue;
                ++found;
                if (found <= 3000) kits[f.getParentDirectory().getFullPathName()].push_back (f);
            }
            for (auto& [kit, files] : kits)
            {
                Row h; h.header = true; h.label = juce::File (kit).getFileName(); h.file = juce::File (kit);
                rows.push_back (h);
                for (auto& f : files) { Row x; x.file = f; x.depth = 1; x.label = f.getFileName(); rows.push_back (x); }
            }
        }
        else
        {
            Row fav; fav.favRoot = true; fav.dir = true; fav.open = isOpen ("*fav"); fav.label = tr ("Favoriler");
            rows.push_back (fav);
            if (fav.open)
                for (auto& p : favourites)
                    if (juce::File (p).existsAsFile()) { Row x; x.file = juce::File (p); x.depth = 1; x.label = x.file.getFileName(); rows.push_back (x); }
            if (! favBtn.getToggleState())
                for (auto& r : prefs.libraryFolders())
                    addDir (juce::File (r), 0);
        }
        list.updateContent();
        list.repaint();
        repaint();
    }

    bool isOpen (const juce::String& key) const { return opened.count (key) > 0; }

    void addDir (const juce::File& d, int depth)
    {
        Row r; r.file = d; r.dir = true; r.depth = depth; r.label = d.getFileName(); r.open = isOpen (d.getFullPathName());
        rows.push_back (r);
        if (! r.open || depth > 12) return;
        auto dirs = d.findChildFiles (juce::File::findDirectories, false);
        auto files = d.findChildFiles (juce::File::findFiles, false);
        auto byName = [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; };
        std::sort (dirs.begin(), dirs.end(), byName);
        std::sort (files.begin(), files.end(), byName);
        for (auto& c : dirs) if (! c.isHidden()) addDir (c, depth + 1);
        for (auto& f : files)
            if (isSampleFile (f)) { Row x; x.file = f; x.depth = depth + 1; x.label = f.getFileName(); rows.push_back (x); }
    }

    void toggleOpen (const Row& r)
    {
        const auto key = r.favRoot ? juce::String ("*fav") : r.file.getFullPathName();
        if (! opened.erase (key)) opened.insert (key);
        rebuild();
    }

    void setFavourite (const juce::File& f, bool on)
    {
        if (on) favourites.insert (f.getFullPathName()); else favourites.erase (f.getFullPathName());
        juce::StringArray lines;
        for (auto& x : favourites) lines.add (x);
        appFile ("").createDirectory();
        appFile ("favorites.txt").replaceWithText (lines.joinIntoString ("\n"));
        rebuild();
    }

    void addFolder()
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Kütüphane klasörü"), juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto d = fc.getResult();
                                  if (! d.isDirectory()) return;
                                  auto list2 = prefs.libraryFolders();
                                  list2.addIfNotAlreadyThere (d.getFullPathName());
                                  prefs.setLibraryFolders (list2);
                                  opened.insert (d.getFullPathName());
                                  reindex();
                                  rebuild();
                              });
    }

    // --- ListBoxModel ---------------------------------------------------------------------------------------------------
    int getNumRows() override { return (int) rows.size(); }

    static constexpr int indent = 14;

    juce::Rectangle<int> starArea (int w, int h) const { return { w - 24, 0, 22, h }; }

    void paintListBoxItem (int index2, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (! juce::isPositiveAndBelow (index2, (int) rows.size())) return;
        const auto& r = rows[(size_t) index2];
        if (r.header)
        {
            g.setColour (theme::panel.darker (0.15f));
            g.fillRect (0, 0, w, h);
            g.setColour (theme::amber.withAlpha (0.85f));
            g.setFont (Fonts::semibold (10.5f));
            g.drawText (upper (r.label), 8, 0, w - 16, h, juce::Justification::centredLeft, true);
            return;
        }
        if (sel)
        {
            g.setColour (theme::accent.withAlpha (0.35f));
            g.fillRoundedRectangle (2.0f, 1.0f, (float) w - 4.0f, (float) h - 2.0f, 4.0f);
        }
        int x = 6 + r.depth * indent;
        const float cy = (float) h * 0.5f;
        if (r.dir)
        {
            juce::Path tri;
            if (r.open) tri.addTriangle ((float) x, cy - 3.0f, (float) x + 8.0f, cy - 3.0f, (float) x + 4.0f, cy + 3.0f);
            else tri.addTriangle ((float) x + 1.0f, cy - 4.0f, (float) x + 1.0f, cy + 4.0f, (float) x + 7.0f, cy);
            g.setColour (theme::dim);
            g.fillPath (tri);
            x += 12;
            g.setColour (r.favRoot ? theme::amber : juce::Colour (0xff6fa8dc));
            g.fillPath (fitIcon (r.favRoot ? icons::star() : folderIcon(), juce::Rectangle<float> ((float) x, cy - 7.0f, 14.0f, 14.0f)));
            x += 19;
        }
        else
        {
            g.setColour (juce::Colour (0xff7fd18b).withAlpha (0.85f));
            for (int i = 0; i < 4; ++i)
            {
                const float bh = (float) (i % 2 == 0 ? 8 : 4) + (float) i;
                g.fillRoundedRectangle ((float) x + 2.0f + (float) i * 3.0f, cy - bh * 0.5f, 2.0f, bh, 1.0f);
            }
            x += 19;
        }
        g.setColour (r.dir ? theme::text : theme::text.withAlpha (0.92f));
        g.setFont (r.dir ? Fonts::medium (12.5f) : Fonts::regular (12.5f));
        g.drawText (r.label, x, 0, w - x - 28, h, juce::Justification::centredLeft, true);

        if (! r.dir)
        {
            const bool fav = favourites.count (r.file.getFullPathName()) > 0;
            g.setColour (fav ? theme::amber : theme::dim.withAlpha (0.35f));
            g.fillPath (fitIcon (icons::star(), starArea (w, h).toFloat().withSizeKeepingCentre (12.0f, 12.0f)));
        }
    }

    static juce::Path folderIcon()
    {
        juce::Path p;
        p.startNewSubPath (0.05f, 0.2f); p.lineTo (0.4f, 0.2f); p.lineTo (0.5f, 0.32f); p.lineTo (0.95f, 0.32f);
        p.lineTo (0.95f, 0.85f); p.lineTo (0.05f, 0.85f); p.closeSubPath();
        return p;
    }

    void listBoxItemClicked (int index2, const juce::MouseEvent& e) override
    {
        if (! juce::isPositiveAndBelow (index2, (int) rows.size())) return;
        const auto r = rows[(size_t) index2];
        if (e.mods.isPopupMenu()) { rowMenu (r); return; }
        if (r.header) return;
        if (r.dir) { toggleOpen (r); return; }
        if (starArea (list.getVisibleRowWidth(), list.getRowHeight()).contains (e.getPosition().withY (2)))
        {
            setFavourite (r.file, favourites.count (r.file.getFullPathName()) == 0);
            return;
        }
        if (onPreview) onPreview (r.file);
    }

    void selectedRowsChanged (int last) override
    {
        // arrow keys walk the list and play each sample (as in FL Studio)
        if (juce::isPositiveAndBelow (last, (int) rows.size()) && list.getNumSelectedRows() == 1 && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
            if (const auto& r = rows[(size_t) last]; ! r.dir && ! r.header && onPreview) onPreview (r.file);
    }

    void returnKeyPressed (int last) override
    {
        if (juce::isPositiveAndBelow (last, (int) rows.size()) && rows[(size_t) last].dir) toggleOpen (rows[(size_t) last]);
    }

    void rowMenu (const Row& r)
    {
        juce::PopupMenu m;
        if (! r.dir && ! r.header)
        {
            const bool fav = favourites.count (r.file.getFullPathName()) > 0;
            m.addItem (fav ? tr ("Favorilerden çıkar") : tr ("Favorilere ekle"), [this, r, fav] { setFavourite (r.file, ! fav); });
            m.addItem (tr ("Dinle"), [this, r] { if (onPreview) onPreview (r.file); });
        }
        if (! r.favRoot)
            m.addItem (tr ("Klasörde göster"), [r] { r.file.revealToUser(); });
        if (r.dir && r.depth == 0 && ! r.favRoot)
            m.addItem (tr ("Kütüphaneden kaldır"), [this, r]
            {
                auto l = prefs.libraryFolders();
                l.removeString (r.file.getFullPathName());
                prefs.setLibraryFolders (l);
                reindex();
                rebuild();
            });
        m.addSeparator();
        m.addItem (tr ("Kütüphaneye klasör ekle…"), [this] { addFolder(); });
        m.addItem (tr ("Yeniden dizinle"), [this] { reindex(); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    juce::var getDragSourceDescription (const juce::SparseSet<int>& selected) override
    {
        juce::StringArray paths;
        for (int i = 0; i < selected.size(); ++i)
        {
            const int k = selected[i];
            if (juce::isPositiveAndBelow (k, (int) rows.size()) && ! rows[(size_t) k].dir && ! rows[(size_t) k].header)
                paths.add (rows[(size_t) k].file.getFullPathName());
        }
        return paths.isEmpty() ? juce::var() : juce::var ("file:" + paths.joinIntoString ("\n"));
    }

    bool mayDragToExternalWindows() const override { return true; } // also into the step sequencer's own window

    Prefs& prefs;
    juce::TextEditor search;
    IconButton addBtn { tr ("Klasör ekle"), [] { juce::Path p; p.addRectangle (0.44f, 0.15f, 0.12f, 0.7f); p.addRectangle (0.15f, 0.44f, 0.7f, 0.12f); return p; }() },
        favBtn { tr ("Favoriler"), icons::star(), theme::amber };
    juce::ListBox list;
    std::vector<Entry> index;
    std::vector<Row> rows;
    std::set<juce::String> favourites, opened;
    std::unique_ptr<juce::FileChooser> chooser;
    std::thread scanner;
    std::atomic<bool> stop { false };
    bool scanning = false;
    int found = 0;
};

// "Kütüphane": the sample browser in a floating panel that slides in from the right edge over the tracks and the
// mixer (the main window keeps its full width). its own close button, Esc or the Kütüphane button close it again.
// search, folders, favourites, preview and drag-and-drop are the SoundBrowser's
class LibraryDrawer : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onMoved;        // the slide moved a step: the owner places the panel again
    std::function<void (bool)> onToggled; // opened / closed (the owner lights its button)

    explicit LibraryDrawer (SoundBrowser& b) : browser (b)
    {
        addAndMakeVisible (browser);
        closeBtn.setTooltip (tr ("Kapat (Esc)"));
        closeBtn.onClick = [this] { show (false); };
        addAndMakeVisible (closeBtn);
        setWantsKeyboardFocus (true);
        setVisible (false);
    }

    bool isOpen() const { return open; }
    float shown() const { const float t = amount; return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); } // ease-out

    void show (bool on)
    {
        if (on == open) return;
        open = on;
        if (on) { setVisible (true); toFront (true); }
        startTimerHz (60);
        if (onToggled) onToggled (on);
    }

    void paint (juce::Graphics& g) override
    {
        // a soft shadow on the left edge, then the panel
        const auto r = getLocalBounds().toFloat().withTrimmedLeft ((float) shadowW);
        juce::ColourGradient shade (juce::Colours::black.withAlpha (0.0f), 0.0f, 0.0f, juce::Colours::black.withAlpha (0.35f),
                                    (float) shadowW, 0.0f, false);
        g.setGradientFill (shade);
        g.fillRect (0, 0, shadowW, getHeight());
        g.setColour (theme::panel);
        g.fillRect (r);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRect (r.getX(), 0.0f, 1.0f, (float) getHeight());
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (13.5f));
        g.drawText (tr ("Kütüphane"), juce::Rectangle<int> (shadowW + 12, 0, getWidth() - shadowW - 60, headH), juce::Justification::centredLeft);
        g.setColour (theme::seam);
        g.fillRect (shadowW, headH - 1, getWidth() - shadowW, 1);
    }

    void resized() override
    {
        auto r = getLocalBounds().withTrimmedLeft (shadowW);
        auto head = r.removeFromTop (headH);
        closeBtn.setBounds (head.removeFromRight (34).reduced (6));
        browser.setBounds (r);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { show (false); return true; }
        return false;
    }

    static constexpr int shadowW = 14, headH = 34;

private:
    void timerCallback() override
    {
        const float target = open ? 1.0f : 0.0f;
        amount = std::abs (target - amount) < 0.09f ? target : amount + (target > amount ? 0.09f : -0.09f); // ~180 ms
        if (onMoved) onMoved();
        if (amount == target)
        {
            stopTimer();
            if (! open) setVisible (false);
            else browser.grabKeyboardFocus();
        }
    }

    SoundBrowser& browser;
    IconButton closeBtn { tr ("Kapat"), icons::cross() };
    bool open = false;
    float amount = 0.0f;
};
