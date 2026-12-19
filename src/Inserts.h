#pragma once
#include "Doc.h"
#include "PluginPicker.h"
#include "Widgets.h"
#include <map>

inline juce::File appFile (const juce::String& name)
{
    return name.isEmpty() ? appDataFolder() : appDataFolder().getChildFile (name);
}

// runs in a child process, so a crashing plugin only takes down that process
inline void scanChild (const juce::String& plugin, const juce::File& out)
{
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile (types, plugin);

    juce::XmlElement xml ("types");
    for (auto* d : types) xml.addChildElement (d->createXml().release());
    xml.writeTo (out);
}

// the plug-in list is cached in plugins.xml with the size and date of every file; a scan only looks at new or changed
// files, 4 to 8 at a time, each in its own child process. a file that crashes or hangs is blacklisted (cached as bad)
// until it changes or "Rescan" is pressed. the list stays usable while the scan runs.
// shell plug-ins (Waves' WaveShell and the like) hold hundreds of plug-ins in one file: VST3 has no way to list them
// without opening every one, which takes minutes, so such files get a long time limit (30 min, 60 s for the rest)
// and every plug-in inside is listed on its own
class PluginLibrary : private juce::Timer
{
public:
    juce::VST3PluginFormat format;
    juce::KnownPluginList list;
    double progress = 0.0; // 0..1 while scanning, for the progress bar

    ~PluginLibrary() override
    {
        stopTimer();
        scanner.reset();
        if (dirty) save();
    }

    bool scanning() const { return scanner != nullptr; }

    // what the scan is doing now, for the status bar and the Settings page ("12 / 140 - WaveShell1-VST3 ...")
    juce::String scanStatus() const
    {
        if (scanner == nullptr) return {};
        juce::StringArray names;
        {
            const juce::ScopedLock sl (scanner->lock);
            names = scanner->current;
        }
        juce::String s = juce::String (scanner->finished.load()) + " / " + juce::String (scanner->total.load());
        if (! names.isEmpty())
        {
            s << "  " << juce::File (names[0]).getFileNameWithoutExtension();
            if (names.size() > 1) s << " +" << (names.size() - 1);
            for (auto& n : names)
                if (isShell (n)) { s << tr (" (shell: uzun sürebilir)"); break; }
        }
        return s;
    }

    const juce::StringArray& getFolders() const { return folders; }

    void removeFolder (const juce::String& f)
    {
        folders.removeString (f);
        save();
        scan();
    }

    static bool isShell (const juce::String& path)
    {
        const auto name = juce::File (path).getFileName();
        return name.containsIgnoreCase ("shell") || name.containsIgnoreCase ("waves");
    }

    static constexpr int scanVersion = 2; // bump: files blacklisted by an older scanner are tried again

    void load()
    {
        if (const auto xml = juce::parseXML (appFile ("plugins.xml")))
        {
            const bool current = xml->getIntAttribute ("scanVersion") >= scanVersion;
            if (auto* known = xml->getChildByName ("KNOWNPLUGINS"))
                list.recreateFromXml (*known);
            for (auto* e : xml->getChildWithTagNameIterator ("folder"))
                folders.add (e->getStringAttribute ("path"));
            for (auto* e : xml->getChildWithTagNameIterator ("file"))
            {
                const bool bad = e->getBoolAttribute ("bad");
                if (bad && ! current) continue; // an older scanner gave up on it (shells timed out): try again
                cache[e->getStringAttribute ("path")] = { e->getStringAttribute ("size").getLargeIntValue(),
                                                          e->getStringAttribute ("time").getLargeIntValue(), bad };
            }
        }
        scan(); // in the background; the window does not wait for it
    }

    // force: forget the cache and the blacklist and look at every file again
    void scan (bool force = false)
    {
        if (scanner != nullptr) { again = juce::jmax (again, force ? 2 : 1); return; }
        if (force) cache.clear();
        progress = 0.0;
        scanner = std::make_unique<Scanner> (folders, cache);
        scanner->startThread();
        startTimerHz (10);
    }

    void addFolder()
    {
        chooser = std::make_unique<juce::FileChooser> ("VST3 folder");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (! fc.getResult().isDirectory()) return;
                                  folders.addIfNotAlreadyThere (fc.getResult().getFullPathName());
                                  save();
                                  scan();
                              });
    }

