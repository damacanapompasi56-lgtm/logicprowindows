#pragma once
#include "Inserts.h"

// the Event FX window of one region: two separate chains, "Strip'ten Önce" (only the region's sound, before the channel's
// inserts) and "Strip'ten Sonra" (the channel's signal while the region plays). each has its own power switch and as
// many plug-ins as you like: the empty slot at the bottom adds one. in a slot: click = plug-in list, double-click = its
// window, power dot = bypass, drag = reorder within the chain
class EventFxPanel : public juce::Component, private juce::Timer
{
public:
    EventFxPanel (Engine& e, PluginLibrary& l, Doc& d, EventRuntime& r) : engine (e), library (l), doc (d), run (r)
    {
        for (int k = 0; k < 2; ++k)
        {
            auto& p = power[k];
            p.setClickingTogglesState (false);
            p.onClick = [this, k]
            {
                engine.fxSetOff (run, k, ! run.chain[k].off);
                doc.touch();
                sync();
            };
            p.setTooltip (tr ("Zinciri aç / kapat"));
            addAndMakeVisible (p);
        }
        sync();
        startTimerHz (8);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        for (int k = 0; k < 2; ++k)
        {
            const auto h = heads[k];
            g.setGradientFill (juce::ColourGradient (theme::panel.brighter (0.05f), 0.0f, (float) h.getY(), theme::panel.darker (0.05f), 0.0f,
                                                     (float) h.getBottom(), false));
            g.fillRoundedRectangle (h.toFloat(), 5.0f);
            g.setColour (run.chain[k].off ? theme::dim : theme::text);
            g.setFont (Fonts::semibold (12.5f));
            g.drawText (k == 0 ? tr ("Strip'ten Önce") : tr ("Strip'ten Sonra"), h.withTrimmedLeft (40), juce::Justification::centredLeft);
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (10.5f));
            g.drawText (k == 0 ? tr ("yalnız bu region'ın sesi") : tr ("region çalarken kanalın sinyali"),
                        h.withTrimmedRight (10), juce::Justification::centredRight);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        for (int k = 0; k < 2; ++k)
        {
            heads[k] = r.removeFromTop (30);
            power[k].setBounds (heads[k].withWidth (34).reduced (6, 4));
            r.removeFromTop (6);
            for (auto* s : slots[k]) s->setBounds (r.removeFromTop (slotH).reduced (8, 1));
            r.removeFromTop (14);
        }
    }

    int wantedHeight() const
    {
        int h = 20;
        for (int k = 0; k < 2; ++k) h += 30 + 6 + slots[k].size() * slotH + 14;
        return h;
    }

private:
    static constexpr int slotH = 26;

    struct Slot : juce::Component
    {
        Slot (EventFxPanel& p, int c, int i) : panel (p), k (c), index (i) { setRepaintsOnMouseActivity (true); }

        Insert* insert() const { return slotAt (panel.run.chain[k].slots, index); }
        bool failed() const
        {
            auto& f = panel.run.chain[k].failed;
            return index < (int) f.size() && f[(size_t) index] != 0;
        }

