#pragma once
#include "Doc.h"
#include <map>

inline juce::File appFile (const juce::String& name)
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("MixDesk").getChildFile (name);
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
// files, 4 to 8 at a time, each in its own child process (10 s limit). a file that crashes or hangs is blacklisted
// (cached as bad) until it changes or "Rescan" is pressed. the list stays usable while the scan runs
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

    void load()
    {
        if (const auto xml = juce::parseXML (appFile ("plugins.xml")))
        {
            if (auto* known = xml->getChildByName ("KNOWNPLUGINS"))
                list.recreateFromXml (*known);
            for (auto* e : xml->getChildWithTagNameIterator ("folder"))
                folders.add (e->getStringAttribute ("path"));
            for (auto* e : xml->getChildWithTagNameIterator ("file"))
                cache[e->getStringAttribute ("path")] = { e->getStringAttribute ("size").getLargeIntValue(),
                                                          e->getStringAttribute ("time").getLargeIntValue(),
                                                          e->getBoolAttribute ("bad") };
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

            const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
            const size_t workers = (size_t) juce::jlimit (4, 8, juce::SystemStats::getNumCpus());
            const size_t total = todo.size();
            size_t next = 0, finished = 0;

            while ((next < total || ! running.empty()) && ! threadShouldExit())
            {
                while (running.size() < workers && next < total)
                {
                    auto j = std::move (todo[next++]);
                    j->temp = std::make_unique<juce::TemporaryFile> (".xml");
                    j->started = juce::Time::getMillisecondCounter();
                    j->launched = j->child.start (juce::StringArray { exe, "--scan", j->path,
                                                                      j->temp->getFile().getFullPathName() }, 0);
                    running.push_back (std::move (j));
                }

                for (size_t i = 0; i < running.size();)
                {
                    auto& j = *running[i];
                    const bool alive = j.launched && j.child.isRunning();
                    const bool late = juce::Time::getMillisecondCounter() - j.started > timeoutMs;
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

                    running.erase (running.begin() + (std::ptrdiff_t) i);
                    {
                        const juce::ScopedLock sl (lock);
                        results.push_back (std::move (r));
                    }
                    progress = (double) ++finished / (double) total;
                }

                wait (20);
            }

            for (auto& j : running) j->child.kill();
            progress = 1.0;
            done = true;
        }

        static constexpr juce::uint32 timeoutMs = 10000;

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

// Logic-style dark header (close, link, bypass, preset arrows) above the plug-in's own editor
struct PluginFrame : juce::Component, private juce::Timer
{
    static constexpr int headerH = 56;

    PluginFrame (Insert& i, Doc& d, juce::AudioProcessorEditor* e) : insert (i), doc (d), editor (e)
    {
        close.onClick = [this] { getTopLevelComponent()->setVisible (false); };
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
        link.setTooltip ("Link: the next plug-in opens in this window's place");
        bypass.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffe8a020));
        link.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff2f78d6));

        for (auto* b : { &close, &bypass, &prev, &preset, &next, &link })
            addAndMakeVisible (b);
        addAndMakeVisible (*editor);
        refresh();
        fit();
        startTimerHz (10);
    }

    bool linked() const { return link.getToggleState(); }
    void setLinked (bool on) { link.setToggleState (on, juce::dontSendNotification); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff262626));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3a3a), 0.0f, 0.0f,
                                                 juce::Colour (0xff2c2c2c), 0.0f, (float) headerH, false));
        g.fillRect (0, 0, getWidth(), headerH);
        g.setColour (juce::Colour (0xff141414));
        g.fillRect (0, headerH - 1, getWidth(), 1);
        g.setColour (juce::Colour (0xffd2d2d2));
        g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        g.drawText (getTopLevelComponent()->getName(), 56, 0, getWidth() - 112, 24, juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto head = r.removeFromTop (headerH);
        auto top = head.removeFromTop (24);
        close.setBounds (top.removeFromLeft (30).reduced (4, 3));
        link.setBounds (top.removeFromRight (48).reduced (3));

        auto bar = head.reduced (6, 5);
        bypass.setBounds (bar.removeFromLeft (60));
        bar.removeFromLeft (8);
        auto presets = bar.withSizeKeepingCentre (juce::jmin (240, bar.getWidth()), bar.getHeight());
        prev.setBounds (presets.removeFromLeft (24));
        next.setBounds (presets.removeFromRight (24));
        preset.setBounds (presets.reduced (2, 0));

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
        setSize (juce::jmax (340, area.getWidth()), area.getHeight() + headerH);
    }

    void refresh() // bypass and programs can also change outside this window
    {
        auto& p = *insert.plugin;
        const bool many = p.getNumPrograms() > 1;
        bypass.setToggleState (insert.bypass, juce::dontSendNotification);
        for (auto* b : { &prev, &preset, &next })
            b->setEnabled (many);
        preset.setButtonText (many ? p.getProgramName (p.getCurrentProgram()) : juce::String ("Manual"));
    }

    void select (int program)
    {
        const int count = insert.plugin->getNumPrograms();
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
    juce::TextButton close { "X" }, bypass { "Bypass" }, prev { "<" }, preset, next { ">" }, link { "Link" };
    juce::ComponentDragger dragger;
    bool dragging = false;
};