private:
    struct Entry { juce::int64 size = 0, time = 0; bool bad = false; };

    void save()
    {
        juce::XmlElement xml ("plugins");
        xml.setAttribute ("scanVersion", scanVersion);
        if (auto known = list.createXml()) xml.addChildElement (known.release());
        for (auto& f : folders) xml.createNewChildElement ("folder")->setAttribute ("path", f);
        for (auto& [path, e] : cache)
        {
            auto* x = xml.createNewChildElement ("file");
            x->setAttribute ("path", path);
            x->setAttribute ("size", juce::String (e.size));
            x->setAttribute ("time", juce::String (e.time));
            x->setAttribute ("bad", e.bad ? 1 : 0);
        }
        appFile ("").createDirectory();
        xml.writeTo (appFile ("plugins.xml"));
        dirty = false;
        lastSave = juce::Time::getMillisecondCounter();
    }

    // message thread: takes what the scan has finished, and closes the scan when it is over
    void timerCallback() override
    {
        if (scanner == nullptr) { stopTimer(); return; }

        const bool over = scanner->done; // read before taking the results, so none is missed
        std::vector<Scanner::Result> batch;
        {
            const juce::ScopedLock sl (scanner->lock);
            batch.swap (scanner->results);
        }

        for (auto& r : batch)
        {
            const auto types = list.getTypes();
            for (auto& d : types)
                if (d.fileOrIdentifier == r.path) list.removeType (d);
            for (auto& d : r.types) list.addType (d);
            cache[r.path] = { r.size, r.time, r.bad };
            dirty = true;
        }

        progress = scanner->progress;
        if (dirty && juce::Time::getMillisecondCounter() - lastSave > 5000) save();
        if (! over) return;

        const auto types = list.getTypes(); // plug-ins that were deleted from the disk
        for (auto& d : types)
            if (! juce::File (d.fileOrIdentifier).exists()) list.removeType (d);
        for (auto it = cache.begin(); it != cache.end();)
            it = juce::File (it->first).exists() ? std::next (it) : cache.erase (it);

        save();
        scanner.reset();
        progress = 1.0;
        stopTimer();

        if (again != 0)
        {
            const bool force = again == 2;
            again = 0;
            scan (force);
        }
    }

    // background thread: starts up to `workers` child processes at once and polls them
    struct Scanner : juce::Thread
    {
        struct Result
        {
            juce::String path;
            juce::int64 size = 0, time = 0;
            bool bad = true;
            std::vector<juce::PluginDescription> types;
        };

        Scanner (juce::StringArray f, std::map<juce::String, Entry> c) : Thread ("Plugin scan"), extra (std::move (f)),
                                                                        known (std::move (c)) {}

        ~Scanner() override { stopThread (5000); }

        static void stamp (const juce::File& f, juce::int64& size, juce::int64& time)
        {
            size = time = 0;
            if (f.isDirectory()) // a .vst3 bundle: all its files count
                for (auto& c : f.findChildFiles (juce::File::findFiles, true))
                {
                    size += c.getSize();
                    time = juce::jmax (time, c.getLastModificationTime().toMilliseconds());
                }
            else
            {
                size = f.getSize();
                time = f.getLastModificationTime().toMilliseconds();
            }
        }

        void run() override
        {
            struct Job
            {
                juce::String path;
                juce::int64 size = 0, time = 0;
                std::unique_ptr<juce::TemporaryFile> temp;
                juce::ChildProcess child;
                juce::uint32 started = 0;
                bool launched = false;
            };

            juce::VST3PluginFormat vst3;
            juce::FileSearchPath path;
            path.add (juce::File ("C:\\Program Files\\Common Files\\VST3"));
            for (auto& f : extra) path.add (juce::File (f));

            std::vector<std::unique_ptr<Job>> todo, running;
            crash::setThreadRole ("plug-in tarama");
            crash::step (crash::u8 ("Tarama başlıyor: ") + path.toString());
            for (auto& p : vst3.searchPathsForPlugins (path, true, false))
            {
                if (threadShouldExit()) return;
                auto job = std::make_unique<Job>();
                job->path = p;
                stamp (juce::File (p), job->size, job->time);
                const auto it = known.find (p);
                if (it == known.end() || it->second.size != job->size || it->second.time != job->time)
                    todo.push_back (std::move (job)); // new or changed; the rest comes from the cache
            }

            // shells first: they take longest, the rest is scanned alongside
            std::stable_partition (todo.begin(), todo.end(), [] (const std::unique_ptr<Job>& j) { return isShell (j->path); });

            const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
            const size_t workers = (size_t) juce::jlimit (4, 8, juce::SystemStats::getNumCpus());
            const size_t jobs = todo.size();
            this->total = (int) jobs;
            crash::step (crash::u8 ("Tarama: ") + juce::String ((int) jobs) + crash::u8 (" yeni/değişmiş dosya"));
            size_t next = 0, completed = 0;

            while ((next < jobs || ! running.empty()) && ! threadShouldExit())
            {
                while (running.size() < workers && next < jobs)
                {
                    auto j = std::move (todo[next++]);
                    j->temp = std::make_unique<juce::TemporaryFile> (".xml");
                    j->started = juce::Time::getMillisecondCounter();
                    j->launched = j->child.start (juce::StringArray { exe, "--scan", j->path,
                                                                      j->temp->getFile().getFullPathName() }, 0);
                    crash::step (crash::u8 ("Tarama: ") + j->path + (j->launched ? crash::u8 (" …") : crash::u8 (" (tarama işlemi başlatılamadı)")));
                    running.push_back (std::move (j));
                    publishCurrent (running);
                }

                for (size_t i = 0; i < running.size();)
                {
                    auto& j = *running[i];
                    const bool alive = j.launched && j.child.isRunning();
                    const bool late = juce::Time::getMillisecondCounter() - j.started > (isShell (j.path) ? shellTimeoutMs : timeoutMs);
                    if (alive && ! late) { ++i; continue; }
                    if (alive) j.child.kill(); // no answer in 10 s: skip it

                    Result r; // no readable answer (crash, hang) = bad
                    r.path = j.path;
                    r.size = j.size;
                    r.time = j.time;
                    if (auto xml = juce::parseXML (j.temp->getFile()))
                    {
                        r.bad = false;
                        for (auto* e : xml->getChildIterator())
                        {
                            juce::PluginDescription d;
                            if (d.loadFromXml (*e)) r.types.push_back (d);
                        }
                    }

                    crash::step (crash::u8 ("Tarama: ") + r.path + (r.bad ? (alive ? crash::u8 (" → zaman aşımı, atlandı") : crash::u8 (" → çöktü/okunamadı, atlandı"))
                                                                         : " -> " + juce::String ((int) r.types.size()) + " plug-in"));
                    running.erase (running.begin() + (std::ptrdiff_t) i);
                    {
                        const juce::ScopedLock sl (lock);
                        results.push_back (std::move (r));
                    }
                    progress = (double) ++completed / (double) jobs;
                    this->finished = (int) completed;
                    publishCurrent (running);
                }

                wait (20);
            }

            for (auto& j : running) j->child.kill();
            crash::step (crash::u8 ("Tarama bitti"));
            progress = 1.0;
            done = true;
        }

        template <typename Jobs>
        void publishCurrent (const Jobs& running)
        {
            juce::StringArray names;
            for (auto& j : running) names.add (j->path);
            const juce::ScopedLock sl (lock);
            current = names;
        }

        static constexpr juce::uint32 timeoutMs = 60000, shellTimeoutMs = 30 * 60000;

        std::atomic<int> total { 0 }, finished { 0 };
        juce::StringArray current; // files being scanned now (under lock)
        juce::CriticalSection lock;
        std::vector<Result> results; // finished files, taken by the message thread
        std::atomic<double> progress { 0.0 };
        std::atomic<bool> done { false };
        const juce::StringArray extra;
        const std::map<juce::String, Entry> known;
    };

    juce::StringArray folders;
    std::map<juce::String, Entry> cache; // by file path: what the file looked like when it was scanned
    bool dirty = false;
    int again = 0; // a scan was asked for while one ran: 1 = new files, 2 = everything
    juce::uint32 lastSave = 0;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<Scanner> scanner; // last: its thread stops before anything it uses goes away
};

