#pragma once
#include "Inserts.h"

// the Event FX window of one region: Pre-/Post-Strip switch and the slots.
// click empty slot or the arrow: menu. double-click: plug-in window. drag: reorder. dot: bypass
class EventFxPanel : public juce::Component, private juce::Timer
{
public:
    EventFxPanel (Engine& e, PluginLibrary& l, Doc& d, EventRuntime& r) : engine (e), library (l), doc (d), run (r)
    {
        pre.onClick = [this] { route (false); };
        post.onClick = [this] { route (true); };
        for (auto* b : { &pre, &post })
        {
            b->setColour (juce::TextButton::buttonOnColourId, theme::accent);
            addAndMakeVisible (b);
        }
        pre.setConnectedEdges (juce::Button::ConnectedOnRight);
        post.setConnectedEdges (juce::Button::ConnectedOnLeft);

        for (int i = 0; i < EventRuntime::numSlots; ++i)
            addAndMakeVisible (slots.add (new Slot (*this, i)));

        sync();
        setSize (260, 40 + EventRuntime::numSlots * 24);
        startTimerHz (10);
    }

    void paint (juce::Graphics& g) override { g.fillAll (theme::bg); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto top = r.removeFromTop (24);
        pre.setBounds (top.removeFromLeft (top.getWidth() / 2));
        post.setBounds (top);
        r.removeFromTop (6);
        for (auto* s : slots) s->setBounds (r.removeFromTop (24).reduced (0, 2));
    }

private:
    struct Slot : juce::Component
    {
        Slot (EventFxPanel& p, int i) : panel (p), index (i) {}

        void paint (juce::Graphics& g) override
        {
            auto& insert = panel.run.slots[index];
            const bool failed = panel.run.failed[index];
            const bool on = insert != nullptr && ! insert->bypass;

            g.setColour (on ? theme::signal : theme::slot);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
            if (insert == nullptr && ! failed) return;

            auto r = getLocalBounds();
            const auto dot = r.removeFromLeft (20).toFloat().withSizeKeepingCentre (6.0f, 6.0f);
            g.setColour (theme::text);
            if (on) g.fillEllipse (dot);
            else    g.drawEllipse (dot, 1.0f);
            g.drawText (juce::String::fromUTF8 ("\xe2\x96\xbe"), r.removeFromRight (18), juce::Justification::centred);
            g.setFont (juce::Font (juce::FontOptions (12.0f)));
            g.drawText (insert != nullptr ? insert->plugin->getName()
                                          : panel.run.setup->slots[index].desc.name + " (missing)",
                        r, juce::Justification::centred, true);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            auto& insert = panel.run.slots[index];

            if (e.getDistanceFromDragStart() > 5)
            {
                auto* target = dynamic_cast<Slot*> (panel.getComponentAt (e.getEventRelativeTo (&panel).getPosition()));
                if (insert != nullptr && target != nullptr && target != this)
                {
                    panel.engine.fxMove (panel.run, index, target->index);
                    panel.doc.touch();
                    panel.repaint();
                }
            }
            else if (insert == nullptr || e.mods.isPopupMenu() || e.x >= getWidth() - 18)
                panel.showMenu (index, *this);
            else if (e.x < 20)
            {
                insert->bypass = ! insert->bypass;
                panel.doc.touch();
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.x >= 20 && e.x < getWidth() - 18) panel.open (index);
        }

        EventFxPanel& panel;
        const int index;
    };

    void route (bool toPost)
    {
        if (run.post != toPost)
        {
            engine.fxRoute (run, toPost);
            doc.touch();
        }
        sync();
    }

    void sync()
    {
        pre.setToggleState (! run.post, juce::dontSendNotification);
        post.setToggleState (run.post, juce::dontSendNotification);
    }

    void open (int i)
    {
        if (auto& insert = run.slots[i]) openPluginWindow (*insert, doc, "Event FX");
    }

    void showMenu (int i, juce::Component& target)
    {
        juce::Component::SafePointer<EventFxPanel> safe (this);
        juce::PopupMenu menu;
        if (run.slots[i] != nullptr || run.failed[i])
        {
            menu.addItem ("No Plug-in", [safe, i]
            {
                if (safe == nullptr) return;
                safe->engine.fxExchange (safe->run, i, nullptr);
                safe->doc.touch();
                safe->repaint();
            });
            menu.addSeparator();
        }

        std::map<juce::String, juce::PopupMenu> makers;
        for (const auto& d : library.list.getTypes())
            if (! d.isInstrument)
                makers[d.manufacturerName].addItem (d.name, [safe, i, d] { if (safe != nullptr) safe->insert (i, d); });
        for (auto& [maker, sub] : makers)
            menu.addSubMenu (maker, sub);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void insert (int i, const juce::PluginDescription& d)
    {
        juce::String error;
        auto made = engine.makeInsert (library.format, d, error);
        if (made == nullptr)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, d.name, error);
            return;
        }
        engine.fxExchange (run, i, std::move (made));
        doc.touch();
        repaint();
        open (i);
    }

    void timerCallback() override // bypass can also change in a plug-in window
    {
        sync();
        repaint();
    }

    Engine& engine;
    PluginLibrary& library;
    Doc& doc;
    EventRuntime& run; // owns the window this panel is in
    juce::TextButton pre { "Pre-Strip" }, post { "Post-Strip" };
    juce::OwnedArray<Slot> slots;
};

struct EventFxWindow : juce::DocumentWindow
{
    explicit EventFxWindow (EventFxPanel* panel) : DocumentWindow ("Event FX", theme::bg, closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (panel, true);
        centreWithSize (getWidth(), getHeight());
    }

    void closeButtonPressed() override { setVisible (false); }
};

inline void showEventFx (Engine& e, PluginLibrary& l, Doc& d, EventRuntime& r, const juce::String& region)
{
    if (r.window == nullptr) r.window = std::make_unique<EventFxWindow> (new EventFxPanel (e, l, d, r));
    auto* window = static_cast<EventFxWindow*> (r.window.get());
    window->setName ("Event FX - " + region);
    window->setVisible (true);
    window->toFront (true);
}
