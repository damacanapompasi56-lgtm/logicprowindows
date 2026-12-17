#pragma once
#include "Inserts.h"

// every keyboard command of the main window, with its default key. the person can change them in
// Settings > Keyboard Shortcuts; they are kept in shortcuts.xml next to the other settings
enum Cmd
{
    cmdNew = 1, cmdOpen, cmdSave, cmdSaveAs, cmdBounce, cmdQuit, cmdUndo, cmdRedo, cmdImport, cmdPlay, cmdRecord,
    cmdToggleMixer, cmdToggleTracks, cmdToolSelect, cmdToolCut, cmdTap, cmdMetronome, cmdSettings, cmdHome,
    cmdSplit, cmdJoin, cmdMuteRegion, cmdLoopRegion, cmdDelete, cmdSelectAll, cmdCopy, cmdPaste, cmdDuplicate,
    cmdStartPage, cmdAbout, cmdRepeat, cmdMarker, cmdCycle, cmdMelodyne,
    numCmds
};

class Shortcuts
{
public:
    struct Entry { int id; const char* name; juce::KeyPress key; };

    // which modifier turns the pointer into the Cut tool while held (0 none, 1 Ctrl, 2 Alt, 3 Shift)
    int tempCutModifier = 1;

    Shortcuts() { load(); }

    static std::vector<Entry> defaults()
    {
        using K = juce::KeyPress;
        constexpr int cmd = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier;
        return {
            { cmdNew, "Yeni proje", K ('n', cmd, 0) }, { cmdOpen, u8"Proje aç", K ('o', cmd, 0) },
            { cmdSave, "Kaydet", K ('s', cmd, 0) }, { cmdSaveAs, u8"Farklı kaydet", K ('s', cmd | shift, 0) },
            { cmdImport, u8"Ses içe aktar", K ('i', cmd, 0) }, { cmdBounce, "Export", K ('e', cmd, 0) },
            { cmdUndo, "Geri al", K ('z', cmd, 0) }, { cmdRedo, "Yinele", K ('y', cmd, 0) },
            { cmdPlay, u8"Çal / Durdur", K (' ', 0, 0) }, { cmdRecord, "Kaydet (record)", K ('r', 0, 0) },
            { cmdHome, u8"Başa dön", K (K::homeKey, 0, 0) },
            { cmdToggleMixer, u8"Mixer'ı göster / gizle", K ('x', 0, 0) },
            { cmdToggleTracks, u8"Tracks'i göster / gizle", K ('x', shift, 0) },
            { cmdToolSelect, u8"Seçim aracı", K ('v', 0, 0) }, { cmdToolCut, u8"Kesme aracı", K ('c', 0, 0) },
            { cmdTap, "Tap Tempo", K ('t', 0, 0) }, { cmdMetronome, "Metronom", K ('k', 0, 0) },
            { cmdSettings, "Ayarlar", K (',', cmd, 0) },
            { cmdSplit, u8"Böl (playhead)", K ('s', 0, 0) }, { cmdJoin, u8"Birleştir", K ('j', 0, 0) },
            { cmdMuteRegion, "Region sessiz", K ('m', 0, 0) }, { cmdLoopRegion, "Region loop", K ('l', 0, 0) },
            { cmdRepeat, "Region tekrarla", K ('r', cmd, 0) }, { cmdMarker, "Marker ekle", K ('m', cmd | shift, 0) },
            { cmdCycle, u8"Cycle aç / kapat", K ('c', shift, 0) },
            { cmdMelodyne, u8"Melodyne ile düzenle", K ('m', cmd, 0) },
            { cmdDelete, "Sil", K (K::deleteKey, 0, 0) }, { cmdSelectAll, u8"Tümünü seç", K ('a', cmd, 0) },
            { cmdCopy, "Kopyala", K ('c', cmd, 0) }, { cmdPaste, u8"Yapıştır", K ('v', cmd, 0) },
            { cmdDuplicate, u8"Çoğalt", K ('d', cmd, 0) } };
    }

    const std::vector<Entry>& all() const { return entries; }

    juce::KeyPress keyFor (int id) const
    {
        for (auto& e : entries)
            if (e.id == id) return e.key;
        return {};
    }

    juce::String keyText (int id) const
    {
        const auto k = keyFor (id);
        return k.isValid() ? k.getTextDescriptionWithIcons() : juce::String();
    }

    // the command for a key press, or 0. Backspace also deletes
    int commandFor (const juce::KeyPress& k) const
    {
        for (auto& e : entries)
            if (e.key.isValid() && e.key == k) return e.id;
        if (k == juce::KeyPress (juce::KeyPress::backspaceKey)) return cmdDelete;
        if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)) return cmdRedo;
        return 0;
    }

    void set (int id, const juce::KeyPress& k)
    {
        for (auto& e : entries) // one key, one command
            if (e.key == k && e.id != id) e.key = {};
        for (auto& e : entries)
            if (e.id == id) e.key = k;
        save();
    }

    void reset()
    {
        entries = defaults();
        tempCutModifier = 1;
        save();
    }

    bool tempCutHeld (const juce::ModifierKeys& m) const
    {
        return (tempCutModifier == 1 && m.isCommandDown()) || (tempCutModifier == 2 && m.isAltDown())
            || (tempCutModifier == 3 && m.isShiftDown());
    }

    void save() const
    {
        juce::XmlElement xml ("shortcuts");
        xml.setAttribute ("tempCut", tempCutModifier);
        for (auto& e : entries)
        {
            auto* x = xml.createNewChildElement ("key");
            x->setAttribute ("id", e.id);
            x->setAttribute ("key", e.key.isValid() ? e.key.getTextDescription() : juce::String());
        }
        appFile ("").createDirectory();
        xml.writeTo (appFile ("shortcuts.xml"));
    }

private:
    void load()
    {
        entries = defaults();
        if (auto xml = juce::parseXML (appFile ("shortcuts.xml")))
        {
            tempCutModifier = juce::jlimit (0, 3, xml->getIntAttribute ("tempCut", 1));
            for (auto* x : xml->getChildWithTagNameIterator ("key"))
                for (auto& e : entries)
                    if (e.id == x->getIntAttribute ("id"))
                    {
                        const auto text = x->getStringAttribute ("key");
                        e.key = text.isEmpty() ? juce::KeyPress() : juce::KeyPress::createFromDescription (text);
                    }
        }
    }

    std::vector<Entry> entries;
};