// opens the plug-in chooser under `target`; onPick gets the chosen type, onRemove empties the slot
inline void showPluginPicker (PluginLibrary& lib, juce::Component& target, bool canRemove, bool instruments,
                              PluginPicker::Pick onPick, std::function<void()> onRemove)
{
    PluginPicker::Source src;
    src.types = [&lib] { return lib.list.getTypes(); };
    src.progress = [&lib] { return lib.scanning() ? lib.progress : 1.0; };
    src.rescan = [&lib] { lib.scan (true); };
    src.addFolder = [&lib] { lib.addFolder(); };
    auto picker = std::make_unique<PluginPicker> (std::move (src), canRemove, instruments, std::move (onPick), std::move (onRemove));
    juce::CallOutBox::launchAsynchronously (std::move (picker), target.getScreenBounds(), nullptr);
}

// the title bar above every plug-in's own editor (also the Channel EQ): close, power (bypass), automation mode,
// preset arrows and menu, link. drag the bar to move the window
struct PluginFrame : juce::Component, private juce::Timer
{
    static constexpr int headerH = 34;

    PluginFrame (Insert& i, Doc& d, juce::AudioProcessorEditor* e, Engine* eng, Channel* ch)
        : insert (i), doc (d), editor (e)
    {
        close.onClick = [this] { getTopLevelComponent()->setVisible (false); };
        bypass.setClickingTogglesState (false);
        bypass.onClick = [this]
        {
            auto flip = [p = &insert] { p->bypass = ! p->bypass; };
            flip();
            doc.push (flip, flip);
            refresh();
        };
        prev.onClick = [this] { select (insert.plugin->getCurrentProgram() - 1); };
        next.onClick = [this] { select (insert.plugin->getCurrentProgram() + 1); };
        preset.onClick = [this] { showPresets(); };
        link.setClickingTogglesState (true);
        link.setTooltip (tr ("Link: bir sonraki plug-in bu pencerenin yerinde açılır"));
        bypass.setTooltip ("Bypass");
        close.setTooltip ("Kapat");
        preset.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1b1f25));
        preset.setColour (juce::TextButton::textColourOffId, theme::text);

        for (auto* b : std::initializer_list<juce::Component*> { &close, &bypass, &prev, &preset, &next, &link })
            addAndMakeVisible (b);
        for (auto* b : { &close, &bypass, &prev, &next, &link }) b->setFlat (true);
        if (eng != nullptr && ch != nullptr)
        {
            autoBtn = std::make_unique<AutoButton> (*eng, doc, *ch);
            addAndMakeVisible (*autoBtn);
        }
        addAndMakeVisible (*editor);
        refresh();
        fit();
        startTimerHz (10);
    }

    bool linked() const { return link.getToggleState(); }
    void setLinked (bool on) { link.setToggleState (on, juce::dontSendNotification); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1d2127));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff353b44), 0.0f, 0.0f,
                                                 juce::Colour (0xff262b32), 0.0f, (float) headerH, false));
        g.fillRect (0, 0, getWidth(), headerH);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRect (0, 0, getWidth(), 1);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillRect (0, headerH - 1, getWidth(), 1);
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (12.0f));
        const auto title = getTopLevelComponent()->getName();
        g.drawText (title, titleArea, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (headerH).reduced (6, 5);
        close.setBounds (head.removeFromLeft (24));
        head.removeFromLeft (2);
        bypass.setBounds (head.removeFromLeft (24));
        head.removeFromLeft (6);
        if (autoBtn != nullptr) { autoBtn->setBounds (head.removeFromLeft (62).reduced (0, 2)); head.removeFromLeft (8); }
        link.setBounds (head.removeFromRight (26));
        head.removeFromRight (6);
        auto presets = head.removeFromRight (juce::jmin (230, juce::jmax (120, head.getWidth() / 2)));
        prev.setBounds (presets.removeFromLeft (22));
        next.setBounds (presets.removeFromRight (22));
        preset.setBounds (presets.reduced (2, 1));
        titleArea = head.withTrimmedRight (6);

        if (editor->isResizable()) editor->setBounds (r);
        else editor->setTopLeftPosition ((getWidth() - editor->getWidth()) / 2, headerH);
    }

    void childBoundsChanged (juce::Component* child) override
    {
        if (child == editor.get()) fit(); // plug-ins resize their own editors
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = e.y < headerH;
        if (dragging) dragger.startDraggingComponent (getTopLevelComponent(), e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging) dragger.dragComponent (getTopLevelComponent(), e, nullptr);
    }