        void paint (juce::Graphics& g) override
        {
            auto* in = insert();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (in == nullptr && ! failed())
            {
                g.setColour (isMouseOver() ? juce::Colour (0xff2a3038) : juce::Colour (0xff15181c));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (theme::dim);
                g.setFont (Fonts::regular (12.0f));
                g.drawText (tr ("+  plug-in ekle"), getLocalBounds(), juce::Justification::centred);
                return;
            }

            const bool on = in != nullptr && ! in->bypass && ! panel.run.chain[k].off;
            const auto base = (on ? juce::Colour (0xff2b6cc4) : juce::Colour (0xff474d56)).brighter (isMouseOver() ? 0.1f : 0.0f);
            g.setGradientFill (juce::ColourGradient (base.brighter (0.15f), 0.0f, r.getY(), base.darker (0.2f), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (base.darker (0.7f));
            g.drawRoundedRectangle (r, 4.0f, 1.0f);

            auto t = getLocalBounds();
            g.setColour (juce::Colours::white.withAlpha (on ? 0.95f : 0.5f));
            g.fillPath (fitIcon (icons::power(), t.removeFromLeft (26).toFloat().withSizeKeepingCentre (12.0f, 12.0f)));
            g.drawText (tr ("▾"), t.removeFromRight (20), juce::Justification::centred);
            g.setFont (Fonts::regular (12.5f));
            const auto& setup = *panel.run.setup;
            g.drawText (in != nullptr ? in->plugin->getName()
                                      : (index < (int) setup.chain[k].size() ? setup.chain[k][(size_t) index].desc.name : juce::String())
                                            + tr (" (yok)"),
                        t, juce::Justification::centredLeft, true);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            auto* in = insert();
            if (e.getDistanceFromDragStart() > 5)
            {
                auto* target = dynamic_cast<Slot*> (panel.getComponentAt (e.getEventRelativeTo (&panel).getPosition()));
                if (in != nullptr && target != nullptr && target != this && target->k == k)
                {
                    panel.engine.fxMove (panel.run, k, index, target->index);
                    panel.doc.touch();
                    panel.sync();
                }
            }
            else if ((in == nullptr && ! failed()) || e.mods.isPopupMenu() || e.x >= getWidth() - 20)
                panel.showMenu (k, index, *this);
            else if (e.x < 26 && in != nullptr)
            {
                in->bypass = ! in->bypass;
                panel.doc.touch();
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.x >= 26 && e.x < getWidth() - 20) panel.open (k, index);
        }

        EventFxPanel& panel;
        const int k, index;
    };

    // one Slot per plug-in of each chain plus one empty
    void sync()
    {
        for (int k = 0; k < 2; ++k)
        {
            const int want = slotsUsed (run.chain[k].slots) + 1;
            int failedUsed = 0;
            for (int i = 0; i < (int) run.chain[k].failed.size(); ++i) if (run.chain[k].failed[(size_t) i] != 0) failedUsed = i + 1;
            const int n = juce::jmax (want, failedUsed + 1);
            while (slots[k].size() > n) slots[k].removeLast();
            while (slots[k].size() < n) addAndMakeVisible (slots[k].add (new Slot (*this, k, slots[k].size())));
            power[k].setToggleState (! run.chain[k].off, juce::dontSendNotification);
        }
        const int h = wantedHeight();
        if (getHeight() != h) setSize (juce::jmax (getWidth(), 360), h);
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
            if (w->getContentComponent() == this) w->setSize (getWidth(), h + w->getTitleBarHeight());
        resized();
        repaint();
    }

    void open (int k, int i)
    {
        if (auto* in = slotAt (run.chain[k].slots, i)) openPluginWindow (*in, doc, "Event FX");
    }

    void showMenu (int k, int i, juce::Component& target)
    {
        juce::Component::SafePointer<EventFxPanel> safe (this);
        const bool has = slotAt (run.chain[k].slots, i) != nullptr
                      || (i < (int) run.chain[k].failed.size() && run.chain[k].failed[(size_t) i] != 0);
        showPluginPicker (library, target, has, false,
                          [safe, k, i] (const juce::PluginDescription& d) { if (safe != nullptr) safe->insert (k, i, d); },
                          [safe, k, i]
                          {
                              if (safe == nullptr) return;
                              safe->engine.fxExchange (safe->run, k, i, nullptr);
                              safe->doc.touch();
                              safe->sync();
                          });
    }

    void insert (int k, int i, const juce::PluginDescription& d)
    {
        juce::Component::SafePointer<EventFxPanel> safe (this);
        engine.loadInsertAsync (library.format, d, [safe, k, i, name = d.name] (std::unique_ptr<Insert> made, const juce::String& error)
        {
            if (safe == nullptr) return;
            if (made == nullptr)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, name, error);
                return;
            }
            safe->engine.fxExchange (safe->run, k, i, std::move (made));
            safe->doc.touch();
            safe->sync();
            safe->open (k, i);
        });
    }

    void timerCallback() override // bypass can also change in a plug-in window
    {
        for (int k = 0; k < 2; ++k)
            if (power[k].getToggleState() == run.chain[k].off.load()) { sync(); break; }
        for (auto& list : slots) for (auto* s : list) s->repaint();
    }

    Engine& engine;
    PluginLibrary& library;
    Doc& doc;
    EventRuntime& run; // owns the window this panel is in
    IconButton power[2] { { "Bypass", icons::power(), juce::Colour (0xff5aa8ff) }, { "Bypass", icons::power(), juce::Colour (0xff5aa8ff) } };
    juce::OwnedArray<Slot> slots[2];
    juce::Rectangle<int> heads[2];
};

struct EventFxWindow : juce::DocumentWindow
{
    explicit EventFxWindow (EventFxPanel* panel) : DocumentWindow ("Event FX", theme::bg, closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (panel, true);
        centreWithSize (juce::jmax (360, getWidth()), getHeight());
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
