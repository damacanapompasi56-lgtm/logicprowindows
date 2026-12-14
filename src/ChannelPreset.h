#pragma once
#include "Inserts.h"

// channel presets: a channel's whole insert chain (plug-ins with their settings, the Channel EQ), its sends and its
// fader / pan, saved under a name ("Tunç Vokal") in the user's folder, independent of any project. loading one onto
// a channel replaces its chain and settings in a single undo step. sends are matched to buses by name; a bus that
// does not exist in the project is created
namespace preset
{
    inline juce::File folder()
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                   .getChildFile (APP_NAME).getChildFile ("Kanal Presetleri");
    }

    inline juce::Array<juce::File> list()
    {
        auto files = folder().findChildFiles (juce::File::findFiles, false, "*.mdpreset");
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
                   { return a.getFileName().compareNatural (b.getFileName()) < 0; });
        return files;
    }

    inline juce::var describe (Channel& c)
    {
        using juce::var;
        auto* o = new juce::DynamicObject();
        var root (o);
        o->setProperty ("format", "MixDeskChannelPreset");
        o->setProperty ("version", 1);
        o->setProperty ("gain", (double) c.gain.load());
        o->setProperty ("pan", (double) c.pan.load());
        o->setProperty ("mono", c.mono.load());
        o->setProperty ("invert", c.invert.load());

        juce::Array<var> inserts, sends;
        for (auto& slot : c.inserts)
        {
            if (slot == nullptr || slot->plugin == nullptr) { inserts.add (var()); continue; }
            juce::MemoryBlock state;
            slot->plugin->getStateInformation (state);
            auto* io = new juce::DynamicObject();
            io->setProperty ("desc", slot->plugin->getPluginDescription().createXml()->toString());
            io->setProperty ("state", state.toBase64Encoding());
            io->setProperty ("bypass", slot->bypass.load());
            inserts.add (var (io));
        }
        for (auto& sp : c.sends)
        {
            auto* so = new juce::DynamicObject();
            so->setProperty ("bus", sp->target != nullptr ? sp->target->name : juce::String());
            so->setProperty ("busKind", sp->target != nullptr ? (int) sp->target->kind : (int) ChannelKind::aux);
            so->setProperty ("gain", (double) sp->gain.load());
            so->setProperty ("pre", sp->pre.load());
            sends.add (var (so));
        }
        o->setProperty ("inserts", inserts);
        o->setProperty ("sends", sends);
        return root;
    }

    inline bool save (Channel& c, const juce::String& name)
    {
        folder().createDirectory();
        const auto file = folder().getChildFile (juce::File::createLegalFileName (name) + ".mdpreset");
        return file.replaceWithText (juce::JSON::toString (describe (c)));
    }

    inline int a_size (const juce::var& v) { return v.getArray() != nullptr ? v.getArray()->size() : 0; }

    // replaces the channel's chain and settings with the preset; returns problems (empty = all loaded)
    inline juce::String apply (Engine& e, Doc& doc, juce::AudioPluginFormat& format, Channel& c, const juce::File& file)
    {
        const auto v = juce::JSON::parse (file);
        if (v.getProperty ("format", juce::var()).toString() != "MixDeskChannelPreset")
            return tr ("Preset okunamadı: ") + file.getFileName();

        juce::StringArray problems;
        Doc::Group group (doc);

        // inserts: every slot of the preset; slots the channel has beyond it are emptied
        const auto list = v.getProperty ("inserts", juce::var());
        const int count = list.getArray() != nullptr ? list.getArray()->size() : 0;
        for (int i = 0; i < juce::jmax (count, (int) c.inserts.size()); ++i)
        {
            std::unique_ptr<Insert> made;
            if (i < count)
            {
                const auto& iv = list.getArray()->getReference (i);
                if (iv.isObject())
                {
                    juce::PluginDescription d;
                    auto xml = juce::parseXML (iv.getProperty ("desc", juce::var()).toString());
                    if (xml != nullptr && d.loadFromXml (*xml))
                    {
                        juce::MemoryBlock state;
                        state.fromBase64Encoding (iv.getProperty ("state", juce::var()).toString());
                        juce::String error;
                        made = e.makeInsert (format, d, error, state.getSize() > 0 ? &state : nullptr);
                        if (made == nullptr) problems.add (d.name + ": " + error);
                        else made->bypass = (bool) iv.getProperty ("bypass", false);
                    }
                }
            }
            if (made != nullptr || slotAt (c.inserts, i) != nullptr)
                doc.replaceInsert (e, c, i, std::move (made));
        }

        // fader, pan and the rest of the strip
        const float g0 = c.gain, p0 = c.pan, g1 = (float) (double) v.getProperty ("gain", 1.0),
                    p1 = (float) (double) v.getProperty ("pan", 0.0);
        const bool m0 = c.mono, i0 = c.invert, m1 = v.getProperty ("mono", false), i1 = v.getProperty ("invert", false);
        auto set = [ch = &c] (float g, float p, bool m, bool inv) { ch->gain = g; ch->pan = p; ch->mono = m; ch->invert = inv; };
        set (g1, p1, m1, i1);
        doc.push ([set, g0, p0, m0, i0] { set (g0, p0, m0, i0); }, [set, g1, p1, m1, i1] { set (g1, p1, m1, i1); });

        // sends: to the bus with the same name; made when there is none
        const auto sends = v.getProperty ("sends", juce::var());
        if (auto* a = sends.getArray())
            for (int i = 0; i < a->size(); ++i)
            {
                const auto& sv = a->getReference (i);
                const auto busName = sv.getProperty ("bus", juce::var()).toString();
                Channel* target = nullptr;
                if (busName.isNotEmpty())
                {
                    for (auto* b : e.targetsFor (c))
                        if (b->name == busName) target = b;
                    if (target == nullptr && ! c.isBus)
                    {
                        const auto kind = (ChannelKind) juce::jlimit (2, 3, (int) sv.getProperty ("busKind", 2));
                        target = &e.add (kind);
                        target->name = busName;
                    }
                }
                auto& s = e.ensureSend (c, i);
                const float before = s.gain, after = (float) (double) sv.getProperty ("gain", 0.25);
                const bool preBefore = s.pre, preAfter = sv.getProperty ("pre", false);
                doc.route (e, s.target, target);
                s.gain = after;
                s.pre = preAfter;
                doc.push ([sp = &s, before, preBefore] { sp->gain = before; sp->pre = preBefore; },
                          [sp = &s, after, preAfter] { sp->gain = after; sp->pre = preAfter; });
            }
        for (int i = a_size (sends); i < (int) c.sends.size(); ++i) // the channel's extra sends go
            doc.route (e, c.sends[(size_t) i]->target, nullptr);

        return problems.joinIntoString ("\n");
    }

    // asks for a name and saves; done() after a successful save
    inline void askSave (Channel& c, juce::Component* near, std::function<void()> done = {})
    {
        auto* w = new juce::AlertWindow (tr ("Kanal Preset Kaydet"), tr ("Preset adı (ör. \"Tunç Vokal\"):"),
                                         juce::MessageBoxIconType::NoIcon, near);
        w->addTextEditor ("name", c.name, tr ("Ad"));
        w->addButton (tr ("Kaydet"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (tr ("Vazgeç"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, ch = &c, done] (int r)
        {
            if (r != 1) return;
            const auto name = w->getTextEditorContents ("name").trim();
            if (name.isEmpty()) return;
            if (! save (*ch, name))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Preset"),
                                                        tr ("Kaydedilemedi: ") + folder().getFullPathName());
            else if (done) done();
        }), true);
    }

    // the saved presets as menu items; picking one loads it onto the channel
    inline void addLoadItems (juce::PopupMenu& menu, Engine& e, Doc& doc, juce::AudioPluginFormat& format, Channel& c,
                              std::function<void()> done)
    {
        const auto files = list();
        if (files.isEmpty())
            menu.addItem (tr ("(kayıtlı preset yok)"), false, false, [] {});
        for (auto& f : files)
            menu.addItem (f.getFileNameWithoutExtension(), [&e, &doc, &format, ch = &c, f, done]
            {
                const auto problems = apply (e, doc, format, *ch, f);
                if (problems.isNotEmpty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Preset"), problems);
                if (done) done();
            });
        menu.addSeparator();
        menu.addItem (tr ("Preset klasörünü aç"), [] { folder().createDirectory(); folder().startAsProcess(); });
    }
}