private:
    void fit()
    {
        const auto area = getLocalArea (editor.get(), editor->getLocalBounds());
        setSize (juce::jmax (420, area.getWidth()), area.getHeight() + headerH);
    }

    void refresh() // bypass and programs can also change outside this window
    {
        auto& p = *insert.plugin;
        const bool usable = ! insert.crashed || insert.sandbox != nullptr; // never call into a plug-in that crashed here
        const bool many = usable && p.getNumPrograms() > 1;
        bypass.setToggleState (! insert.bypass, juce::dontSendNotification); // lit = processing
        for (auto* b : std::initializer_list<juce::Component*> { &prev, &preset, &next })
            b->setEnabled (many);
        preset.setButtonText (many ? p.getProgramName (p.getCurrentProgram()) : juce::String (tr ("Elle")));
    }

    void select (int program)
    {
        const int count = insert.plugin->getNumPrograms();
        if (count <= 0) return;
        insert.plugin->setCurrentProgram ((program + count) % count);
        insert.edited = true;
        refresh();
    }

    void showPresets()
    {
        juce::PopupMenu menu;
        for (int i = 0; i < insert.plugin->getNumPrograms(); ++i)
            menu.addItem (i + 1, insert.plugin->getProgramName (i), true, i == insert.plugin->getCurrentProgram());
        juce::Component::SafePointer<PluginFrame> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (preset),
                            [safe] (int id) { if (safe != nullptr && id > 0) safe->select (id - 1); });
    }

    void timerCallback() override { refresh(); }

    Insert& insert;
    Doc& doc;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    IconButton close { "Kapat", icons::cross() }, bypass { "Bypass", icons::power(), juce::Colour (0xff5aa8ff) },
        prev { tr ("Önceki preset"), icons::chevron (false) }, next { "Sonraki preset", icons::chevron (true) },
        link { "Link", icons::link(), juce::Colour (0xff5aa8ff) };
    juce::TextButton preset;
    std::unique_ptr<AutoButton> autoBtn; // only when the insert belongs to a channel
    juce::Rectangle<int> titleArea;
    juce::ComponentDragger dragger;
    bool dragging = false;
};

