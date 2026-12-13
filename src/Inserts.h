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

class PluginLibrary
{
public:
    juce::VST3PluginFormat format;
    juce::KnownPluginList list;

    void load()
    {
        const auto xml = juce::parseXML (appFile ("plugins.xml"));
        if (xml == nullptr) { scan(); return; } // first run only

        if (auto* known = xml->getChildByName ("KNOWNPLUGINS"))
            list.recreateFromXml (*known);
        for (auto* e : xml->getChildWithTagNameIterator ("folder"))
            folders.add (e->getStringAttribute ("path"));
    }

    void scan()
    {
        if (scanner != nullptr && scanner->isThreadRunning()) return;
        scanner = std::make_unique<Scanner> (*this);
        scanner->launchThread();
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
    void save()
    {
        juce::XmlElement xml ("plugins");
        if (auto known = list.createXml()) xml.addChildElement (known.release());
        for (auto& f : folders) xml.createNewChildElement ("folder")->setAttribute ("path", f);
        appFile ("").createDirectory();
        xml.writeTo (appFile ("plugins.xml"));
    }

    struct Scanner : juce::ThreadWithProgressWindow
    {
        Scanner (PluginLibrary& l) : ThreadWithProgressWindow ("Scanning VST3", true, true), owner (l),
                                     extra (l.folders) {}

        ~Scanner() override { stopThread (5000); }

        void run() override
        {
            juce::FileSearchPath path;
            path.add (juce::File ("C:\\Program Files\\Common Files\\VST3"));
            for (auto& f : extra) path.add (juce::File (f));

            const auto files = owner.format.searchPathsForPlugins (path, true, false);
            const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();

            for (int i = 0; i < files.size() && ! threadShouldExit(); ++i)
            {
                setProgress (i / (double) files.size());
                setStatusMessage (files[i]);

                juce::TemporaryFile temp (".xml");
                juce::ChildProcess child;
                if (! child.start (juce::StringArray { exe, "--scan", files[i], temp.getFile().getFullPathName() }, 0))
                    continue;

                for (int ms = 0; ms < 60000 && child.isRunning() && ! threadShouldExit(); ms += 50) wait (50);
                if (child.isRunning()) { child.kill(); continue; }

                if (auto xml = juce::parseXML (temp.getFile()))
                    for (auto* e : xml->getChildIterator())
                    {
                        juce::PluginDescription d;
                        if (d.loadFromXml (*e)) found.add (d);
                    }
            }
        }

        void threadComplete (bool cancelled) override
        {
            if (cancelled) return;
            owner.list.clear();
            for (auto& d : found) owner.list.addType (d);
            owner.save();
        }

        PluginLibrary& owner;
        const juce::StringArray extra;
        juce::Array<juce::PluginDescription> found;
    };

    juce::StringArray folders;
    std::unique_ptr<Scanner> scanner;
    std::unique_ptr<juce::FileChooser> chooser;
};

struct PluginWindow : juce::DocumentWindow
{
    PluginWindow (juce::AudioPluginInstance& p)
        : DocumentWindow (p.getName(), juce::Colours::black, closeButton)
    {
        setUsingNativeTitleBar (true);
        auto* editor = p.hasEditor() ? p.createEditorIfNeeded() : nullptr;
        if (editor == nullptr) editor = new juce::GenericAudioProcessorEditor (p);
        setResizable (editor->isResizable(), false);
        setContentOwned (editor, true);
        centreWithSize (getWidth(), getHeight());
    }

    void closeButtonPressed() override { setVisible (false); }
};

// click empty slot or the arrow: menu. double-click: editor. drag: reorder. dot: bypass.
class SlotView : public juce::Component
{
public:
    SlotView (Engine& e, PluginLibrary& l, Channel& c, int i, Doc& d)
        : engine (e), library (l), channel (c), index (i), doc (d) {}

    void paint (juce::Graphics& g) override
    {
        auto& slot = channel.inserts[index];
        const bool on = slot != nullptr && ! slot->bypass;
        g.setColour (findColour (juce::TextButton::buttonColourId).brighter (on ? 0.25f : 0.0f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.setColour (findColour (juce::Label::textColourId).withAlpha (on ? 1.0f : 0.45f));

        if (slot == nullptr)
        {
            g.drawText ("+", getLocalBounds(), juce::Justification::centred);
            return;
        }

        auto r = getLocalBounds();
        const auto dot = r.removeFromLeft (14).toFloat().withSizeKeepingCentre (7.0f, 7.0f);
        if (on) g.fillEllipse (dot);
        else    g.drawEllipse (dot, 1.0f);
        g.drawText (juce::String::fromUTF8 ("\xe2\x96\xbe"), r.removeFromRight (14), juce::Justification::centred);
        g.drawText (slot->plugin->getName(), r, juce::Justification::centredLeft);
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
        if (slot->window == nullptr) slot->window = std::make_unique<PluginWindow> (*slot->plugin);
        slot->window->setVisible (true);
        slot->window->toFront (true);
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

        std::map<juce::String, juce::PopupMenu> makers;
        for (const auto& d : library.list.getTypes())
            if (! d.isInstrument)
                makers[d.manufacturerName].addItem (d.name, [this, d] { insert (d); });
        for (auto& [maker, sub] : makers)
            menu.addSubMenu (maker, sub);

        menu.addSeparator();
        menu.addItem ("Add VST3 folder...", [this] { library.addFolder(); });
        menu.addItem ("Rescan", [this] { library.scan(); });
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