struct PluginWindow : juce::DocumentWindow
{
    PluginWindow (Insert& insert, Doc& doc)
        : DocumentWindow (insert.plugin->getName(), juce::Colour (0xff262626), 0)
    {
        setTitleBarHeight (0); // PluginFrame draws the header
        auto& p = *insert.plugin;
        auto* editor = p.hasEditor() ? p.createEditorIfNeeded() : nullptr;
        if (editor == nullptr) editor = new juce::GenericAudioProcessorEditor (p);
        setResizable (editor->isResizable(), false);
        setContentOwned (new PluginFrame (insert, doc, editor), true);
        centreWithSize (getWidth(), getHeight());
    }

    PluginFrame& frame() { return *static_cast<PluginFrame*> (getContentComponent()); }
    void closeButtonPressed() override { setVisible (false); }
};

inline void openPluginWindow (Insert& insert, Doc& doc, const juce::String& channel)
{
    if (insert.window == nullptr) insert.window = std::make_unique<PluginWindow> (insert, doc);
    auto* window = static_cast<PluginWindow*> (insert.window.get());
    window->setName (channel + " - " + insert.plugin->getName());

    for (int i = juce::TopLevelWindow::getNumTopLevelWindows(); --i >= 0;)
        if (auto* other = dynamic_cast<PluginWindow*> (juce::TopLevelWindow::getTopLevelWindow (i));
            other != nullptr && other != window && other->isVisible() && other->frame().linked())
        {
            window->setTopLeftPosition (other->getPosition());
            window->frame().setLinked (true);
            other->setVisible (false);
        }

    window->setVisible (true);
    window->toFront (true);
}

// click empty slot or the arrow: menu. double-click: editor. drag: reorder. dot: bypass.
class SlotView : public juce::Component
{
public:
    SlotView (Engine& e, PluginLibrary& l, Channel& c, int i, Doc& d)
        : engine (e), library (l), channel (c), index (i), doc (d) { setRepaintsOnMouseActivity (true); }

    void paint (juce::Graphics& g) override
    {
        auto& slot = channel.inserts[index];
        const auto r = getLocalBounds().toFloat();

        if (slot == nullptr) // empty: a thin dark bar
        {
            g.setColour (isMouseOver() ? theme::panel.brighter (0.15f) : juce::Colour (0xff141920));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (juce::Colour (0xff0d1014));
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
            return;
        }

        const bool on = ! slot->bypass;
        const auto base = (on ? theme::signal : theme::slot).brighter (isMouseOver() ? 0.15f : 0.0f);
        g.setGradientFill (juce::ColourGradient (base.brighter (0.2f), 0.0f, r.getY(),
                                                 base.darker (0.25f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (base.darker (0.7f));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        auto text = getLocalBounds();
        const auto dot = text.removeFromLeft (12).toFloat().withSizeKeepingCentre (5.0f, 5.0f);
        g.setColour (juce::Colours::white.withAlpha (on ? 0.95f : 0.5f));
        if (on) g.fillEllipse (dot);
        else    g.drawEllipse (dot, 1.0f);
        g.drawText (juce::String::fromUTF8 ("\xe2\x96\xbe"), text.removeFromRight (12), juce::Justification::centred);

        g.setFont (juce::Font (juce::FontOptions (9.5f)));
        g.drawText (slot->plugin->getName(), text, juce::Justification::centred, true);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        auto& slot = channel.inserts[index];

        if (e.getDistanceFromDragStart() > 5)
        {
            auto* parent = getParentComponent();
            auto* target = dynamic_cast<SlotView*> (parent->getComponentAt (e.getEventRelativeTo (parent).getPosition()));
            if (slot != nullptr && target != nullptr && &target->channel == &channel)
                moveTo (target->index);
            parent->repaint();
        }
        else if (slot == nullptr || e.mods.isPopupMenu() || e.x >= getWidth() - 14)
            showMenu();
        else if (e.x < 14)
        {
            auto flip = [c = &channel, i = index] { if (auto& s = c->inserts[i]) s->bypass = ! s->bypass; };
            flip();
            doc.push (flip, flip);
            repaint();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        auto& slot = channel.inserts[index];
        if (slot == nullptr || e.x < 14 || e.x >= getWidth() - 14) return;
        openPluginWindow (*slot, doc, channel.name);
    }

private:
    void showMenu()
    {
        juce::PopupMenu menu;
        if (channel.inserts[index] != nullptr)
        {
            menu.addItem ("No Plug-in", [this] { doc.replaceInsert (engine, channel, index, nullptr); repaint(); });
            menu.addSeparator();
        }

        menu.addItem ("Channel EQ", [this] { insert (ChannelEq::describe()); });
        menu.addSeparator();

        std::map<juce::String, juce::PopupMenu> makers;
        for (const auto& d : library.list.getTypes())
            if (! d.isInstrument)
                makers[d.manufacturerName].addItem (d.name, [this, d] { insert (d); });
        for (auto& [maker, sub] : makers)
            menu.addSubMenu (maker, sub);

        menu.addSeparator();
        menu.addItem ("Add VST3 folder...", [this] { library.addFolder(); });
        menu.addItem ("Rescan", [this] { library.scan (true); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
    }

    void moveTo (int to)
    {
        if (to == index) return;
        engine.moveInsert (channel, index, to);
        doc.push ([e = &engine, c = &channel, from = index, to] { e->moveInsert (*c, to, from); },
                  [e = &engine, c = &channel, from = index, to] { e->moveInsert (*c, from, to); });
    }

    void insert (const juce::PluginDescription& d)
    {
        juce::String error;
        if (auto made = engine.makeInsert (library.format, d, error))
            doc.replaceInsert (engine, channel, index, std::move (made));
        else
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, d.name, error);
        repaint();
    }

    Engine& engine;
    PluginLibrary& library;
    Channel& channel;
    const int index;
    Doc& doc;
};