struct PluginWindow : juce::DocumentWindow
{
    PluginWindow (Insert& insert, Doc& doc, Engine* engine, Channel* channel)
        : DocumentWindow (insert.plugin->getName(), juce::Colour (0xff1d2127), 0)
    {
        setTitleBarHeight (0); // PluginFrame draws the header
        auto& p = *insert.plugin;
        juce::AudioProcessorEditor* editor = nullptr;
        juce::String error;
        juce::String pName;
        bool hasEditor = false;
        crash::guarded (tr ("Plug-in adı ve editörü denetleniyor: ") + p.getName(),
                        [&] { pName = p.getName(); hasEditor = p.hasEditor(); }, &error);
        crash::step (tr ("Plug-in penceresi açılıyor: ") + pName + (insert.sandbox != nullptr ? " [korumali]" : ""));
        if (hasEditor && ! crash::guarded (tr ("Plug-in editörü oluşturuluyor: ") + pName,
                                           [&] { editor = p.createEditorIfNeeded(); }, &error))
        {
            editor = nullptr; // whatever it made is left alone; the plug-in is switched off to be safe
            insert.crashed = true;
            insert.bypass = true;
            toast (pName + tr (": arayüz açılırken çöktü, plug-in kapatıldı. Ayrıntı: crash.log"), Toasts::error);
        }
        if (editor == nullptr) editor = new juce::GenericAudioProcessorEditor (p);
        setResizable (editor->isResizable(), false);
        setContentOwned (new PluginFrame (insert, doc, editor, engine, channel), true);
        centreWithSize (getWidth(), getHeight());
        crash::step (crash::u8 ("Plug-in penceresi hazır: ") + p.getName());
    }

    PluginFrame& frame() { return *static_cast<PluginFrame*> (getContentComponent()); }
    void closeButtonPressed() override { setVisible (false); }
};

// shows the plug-in's window (made on first use). engine + channel: the window gets that channel's automation button.
// onTop: stays above other windows (used from the Reverse Reverb window, which must not cover it)
inline void openPluginWindow (Insert& insert, Doc& doc, const juce::String& channel, Engine* engine = nullptr,
                              Channel* owner = nullptr, bool onTop = false)
{
    jassert (juce::MessageManager::existsAndIsCurrentThread());
    if (insert.plugin == nullptr) return;
    // a plug-in that crashed inside this program is not touched again (its editor would run its broken code); a
    // sandboxed one only lost its process and shows a plain panel
    if (insert.crashed && insert.sandbox == nullptr && insert.window == nullptr)
    {
        toast (insert.plugin->getName() + tr (": plug-in çöktüğü için penceresi açılmadı. Ayrıntı: crash.log"), Toasts::warning);
        return;
    }
    if (insert.window == nullptr) insert.window = std::make_unique<PluginWindow> (insert, doc, engine, owner);
    auto* window = static_cast<PluginWindow*> (insert.window.get());
    window->setName (channel + " - " + insert.plugin->getName());
    window->setAlwaysOnTop (onTop);

    for (int i = juce::TopLevelWindow::getNumTopLevelWindows(); --i >= 0;)
        if (auto* other = dynamic_cast<PluginWindow*> (juce::TopLevelWindow::getTopLevelWindow (i));
            other != nullptr && other != window && other->isVisible() && other->frame().linked())
        {
            window->setTopLeftPosition (other->getPosition());
            window->frame().setLinked (true);
            other->setVisible (false);
        }

    // showing the window is when a VST3 attaches its own view to it (IPlugView::attached): plug-in code that can crash.
    // in this process it runs inside the guard; a crash there switches the plug-in off and leaves its window alone
    if (insert.sandbox == nullptr && insert.plugin->getPluginDescription().pluginFormatName != BUILTIN_FORMAT)
    {
        juce::String error;
        if (! crash::guarded (tr ("Plug-in editörü ekrana bağlanıyor: ") + insert.plugin->getName(), [window] { window->setVisible (true); }, &error))
        {
            insert.crashed = true;
            insert.bypass = true;
            (void) insert.window.release(); // its teardown would run the broken code again
            toast (insert.plugin->getName() + tr (": arayüz açılırken çöktü, plug-in kapatıldı. Ayrıntı: crash.log"), Toasts::error);
            return;
        }
    }
    else window->setVisible (true);
    if (auto* peer = window->getPeer()) backdrop::roundCorners (peer->getNativeHandle()); // Windows 11: rounded, dark frame
    window->toFront (true);
}

// click empty slot or the arrow: plug-in list. double-click: editor. drag: reorder. dot: bypass.
// a chosen plug-in loads in the background; the slot says so meanwhile
class SlotView : public juce::Component
{
public:
    std::function<void()> onChange; // a plug-in came or went: the strip may need another empty slot

    SlotView (Engine& e, PluginLibrary& l, Channel& c, int i, Doc& d)
        : engine (e), library (l), channel (c), index (i), doc (d) { setRepaintsOnMouseActivity (true); }

    int getIndex() const { return index; }
    Insert* slot() const { return slotAt (channel.inserts, index); }

    // what the slot shows, as a number (checked 30 times a second for every slot: no strings); repaint when it changes
    juce::int64 stateKey() const
    {
        if (loading) return 1;
        auto* in = slot();
        if (in == nullptr) return 0;
        return (juce::int64) reinterpret_cast<juce::pointer_sized_int> (in) * 32 + (in->bypass ? 4 : 0) + (in->crashed ? 2 : 0)
               + (channel.fxBypass ? 8 : 0) + (engine.bypassAll ? 16 : 0) + 3;
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (! dropHint) return;
        g.setColour (theme::amber);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 3.0f, 1.6f);
    }

    // what the slot shows; repaint only when this changes
    juce::String state() const
    {
        if (loading) return "L" + pending;
        auto* in = slot();
        return in == nullptr ? juce::String() : (in->bypass ? "B" : "A") + in->plugin->getName();
    }

    void paint (juce::Graphics& g) override
    {
        auto* in = slot();
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const float corner = 3.0f;

        if (in == nullptr && ! loading) // empty: a dark groove
        {
            g.setColour (isMouseOver() ? juce::Colour (0xff2a3038) : juce::Colour (0xff15181c));
            g.fillRoundedRectangle (r, corner);
            g.setColour (juce::Colour (0xff0a0c0e));
            g.drawRoundedRectangle (r, corner, 1.0f);
            if (isMouseOver())
            {
                g.setColour (theme::dim);
                g.setFont (Fonts::regular (10.0f));
                g.drawText ("+", getLocalBounds(), juce::Justification::centred);
            }
            return;
        }

        const bool on = in != nullptr && ! in->bypass && ! channel.fxBypass && ! engine.bypassAll; // the channel's or the global bypass
        const auto base = (loading ? juce::Colour (0xff3a4250) : on ? juce::Colour (0xff2b6cc4) : juce::Colour (0xff474d56))
                              .brighter (isMouseOver() ? 0.12f : 0.0f);
        g.setGradientFill (juce::ColourGradient (base.brighter (0.18f), 0.0f, r.getY(), base.darker (0.2f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (base.darker (0.75f));
        g.drawRoundedRectangle (r, corner, 1.0f);

        auto text = getLocalBounds();
        const auto power = text.removeFromLeft (13).toFloat().withSizeKeepingCentre (7.0f, 7.0f);
        g.setColour (juce::Colours::white.withAlpha (on ? 0.95f : 0.45f));
        if (! loading) drawPower (g, power, on);
        g.drawText (tr ("▾"), text.removeFromRight (11), juce::Justification::centred);

        g.setFont (Fonts::regular (10.0f));
        g.setColour (juce::Colours::white.withAlpha (on || loading ? 0.95f : 0.6f));
        g.drawText (loading ? pending + tr ("…") : in->plugin->getName(), text,
                    juce::Justification::centred, true);
    }

    // the power symbol used for bypass everywhere: an open ring with a bar
    static void drawPower (juce::Graphics& g, juce::Rectangle<float> a, bool on, float thickness = 1.2f)
    {
        const auto c = a.getCentre();
        const float rad = a.getWidth() * 0.5f;
        juce::Path ring;
        ring.addCentredArc (c.x, c.y, rad, rad, 0.0f, 0.65f, juce::MathConstants<float>::twoPi - 0.65f, true);
        g.strokePath (ring, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.drawLine (c.x, c.y - rad - 0.5f, c.x, c.y + 0.5f, thickness);
        juce::ignoreUnused (on);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (slot() == nullptr || loading || e.getDistanceFromDragStart() <= 5) return;
        // drag onto any slot of any strip: move there (Alt: a copy, with the same settings)
        setMouseCursor (e.mods.isAltDown() ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor);
        auto* over = slotUnder (e.getScreenPosition());
        if (over != dropTarget.getComponent())
        {
            if (auto* old = dropTarget.getComponent()) { old->dropHint = false; old->repaint(); }
            dropTarget = over != this ? over : nullptr;
            if (auto* t = dropTarget.getComponent()) { t->dropHint = true; t->repaint(); }
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        auto* in = slot();

        if (e.getDistanceFromDragStart() > 5)
        {
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (auto* old = dropTarget.getComponent()) { old->dropHint = false; old->repaint(); }
            dropTarget = nullptr;
            auto* target = slotUnder (e.getScreenPosition());
            if (in != nullptr && ! loading && target != nullptr && target != this && ! target->loading)
            {
                if (e.mods.isAltDown()) copyTo (*target);
                else if (&target->channel == &channel) moveTo (target->index);
                else moveAcross (*target);
            }
            if (auto* parent = getParentComponent()) parent->repaint();
            return;
        }
        else if (loading)
            return;
        else if (in == nullptr || e.mods.isPopupMenu() || e.x >= getWidth() - 12)
            showMenu();
        else if (e.x < 14)
        {
            auto flip = [c = &channel, i = index] { if (auto* x = slotAt (c->inserts, i)) x->bypass = ! x->bypass; };
            flip();
            doc.push (flip, flip);
            repaint();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        auto* in = slot();
        if (loading || in == nullptr || in->leaving || e.x < 14 || e.x >= getWidth() - 12) return;
        openPluginWindow (*in, doc, channel.name, &engine, &channel);
    }

private:
    void showMenu()
    {
        juce::Component::SafePointer<SlotView> safe (this);
        showPluginPicker (library, *this, slot() != nullptr, false,
                          [safe] (const juce::PluginDescription& d) { if (safe != nullptr) safe->insert (d); },
                          [safe]
                          {
                              if (safe == nullptr) return;
                              safe->doc.replaceInsert (safe->engine, safe->channel, safe->index, nullptr);
                              safe->repaint();
                              if (safe->onChange) safe->onChange();
                          });
    }

    // the slot under a point of the screen, in any strip of any window
    static SlotView* slotUnder (juce::Point<int> screen)
    {
        auto* c = juce::Desktop::getInstance().findComponentAt (screen);
        while (c != nullptr && dynamic_cast<SlotView*> (c) == nullptr) c = c->getParentComponent();
        return dynamic_cast<SlotView*> (c);
    }

    // to another channel: the two slots swap (an empty one just takes the plug-in). one undo step
    void moveAcross (SlotView& t)
    {
        auto* e = &engine;
        auto* a = &channel;
        auto* b = &t.channel;
        const int i = index, j = t.index;
        e->swapAcross (*a, i, *b, j);
        auto again = [e, a, b, i, j] { if (e->owns (a) && e->owns (b)) e->swapAcross (*a, i, *b, j); };
        doc.push (again, again);
        crash::step (crash::u8 ("Insert taşındı: ") + a->name + " -> " + b->name);
        // the strips line up their slot rows on their next tick (not here: that could delete this very slot view)
        repaint();
        t.repaint();
    }

    // Alt-drag: a new instance of the same plug-in with the same settings in the target slot (loaded like any other)
    void copyTo (SlotView& t)
    {
        auto* in = slot();
        if (in == nullptr || in->plugin == nullptr) return;
        if (in->crashed && in->sandbox == nullptr) { toast (tr ("Çökmüş plug-in kopyalanamaz"), Toasts::warning); return; }
        juce::MemoryBlock state;
        auto& p = *in->plugin;
        if (in->sandbox != nullptr) p.getStateInformation (state);
        else crash::guarded (tr ("Plug-in ayarları kopyalanıyor: ") + p.getName(), [&] { p.getStateInformation (state); });
        const auto desc = p.getPluginDescription();
        const bool bypassed = in->bypass;

        t.loading = true;
        t.pending = desc.name;
        t.repaint();
        juce::Component::SafePointer<SlotView> safe (&t);
        auto* eng = &engine;
        auto* ch = &t.channel;
        auto* dc = &doc;
        const int at = t.index;
        engine.loadInsertAsync (library.format, desc, [safe, eng, ch, dc, at, state, bypassed, name = desc.name] (std::unique_ptr<Insert> made,
                                                                                                               const juce::String& error)
        {
            if (made != nullptr && eng->owns (ch))
            {
                auto& plugin = *made->plugin;
                if (state.getSize() > 0)
                {
                    if (made->sandbox != nullptr) plugin.setStateInformation (state.getData(), (int) state.getSize());
                    else crash::guarded (tr ("Kopyanın ayarları yükleniyor: ") + name,
                                         [&] { plugin.setStateInformation (state.getData(), (int) state.getSize()); });
                }
                made->bypass = bypassed;
                dc->replaceInsert (*eng, *ch, at, std::move (made));
            }
            else if (made == nullptr)
                toast (name + tr (" yüklenemedi: ") + error, Toasts::error);
            if (safe != nullptr)
            {
                safe->loading = false;
                safe->repaint();
                if (safe->onChange) safe->onChange();
            }
        });
    }

    void moveTo (int to)
    {
        if (to == index) return;
        engine.moveInsert (channel, index, to);
        doc.push ([e = &engine, c = &channel, from = index, to] { e->moveInsert (*c, to, from); },
                  [e = &engine, c = &channel, from = index, to] { e->moveInsert (*c, from, to); });
        if (onChange) onChange();
    }

    void insert (const juce::PluginDescription& d)
    {
        loading = true;
        pending = d.name;
        repaint();
        juce::Component::SafePointer<SlotView> safe (this);
        auto* eng = &engine;
        auto* ch = &channel;
        auto* dc = &doc;
        const int at = index;
        engine.loadInsertAsync (library.format, d, [safe, eng, ch, dc, at, name = d.name] (std::unique_ptr<Insert> made,
                                                                                           const juce::String& error)
        {
            if (made != nullptr && eng->owns (ch)) dc->replaceInsert (*eng, *ch, at, std::move (made));
            else if (made == nullptr)
                toast (name + tr (" yüklenemedi: ") + error, Toasts::error);
            if (safe != nullptr)
            {
                safe->loading = false;
                safe->repaint();
                if (safe->onChange) safe->onChange();
            }
        });
    }

    Engine& engine;
    PluginLibrary& library;
    Channel& channel;
    const int index;
    Doc& doc;
    bool loading = false, dropHint = false;
    juce::String pending;
    juce::Component::SafePointer<SlotView> dropTarget; // the slot under a drag, outlined
};
