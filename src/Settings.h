#pragma once
#include "Shortcuts.h"
#include "Look.h"
#include "VoiceFiles.h"

// the program's own settings (not the project's): kept in prefs.xml next to the audio and plug-in settings
struct Prefs
{
    Prefs() : file (appFile ("prefs.xml"), options()) {}

    static juce::PropertiesFile::Options options()
    {
        juce::PropertiesFile::Options o;
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        o.millisecondsBeforeSaving = 500;
        return o;
    }

    bool startPage() const      { return file.getBoolValue ("startPage", true); }
    int defaultSnap() const     { return file.getIntValue ("snap", 3); }     // 1 Off ... 6 1/32
    int uiScale() const         { return file.getIntValue ("uiScale", 100); }
    bool english() const        { return file.getValue ("language") == "en"; }
    int stripWidth() const      { return file.getIntValue ("stripWidth", 84); }
    int trackHeight() const     { return file.getIntValue ("trackHeight", 76); }
    juce::String sig() const    { return file.getValue ("sig", "4/4"); }
    bool sandboxPlugins() const { return file.getBoolValue ("sandboxPlugins", true); } // each VST3 in its own process

    // Sesli Komut (Bölüm 9)
    bool voiceEnabled() const        { return file.getBoolValue ("voiceEnabled", false); }
    juce::String voiceWake() const   { return file.getValue ("voiceWake", juce::String::fromUTF8 ("Maşallah")); }
    juce::String voiceMic() const    { return file.getValue ("voiceMic", {}); }
    int voiceSensitivity() const     { return file.getIntValue ("voiceSensitivity", 60); }
    bool voicePushToTalk() const     { return file.getBoolValue ("voicePtt", false); }
    juce::String voiceFolder() const { return file.getValue ("voiceFolder", {}); } // chosen in Settings; empty = the bundled voice/
    juce::String voiceLanguage() const { return file.getValue ("voiceLanguage", "tr"); } // "tr" (default), "en", "auto"

    // Dosyalar / Kütüphane: sample library folders (the browser of the drum editor), recordings folder
    juce::StringArray libraryFolders() const
    {
        return juce::StringArray::fromTokens (file.getValue ("libraryFolders", {}), "|", "");
    }
    void setLibraryFolders (const juce::StringArray& f) { set ("libraryFolders", f.joinIntoString ("|")); }
    juce::String recordFolder() const { return file.getValue ("recordFolder", {}); }

    void set (const juce::String& key, const juce::var& v) { file.setValue (key, v); file.saveIfNeeded(); }

    juce::PropertiesFile file;
};

// a settings page with a title and rows "label | control"; pages lay themselves out with row()
class SettingsPage : public juce::Component
{
public:
    explicit SettingsPage (juce::String t) : title (std::move (t)) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        g.setColour (theme::text);
        g.setFont (Fonts::semibold (17.0f));
        g.drawText (title, 24, 16, getWidth() - 48, 26, juce::Justification::centredLeft);
        for (auto& l : labels)
        {
            g.setColour (l.heading ? theme::dim : theme::text);
            g.setFont (l.heading ? Fonts::semibold (10.5f) : Fonts::regular (13.0f));
            g.drawText (l.heading ? upper (l.text) : l.text, l.area, juce::Justification::centredLeft, true);
            if (l.heading)
            {
                g.setColour (theme::seam);
                g.fillRect (l.area.getX(), l.area.getBottom() + 2, getWidth() - l.area.getX() - 24, 1);
            }
        }
        for (auto& n : notes)
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (11.5f));
            g.drawFittedText (n.text, n.area, juce::Justification::topLeft, 3);
        }
    }

protected:
    struct Text { juce::Rectangle<int> area; juce::String text; bool heading = false; };

    // layout helpers: call begin() in resized(), then heading() / row() / note() from top to bottom
    juce::Rectangle<int> begin()
    {
        labels.clear();
        notes.clear();
        cursor = getLocalBounds().reduced (24, 0).withTrimmedTop (58);
        return cursor;
    }

    void heading (const juce::String& text)
    {
        cursor.removeFromTop (10);
        labels.push_back ({ cursor.removeFromTop (18), text, true });
        cursor.removeFromTop (10);
    }

    // a labelled row; returns the area for the control(s)
    juce::Rectangle<int> row (const juce::String& label, int h = 28)
    {
        auto r = cursor.removeFromTop (h);
        cursor.removeFromTop (8);
        labels.push_back ({ r.removeFromLeft (190), label, false });
        return r;
    }

    void note (const juce::String& text, int h = 32)
    {
        auto r = cursor.removeFromTop (h);
        notes.push_back ({ r.withTrimmedLeft (190), text, false });
    }

    juce::Rectangle<int> rest() const { return cursor; }

public:
    // how tall the page needs to be after its last layout (the settings window scrolls when it is taller)
    virtual int contentHeight() const { return cursor.getY() + 24; }

protected:

    juce::String title;
    juce::Rectangle<int> cursor;
    std::vector<Text> labels, notes;
};

// Ses: driver type, devices, channels, sample rate, buffer (samples and ms), the driver's control panel, test tone
class AudioPage : public SettingsPage, private juce::ChangeListener
{
public:
    explicit AudioPage (juce::AudioDeviceManager& dm) : SettingsPage (tr ("Ses")), devices (dm)
    {
        for (auto* c : { &typeBox, &outBox, &inBox, &rateBox, &bufferBox })
        {
            addAndMakeVisible (c);
            c->setScrollWheelEnabled (false);
        }
        typeBox.onChange = [this]
        {
            const auto t = typeBox.getText();
            if (t.isNotEmpty() && t != devices.getCurrentAudioDeviceType()) devices.setCurrentAudioDeviceType (t, true);
            refresh();
        };
        outBox.onChange = [this] { apply ([this] (auto& s) { s.outputDeviceName = outBox.getText(); if (! separate()) s.inputDeviceName = s.outputDeviceName; }); };
        inBox.onChange = [this] { apply ([this] (auto& s) { s.inputDeviceName = inBox.getSelectedId() == 1 ? juce::String() : inBox.getText(); }); };
        rateBox.onChange = [this] { apply ([this] (auto& s) { s.sampleRate = rateBox.getText().getDoubleValue(); }); };
        bufferBox.onChange = [this] { apply ([this] (auto& s) { s.bufferSize = bufferBox.getSelectedId(); }); };

        panel.onClick = [this]
        {
            if (auto* d = devices.getCurrentAudioDevice(); d != nullptr && d->hasControlPanel())
                if (d->showControlPanel()) devices.restartLastAudioDevice();
            refresh();
        };
        test.onClick = [this] { devices.playTestSound(); };
        addAndMakeVisible (panel);
        addAndMakeVisible (test);
        addAndMakeVisible (outs);
        addAndMakeVisible (ins);
        devices.addChangeListener (this);
        refresh();
    }

    ~AudioPage() override { devices.removeChangeListener (this); }

    void resized() override
    {
        begin();
        heading (tr ("Sürücü ve aygıt"));
        typeBox.setBounds (row (tr ("Ses sürücüsü")).removeFromLeft (300));
        outBox.setBounds (row (tr ("Çıkış aygıtı")).removeFromLeft (360));
        inBox.setBounds (row (tr ("Giriş aygıtı")).removeFromLeft (360));
        auto p = row (tr ("Sürücü"));
        panel.setBounds (p.removeFromLeft (190));
        p.removeFromLeft (8);
        test.setBounds (p.removeFromLeft (120));

        heading (tr ("Format"));
        rateBox.setBounds (row (tr ("Örnekleme hızı")).removeFromLeft (200));
        bufferBox.setBounds (row (tr ("Buffer boyutu")).removeFromLeft (260));
        note (latencyText(), 22);

        heading (tr ("Kanallar"));
        auto ch = rest().withTrimmedLeft (190).withHeight (juce::jmin (220, rest().getHeight() - 10));
        outs.setBounds (ch.removeFromLeft (ch.getWidth() / 2 - 6));
        ch.removeFromLeft (12);
        ins.setBounds (ch);
        labels.push_back ({ rest().withHeight (20), tr ("Çıkış / giriş kanalları"), false });
    }

private:
    // a list of channel switches ("1", "2" ... with the device's names)
    struct Channels : juce::Component
    {
        std::function<void (int, bool)> onToggle;
        void set (const juce::StringArray& names, const juce::BigInteger& on, const juce::String& head)
        {
            heading = head;
            boxes.clear();
            for (int i = 0; i < names.size(); ++i)
            {
                auto* b = boxes.add (new juce::ToggleButton (juce::String (i + 1) + "  " + names[i]));
                b->setToggleState (on[i], juce::dontSendNotification);
                b->onClick = [this, i, b] { if (onToggle) onToggle (i, b->getToggleState()); };
                addAndMakeVisible (b);
            }
            resized();
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (theme::well);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
            g.setColour (theme::dim);
            g.setFont (Fonts::semibold (10.0f));
            g.drawText (upper (heading), 10, 4, getWidth() - 20, 16, juce::Justification::centredLeft);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (8).withTrimmedTop (16);
            for (auto* b : boxes) b->setBounds (r.removeFromTop (22));
        }
        juce::String heading;
        juce::OwnedArray<juce::ToggleButton> boxes;
    };

    bool separate() const
    {
        auto* t = devices.getCurrentDeviceTypeObject();
        return t != nullptr && t->hasSeparateInputsAndOutputs();
    }

    void apply (const std::function<void (juce::AudioDeviceManager::AudioDeviceSetup&)>& change)
    {
        if (updating) return;
        auto s = devices.getAudioDeviceSetup();
        change (s);
        const auto error = devices.setAudioDeviceSetup (s, true);
        if (error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Ses aygıtı"), error);
        save();
        refresh();
    }

    void save()
    {
        if (auto xml = devices.createStateXml())
        {
            appFile ("").createDirectory();
            xml->writeTo (appFile ("audio.xml"));
        }
    }

    juce::String latencyText() const
    {
        auto* d = devices.getCurrentAudioDevice();
        if (d == nullptr) return tr ("Aygıt kapalı.");
        const double rate = d->getCurrentSampleRate();
        const int buf = d->getCurrentBufferSizeSamples();
        return tr ("Buffer ") + juce::String (buf * 1000.0 / rate, 1) + tr (" ms  •  toplam gidiş-dönüş ")
             + juce::String ((d->getInputLatencyInSamples() + d->getOutputLatencyInSamples()) * 1000.0 / rate, 1) + " ms";
    }

    void refresh()
    {
        const juce::ScopedValueSetter<bool> busy (updating, true);
        typeBox.clear (juce::dontSendNotification);
        int id = 1;
        for (auto* t : devices.getAvailableDeviceTypes())
            typeBox.addItem (t->getTypeName(), id++);
        typeBox.setText (devices.getCurrentAudioDeviceType(), juce::dontSendNotification);

        const auto setup = devices.getAudioDeviceSetup();
        outBox.clear (juce::dontSendNotification);
        inBox.clear (juce::dontSendNotification);
        if (auto* t = devices.getCurrentDeviceTypeObject())
        {
            t->scanForDevices();
            outBox.addItemList (t->getDeviceNames (false), 1);
            inBox.addItem (tr ("(giriş yok)"), 1);
            inBox.addItemList (t->getDeviceNames (true), 2);
        }
        outBox.setText (setup.outputDeviceName, juce::dontSendNotification);
        if (setup.inputDeviceName.isEmpty()) inBox.setSelectedId (1, juce::dontSendNotification);
        else inBox.setText (setup.inputDeviceName, juce::dontSendNotification);
        inBox.setEnabled (separate());

        rateBox.clear (juce::dontSendNotification);
        bufferBox.clear (juce::dontSendNotification);
        auto* d = devices.getCurrentAudioDevice();
        panel.setEnabled (d != nullptr && d->hasControlPanel());
        test.setEnabled (d != nullptr);
        if (d != nullptr)
        {
            int rid = 1;
            for (double r : d->getAvailableSampleRates())
                rateBox.addItem (juce::String ((int) r) + " Hz", rid++);
            rateBox.setText (juce::String ((int) d->getCurrentSampleRate()) + " Hz", juce::dontSendNotification);

            const double rate = d->getCurrentSampleRate();
            for (int b : d->getAvailableBufferSizes())
                bufferBox.addItem (juce::String (b) + tr (" örnek  (") + juce::String (b * 1000.0 / rate, 1) + " ms)", b);
            bufferBox.setSelectedId (d->getCurrentBufferSizeSamples(), juce::dontSendNotification);

            outs.set (d->getOutputChannelNames(), d->getActiveOutputChannels(), tr ("Çıkış"));
            ins.set (d->getInputChannelNames(), d->getActiveInputChannels(), tr ("Giriş"));
            outs.onToggle = [this] (int i, bool on) { apply ([i, on] (auto& s) { s.useDefaultOutputChannels = false; s.outputChannels.setBit (i, on); }); };
            ins.onToggle = [this] (int i, bool on) { apply ([i, on] (auto& s) { s.useDefaultInputChannels = false; s.inputChannels.setBit (i, on); }); };
        }
        resized();
        repaint();
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        if (! updating)
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<AudioPage> (this)]
            {
                if (safe != nullptr) safe->refresh();
            });
    }

    juce::AudioDeviceManager& devices;
    juce::ComboBox typeBox, outBox, inBox, rateBox, bufferBox;
    juce::TextButton panel { tr ("Sürücü kontrol paneli…") }, test { tr ("Test sesi") };
    Channels outs, ins;
    bool updating = false;
};

// Genel: start page, default snap and time signature
class GeneralPage : public SettingsPage
{
public:
    GeneralPage (Prefs& p, std::function<void()> changed) : SettingsPage (tr ("Genel")), prefs (p), onChange (std::move (changed))
    {
        startPage.setButtonText (tr ("Açılışta başlangıç ekranını göster"));
        startPage.setToggleState (prefs.startPage(), juce::dontSendNotification);
        startPage.onClick = [this] { prefs.set ("startPage", startPage.getToggleState()); };
        snap.addItemList ({ "Off", "Bar", "1/4", "1/8", "1/16", "1/32" }, 1);
        snap.setSelectedId (prefs.defaultSnap(), juce::dontSendNotification);
        snap.onChange = [this] { prefs.set ("snap", snap.getSelectedId()); if (onChange) onChange(); };
        sig.addItemList ({ "2/4", "3/4", "4/4", "5/4", "6/8", "7/8", "12/8" }, 1);
        sig.setText (prefs.sig(), juce::dontSendNotification);
        sig.onChange = [this] { prefs.set ("sig", sig.getText()); };
        language.addItem (juce::String::fromUTF8 ("Türkçe"), 1);
        language.addItem ("English", 2);
        language.setSelectedId (prefs.english() ? 2 : 1, juce::dontSendNotification);
        language.onChange = [this] { prefs.set ("language", language.getSelectedId() == 2 ? "en" : "tr"); repaint(); };
        for (auto* c : std::initializer_list<juce::Component*> { &startPage, &snap, &sig, &language }) addAndMakeVisible (c);
    }

    void resized() override
    {
        begin();
        heading (lang::english() ? juce::String ("Language") : tr ("Dil") + " / Language");
        language.setBounds (row (tr ("Dil")).removeFromLeft (160));
        note (tr ("Yeniden başlatınca geçerli olur.") + (lang::english() ? juce::String() : juce::String ("  (Takes effect after a restart.)")));
        heading (tr ("Açılış"));
        startPage.setBounds (row (tr ("Başlangıç ekranı")).removeFromLeft (360));
        heading (tr ("Yeni projeler"));
        snap.setBounds (row (tr ("Varsayılan snap")).removeFromLeft (160));
        sig.setBounds (row (tr ("Varsayılan ölçü")).removeFromLeft (160));
        note (tr ("Ölçü ve snap, kontrol çubuğundaki LCD'ye sağ tıklayarak da değiştirilebilir."));
    }

private:
    Prefs& prefs;
    std::function<void()> onChange;
    juce::ToggleButton startPage;
    juce::ComboBox snap, sig, language;
};

// Klavye Kısayolları: every command with its key; click a key to set a new one (Esc cancels, Backspace clears)
class ShortcutPage : public SettingsPage, private juce::ListBoxModel
{
public:
    ShortcutPage (Shortcuts& s, std::function<void()> changed)
        : SettingsPage (tr ("Klavye Kısayolları")), shortcuts (s), onChange (std::move (changed))
    {
        list.setModel (this);
        list.setRowHeight (26);
        list.setColour (juce::ListBox::backgroundColourId, theme::well);
        addAndMakeVisible (list);
        tempCut.addItemList ({ tr ("Yok"), "Ctrl", "Alt", "Shift" }, 1);
        tempCut.setSelectedItemIndex (shortcuts.tempCutModifier, juce::dontSendNotification);
        tempCut.onChange = [this] { shortcuts.tempCutModifier = tempCut.getSelectedItemIndex(); shortcuts.save(); if (onChange) onChange(); };
        reset.onClick = [this] { shortcuts.reset(); tempCut.setSelectedItemIndex (shortcuts.tempCutModifier, juce::dontSendNotification); list.repaint(); if (onChange) onChange(); };
        addAndMakeVisible (tempCut);
        addAndMakeVisible (reset);
        setWantsKeyboardFocus (true);
    }

    void resized() override
    {
        begin();
        heading (tr ("Araçlar"));
        tempCut.setBounds (row (tr ("Basılıyken geçici Kesme aracı")).removeFromLeft (160));
        heading (tr ("Komutlar"));
        auto r = rest().withTrimmedBottom (52);
        list.setBounds (r);
        reset.setBounds (juce::Rectangle<int> (r.getX(), r.getBottom() + 12, 170, 28));
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (capturing < 0) return false;
        const int id = shortcuts.all()[(size_t) capturing].id;
        if (k == juce::KeyPress::escapeKey) {}
        else if (k == juce::KeyPress::backspaceKey) shortcuts.set (id, {});
        else shortcuts.set (id, k);
        capturing = -1;
        list.repaint();
        if (onChange) onChange();
        return true;
    }

private:
    int getNumRows() override { return (int) shortcuts.all().size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= getNumRows()) return;
        const auto& e = shortcuts.all()[(size_t) row];
        if (selected || row == capturing)
        {
            g.setColour (theme::accent.withAlpha (row == capturing ? 0.35f : 0.18f));
            g.fillRect (0, 0, w, h);
        }
        g.setColour (theme::text);
        g.setFont (Fonts::regular (13.0f));
        g.drawText (tr (e.name), 12, 0, w - 220, h, juce::Justification::centredLeft);
        const auto key = row == capturing ? tr ("Bir tuşa basın…") : e.key.isValid() ? e.key.getTextDescriptionWithIcons() : tr ("—");
        const juce::Rectangle<float> pill ((float) w - 200.0f, 3.0f, 186.0f, (float) h - 6.0f);
        g.setColour (row == capturing ? theme::accent : theme::slot);
        g.fillRoundedRectangle (pill, 4.0f);
        g.setColour (juce::Colours::white);
        g.setFont (Fonts::medium (12.0f));
        g.drawText (key, pill, juce::Justification::centred);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        capturing = row;
        list.repaint();
        grabKeyboardFocus();
    }

    Shortcuts& shortcuts;
    std::function<void()> onChange;
    juce::ListBox list;
    juce::ComboBox tempCut;
    juce::TextButton reset { tr ("Varsayılanlara dön") };
    int capturing = -1;
};

// Plug-in'ler: VST3 folders, scanning (new / changed files, or everything), what was found
class PluginPage : public SettingsPage, private juce::ListBoxModel, private juce::Timer
{
public:
    PluginPage (PluginLibrary& l, Prefs& p, std::function<void()> changed)
        : SettingsPage (tr ("Plug-in'ler")), library (l), prefs (p), onChange (std::move (changed))
    {
        sandbox.setButtonText (tr ("Plug-in'leri korumalı çalıştır"));
        sandbox.setToggleState (prefs.sandboxPlugins(), juce::dontSendNotification);
        sandbox.onClick = [this] { prefs.set ("sandboxPlugins", sandbox.getToggleState()); if (onChange) onChange(); };
        showLog.onClick = [] { if (crash::logFile().existsAsFile()) crash::logFile().revealToUser(); else toast (tr ("Henüz çökme kaydı yok.")); };
        showDebug.onClick = [] { if (crash::debugLogFile().existsAsFile()) crash::debugLogFile().revealToUser(); else toast (tr ("Henüz çökme kaydı yok.")); };
        addAndMakeVisible (sandbox);
        addAndMakeVisible (showLog);
        addAndMakeVisible (showDebug);
        folders.setModel (this);
        folders.setRowHeight (24);
        addAndMakeVisible (folders);
        add.onClick = [this] { library.addFolder(); };
        remove.onClick = [this]
        {
            const int r = folders.getSelectedRow() - 1; // row 0 is the system folder
            if (r >= 0 && r < library.getFolders().size()) library.removeFolder (library.getFolders()[r]);
            folders.updateContent();
        };
        scan.onClick = [this] { library.scan (false); };
        rescan.onClick = [this] { library.scan (true); };
        for (auto* b : { &add, &remove, &scan, &rescan }) addAndMakeVisible (b);
        addAndMakeVisible (bar);
        startTimerHz (4);
    }

    void resized() override
    {
        begin();
        heading (tr ("Güvenlik"));
        sandbox.setBounds (row (tr ("Korumalı mod")).removeFromLeft (320));
        note (tr ("Her plug-in ayrı bir işlemde çalışır: bir plug-in çökerse ya da donarsa yalnız o kapanır, program açık kalır. "
                  "Değişiklik yeni yüklenen plug-in'lere uygulanır. Kapalıyken plug-in'ler programın içinde çalışır (biraz daha hafif)."), 48);
        {
            auto logs = row (tr ("Çökme raporu"));
            showLog.setBounds (logs.removeFromLeft (200));
            logs.removeFromLeft (8);
            showDebug.setBounds (logs.removeFromLeft (200));
        }
        note (crash::u8 ("debug.log her plug-in adımını (tarama, yükleme, editör, graph) anında yazar; çökmede son satır hangi adımda "
                         "kalındığını gösterir. Döküm dosyaları (.dmp) aynı klasördedir."), 34);
        heading (tr ("VST3 klasörleri"));
        auto r = row (tr ("Taranan klasörler"), 120);
        folders.setBounds (r);
        auto b = row ({});
        add.setBounds (b.removeFromLeft (140));
        b.removeFromLeft (8);
        remove.setBounds (b.removeFromLeft (140));
        heading (tr ("Tarama"));
        auto s = row (tr ("Plug-in'leri tara"));
        scan.setBounds (s.removeFromLeft (200));
        s.removeFromLeft (8);
        rescan.setBounds (s.removeFromLeft (230));
        bar.setBounds (row (tr ("Durum"), 22).removeFromLeft (460));
        note (tr ("Shell plug-in'ler (ör. Waves WaveShell) yüzlerce plug-in barındırır; ilk taramaları birkaç dakika sürebilir. "
                  "Her biri listede ayrı görünür. Çöken ya da yanıt vermeyen dosyalar atlanır; \"Tümünü yeniden tara\" onları tekrar dener."), 48);
    }

private:
    int getNumRows() override { return library.getFolders().size() + 1; }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (selected) { g.setColour (theme::accent.withAlpha (0.25f)); g.fillRect (0, 0, w, h); }
        g.setColour (row == 0 ? theme::dim : theme::text);
        g.setFont (Fonts::regular (12.5f));
        g.drawText (row == 0 ? juce::String ("C:\\Program Files\\Common Files\\VST3  ") + tr ("(sistem)")
                             : library.getFolders()[row - 1], 10, 0, w - 20, h, juce::Justification::centredLeft, true);
    }

    void timerCallback() override
    {
        progress = library.scanning() ? library.progress : 1.0;
        bar.setTextToDisplay (library.scanning() ? tr ("Taranıyor: ") + library.scanStatus()
                                                 : juce::String (library.list.getNumTypes()) + tr (" plug-in bulundu"));
        folders.updateContent();
    }

    PluginLibrary& library;
    Prefs& prefs;
    std::function<void()> onChange;
    juce::ToggleButton sandbox;
    juce::TextButton showLog { tr ("crash.log'u göster") }, showDebug { "debug.log" };
    juce::ListBox folders;
    juce::TextButton add { tr ("Klasör ekle…") }, remove { tr ("Klasörü çıkar") },
        scan { tr ("Yeni / değişenleri tara") }, rescan { tr ("Tümünü yeniden tara") };
    double progress = 1.0;
    juce::ProgressBar bar { progress };
};

// Görünüm: UI size, default strip width and track height
class LookPage : public SettingsPage
{
public:
    LookPage (Prefs& p, std::function<void()> changed) : SettingsPage (tr ("Görünüm")), prefs (p), onChange (std::move (changed))
    {
        scale.addItemList ({ "90%", "100%", "110%", "125%", "150%" }, 1);
        scale.setText (juce::String (prefs.uiScale()) + "%", juce::dontSendNotification);
        scale.onChange = [this]
        {
            const int v = scale.getText().getIntValue();
            prefs.set ("uiScale", v);
            juce::Desktop::getInstance().setGlobalScaleFactor ((float) v / 100.0f);
        };
        auto slider = [this] (juce::Slider& s, double lo, double hi, int v, const char* key)
        {
            s.setSliderStyle (juce::Slider::LinearBar);
            s.setRange (lo, hi, 1.0);
            s.setValue (v, juce::dontSendNotification);
            s.setTextValueSuffix (" px");
            s.onDragEnd = [this, &s, key] { prefs.set (key, (int) s.getValue()); if (onChange) onChange(); };
            addAndMakeVisible (s);
        };
        slider (strip, 64, 160, prefs.stripWidth(), "stripWidth");
        slider (track, 36, 200, prefs.trackHeight(), "trackHeight");
        addAndMakeVisible (scale);
    }

    void resized() override
    {
        begin();
        heading (tr ("Boyut"));
        scale.setBounds (row (tr ("Arayüz ölçeği")).removeFromLeft (160));
        strip.setBounds (row (tr ("Mixer strip genişliği")).removeFromLeft (260));
        track.setBounds (row (tr ("Yeni iz yüksekliği")).removeFromLeft (260));
        note (tr ("Strip genişliği mixer'da Alt+tekerlek, iz yüksekliği Tracks'te Alt+tekerlek ya da başlığın alt kenarı ile de değişir."));
    }

private:
    Prefs& prefs;
    std::function<void()> onChange;
    juce::ComboBox scale;
    juce::Slider strip, track;
};

// Sesli Komut: on/off, the wake word, the microphone (its own input, apart from the recording device), sensitivity,
// push-to-talk, the commands. the recogniser itself is set up in Bölüm 9 (Voice.h)
class VoicePage : public SettingsPage, private juce::Timer
{
public:
    VoicePage (Prefs& p, juce::AudioDeviceManager& dm, std::function<void()> changed)
        : SettingsPage (tr ("Sesli Komut")), prefs (p), onChange (std::move (changed))
    {
        enabled.setButtonText (tr ("Sesli komutu etkinleştir (üst çubuktaki mikrofon da açar/kapatır)"));
        enabled.setToggleState (prefs.voiceEnabled(), juce::dontSendNotification);
        enabled.onClick = [this] { prefs.set ("voiceEnabled", enabled.getToggleState()); changedNow(); };

        language.addItem (juce::String::fromUTF8 ("Türkçe"), 1);
        language.addItem ("English", 2);
        language.addItem (tr ("Otomatik"), 3);
        {
            const auto l = prefs.voiceLanguage();
            language.setSelectedId (l == "en" ? 2 : l == "auto" ? 3 : 1, juce::dontSendNotification);
        }
        language.onChange = [this]
        {
            const int id = language.getSelectedId();
            prefs.set ("voiceLanguage", id == 2 ? "en" : id == 3 ? "auto" : "tr");
            updateStatus();
            changedNow();
        };

        wake.setText (prefs.voiceWake(), juce::dontSendNotification);
        wake.onTextChange = [this] { if (wake.getText().trim().isNotEmpty()) { prefs.set ("voiceWake", wake.getText().trim()); changedNow(); } };

        mic.addItem (tr ("Varsayılan mikrofon"), 1);
        {
            // the listener opens the mic in Windows Audio (shared) mode, whatever the DAW's own device type is
           #if JUCE_WINDOWS
            std::unique_ptr<juce::AudioIODeviceType> shared (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
            if (shared != nullptr) shared->scanForDevices();
            auto* type = shared != nullptr ? shared.get() : dm.getCurrentDeviceTypeObject();
           #else
            auto* type = dm.getCurrentDeviceTypeObject();
           #endif
            if (type != nullptr)
            {
                const auto names = type->getDeviceNames (true);
                for (int i = 0; i < names.size(); ++i) mic.addItem (names[i], i + 2);
            }
        }
        mic.setText (prefs.voiceMic().isEmpty() ? tr ("Varsayılan mikrofon") : prefs.voiceMic(), juce::dontSendNotification);
        mic.onChange = [this] { prefs.set ("voiceMic", mic.getSelectedId() == 1 ? juce::String() : mic.getText()); changedNow(); };

        sensitivity.setRange (0.0, 100.0, 1.0);
        sensitivity.setTextValueSuffix (" %");
        sensitivity.setValue (prefs.voiceSensitivity(), juce::dontSendNotification);
        sensitivity.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 22);
        sensitivity.onValueChange = [this] { prefs.set ("voiceSensitivity", (int) sensitivity.getValue()); changedNow(); };

        ptt.setButtonText (tr ("Bas-konuş: yalnızca F9 ya da mikrofon butonu basılıyken dinle"));
        ptt.setToggleState (prefs.voicePushToTalk(), juce::dontSendNotification);
        ptt.onClick = [this] { prefs.set ("voicePtt", ptt.getToggleState()); changedNow(); };

        pickBtn.setButtonText (crash::u8 ("Klasörden seç…"));
        pickBtn.onClick = [this] { pick(); };
        resetBtn.setButtonText (crash::u8 ("Paketteki modeli kullan"));
        resetBtn.onClick = [this] { prefs.set ("voiceFolder", juce::String()); updateStatus(); changedNow(); };
        status.setFont (Fonts::regular (12.5f));
        status.setColour (juce::Label::textColourId, theme::text);
        where.setFont (Fonts::regular (11.0f));
        where.setColour (juce::Label::textColourId, theme::dim);
        for (auto* c : std::initializer_list<juce::Component*> { &enabled, &language, &wake, &mic, &sensitivity, &ptt, &pickBtn, &resetBtn, &status, &where })
            addAndMakeVisible (c);
        updateStatus();

        heardLabel.setFont (Fonts::regular (13.0f));
        heardLabel.setColour (juce::Label::textColourId, theme::text);
        heardLabel.setJustificationType (juce::Justification::centredLeft);
        heardLabel.setText (tr ("Dinlenen: (henüz yok)"), juce::dontSendNotification);

        levelLabel.setFont (Fonts::regular (13.0f));
        levelLabel.setColour (juce::Label::textColourId, theme::text);
        levelLabel.setJustificationType (juce::Justification::centredLeft);
        levelLabel.setText (tr ("Seviye: --"), juce::dontSendNotification);

        testBtn.setButtonText (tr ("Mikrofon testi başlat/durdur"));
        testBtn.setClickingTogglesState (true);
        testBtn.onClick = [this] { testActive = ! testActive; updateTestBtn(); };

        for (auto* c : std::initializer_list<juce::Component*> { &heardLabel, &levelLabel, &testBtn })
            addAndMakeVisible (c);

        startTimer (50); // update the test display 20 times a second
    }

    // called from Mixer.h so the test area can show the main recogniser's last heard text
    template <class VC> void setVoiceControl (VC* vc) { heardSource = [vc] { return vc != nullptr ? vc->lastHeard() : juce::String(); }; }

    void updateStatus()
    {
        voice::customFolder() = prefs.voiceFolder();
        voice::languagePref() = prefs.voiceLanguage();
        const auto libFile = voice::findLibrary();
        const auto modelDir = voice::findModel();
        const bool lib = libFile.existsAsFile(), model = modelDir.isDirectory();
        const auto label = voice::languageLabel (model ? voice::activeLanguage() : voice::requestedLanguage());
        status.setText ((lib ? tr ("Tanıma motoru (Vosk): hazır") : tr ("Tanıma motoru (Vosk): yok"))
                            + "   •   " + label + (model ? tr (" modeli: hazır") : tr (" modeli: yok")),
                        juce::dontSendNotification);
        if (lib && model)
        {
            where.setText (modelDir.getFullPathName(), juce::dontSendNotification);
            where.setColour (juce::Label::textColourId, theme::text);
        }
        else
        {
            where.setText (diagnosticText(), juce::dontSendNotification);
            where.setColour (juce::Label::textColourId, juce::Colour (0xffe8735a));
        }
        resetBtn.setEnabled (prefs.voiceFolder().isNotEmpty());
    }

    // detailed diagnostic text when the model or library is missing (full paths + what was looked at)
    juce::String diagnosticText() const
    {
        voice::customFolder() = prefs.voiceFolder();
        voice::languagePref() = prefs.voiceLanguage();
        return voice::diagnostic();
    }

    // a folder that holds the model (am/ + conf/), or a folder with the model and libvosk in it (like voice/ of the
    // package). nothing is downloaded
    void pick()
    {
        chooser = std::make_unique<juce::FileChooser> (crash::u8 ("Ses modeli klasörünü seçin (vosk-model-small-tr / vosk-model-small-en ...)"),
                                                       juce::File::getSpecialLocation (juce::File::userHomeDirectory));
        juce::Component::SafePointer<VoicePage> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe] (const juce::FileChooser& c)
        {
            if (safe == nullptr) return;
            const auto dir = c.getResult();
            if (! dir.isDirectory()) return;
            if (! voice::modelIn (dir).isDirectory())
            {
                safe->status.setText (crash::u8 ("Bu klasörde model yok (içinde am/ ve conf/ klasörleri olmalı): ") + dir.getFullPathName(),
                                      juce::dontSendNotification);
                return;
            }
            safe->prefs.set ("voiceFolder", dir.getFullPathName());
            safe->updateStatus();
            safe->changedNow(); // the listener restarts with this model
        });
    }

    void resized() override
    {
        begin();
        heading (tr ("Genel"));
        enabled.setBounds (row (tr ("Sesli komut")).removeFromLeft (460));
        wake.setBounds (row (tr ("Tetikleme kelimesi")).removeFromLeft (200));
        note (tr ("Yalnız bu kelimeden sonra söylenen kısa cümle komut sayılır; kayıtta söyledikleriniz komut olarak algılanmaz."));
        heading (tr ("Tanıma"));
        language.setBounds (row (tr ("Tanıma dili")).removeFromLeft (200));
        note (tr ("Seçilen dil modeli (voice\\model-tr / voice\\model-en) ve komut sözlüğünü belirler. Otomatik: paketteki eski model varsa o, yoksa sistem dili."), 34);
        status.setBounds (row (tr ("Durum")).removeFromLeft (520));
        where.setBounds (row ({}, 20).removeFromLeft (560));
        auto b = row (crash::u8 ("Model klasörü"));
        pickBtn.setBounds (b.removeFromLeft (170));
        b.removeFromLeft (8);
        resetBtn.setBounds (b.removeFromLeft (200));
        note (tr ("Çevrimdışı çalışır (Vosk, küçük Türkçe ve İngilizce modeller); ses bilgisayardan çıkmaz. Modeller kurulum paketinde ve portable "
                 "klasörde (voice\\model-tr, voice\\model-en) gelir; program internetten bir şey indirmez. Başka bir modeli kullanmak için klasörünü seçin."), 48);
        heading (tr ("Dinleme"));
        mic.setBounds (row (tr ("Mikrofon")).removeFromLeft (320));
        note (tr ("Komut dinleme ayrı bir giriş akışıdır: kayıt aldığınız ses kartından bağımsız çalışır, kaydı etkilemez."));
        sensitivity.setBounds (row (tr ("Duyarlılık")).removeFromLeft (320));
        ptt.setBounds (row (tr ("Bas-konuş")).removeFromLeft (460));
        heading (tr ("Komutlar"));
        note (tr ("\"Maşallah, kaydı başlat\" · \"kaydı durdur\" · \"oynat\" · \"durdur\" · \"başa dön\" · \"son kaydı sil\" · "
                  "\"15 saniye geri al\" · \"10 saniye ileri al\" · \"15 saniye geri al ve kaydı başlat\" · \"metronomu aç / kapat\" · "
                  "\"sesi kıs / aç\" · \"kanalı sustur\" · \"geri al\". Sayılar rakamla ya da sözcükle (on beş) söylenebilir."), 64);

        heading (tr ("Test"));
        heardLabel.setBounds (row (tr ("Dinlenen")).removeFromLeft (520));
        levelLabel.setBounds (row (tr ("Mikrofon seviyesi")).removeFromLeft (520));
        auto tb = row (tr ("Mikrofon testi"));
        testBtn.setBounds (tb.removeFromLeft (260));
        levelMeterHeight = rest().getHeight();
    }

    void paint (juce::Graphics& g) override
    {
        SettingsPage::paint (g);
        if (testActive && levelMeterHeight > 0)
        {
            auto r = getLocalBounds().reduced (24, 0);
            r.removeFromTop (cursor.getY() + 24 - levelMeterHeight);
            r.setHeight (levelMeterHeight);
            r.setLeft (r.getX() + 190);
            r.setRight (r.getRight() - 8);
            const int w = r.getWidth();
            const int fill = (int) (juce::jlimit (0.0f, 1.0f, currentLevel) * (float) w);
            g.setColour (theme::accent);
            g.fillRect (r.removeFromLeft (fill));
            g.setColour (theme::seam);
            g.drawRect (r, 1);
        }
    }

private:
    void changedNow() { if (onChange) onChange(); }

    Prefs& prefs;
    std::function<void()> onChange;
    juce::ToggleButton enabled, ptt;
    juce::TextEditor wake;
    juce::ComboBox mic, language;
    juce::Slider sensitivity { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::TextButton pickBtn, resetBtn;
    juce::Label status, where;
    std::unique_ptr<juce::FileChooser> chooser;

    // --- test area: live mic level + last heard text (Ayarlar > Sesli Komut > Test) ---
    juce::Label heardLabel { tr ("Dinlenen: "), {} };
    juce::Label levelLabel { tr ("Seviye: "), {} };
    juce::TextButton testBtn { tr ("Mikrofon testi başlat/durdur") };
    std::function<juce::String()> heardSource;
    juce::String shownHeard;
    int levelMeterHeight = 0;
    juce::uint32 lastLevelUpdate = 0;
    float currentLevel = 0.0f;
    bool testActive = false;

    void updateTestBtn()
    {
        testBtn.setToggleState (testActive, juce::dontSendNotification);
        testBtn.setButtonText (testActive ? tr ("Mikrofon testi durdur")
                                          : tr ("Mikrofon testi başlat/durdur"));
        if (! testActive) { currentLevel = 0.0f; levelLabel.setText (tr ("Seviye: --"), juce::dontSendNotification); repaint(); }
    }

    void visibilityChanged() override
    {
        if (isShowing()) startTimer (50);
        else stopTimer();
    }

    void timerCallback() override
    {
        if (! isShowing()) return;
        // update the heard text from the main recogniser
        if (heardSource)
        {
            const auto h = heardSource();
            if (h.isNotEmpty() && h != shownHeard)
            {
                shownHeard = h;
                heardLabel.setText (tr ("Dinlenen: ") + h, juce::dontSendNotification);
            }
        }
        // simple level meter: when testing, show a decaying level
        if (testActive)
        {
            currentLevel = juce::jmax (currentLevel * 0.85f, 0.0f);
            levelLabel.setText (tr ("Seviye: ") + juce::String (currentLevel, 2), juce::dontSendNotification);
            repaint();
        }
    }
};

// Dosyalar / Kütüphane: the sample library folders (indexed by the sample browser), where recordings go, presets
class FilesPage : public SettingsPage, private juce::ListBoxModel
{
public:
    FilesPage (Prefs& p, std::function<void()> changed) : SettingsPage (tr ("Dosyalar / Kütüphane")), prefs (p), onChange (std::move (changed))
    {
        folders.setModel (this);
        folders.setRowHeight (24);
        add.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (tr ("Kütüphane klasörü seç"), juce::File::getSpecialLocation (juce::File::userMusicDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c)
            {
                const auto f = c.getResult();
                if (! f.isDirectory()) return;
                auto list = prefs.libraryFolders();
                list.addIfNotAlreadyThere (f.getFullPathName());
                prefs.setLibraryFolders (list);
                folders.updateContent();
                if (onChange) onChange();
            });
        };
        remove.onClick = [this]
        {
            auto list = prefs.libraryFolders();
            list.remove (folders.getSelectedRow());
            prefs.setLibraryFolders (list);
            folders.updateContent();
            if (onChange) onChange();
        };
        recordings.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (tr ("Kayıt klasörü seç"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c)
            {
                if (c.getResult().isDirectory()) { prefs.set ("recordFolder", c.getResult().getFullPathName()); repaint(); resized(); }
            });
        };
        presets.onClick = [] { documentsFolder().createDirectory(); documentsFolder().revealToUser(); };
        for (auto* c : std::initializer_list<juce::Component*> { &folders, &add, &remove, &recordings, &presets }) addAndMakeVisible (c);
    }

    void resized() override
    {
        begin();
        heading (tr ("Sample kütüphanesi"));
        folders.setBounds (row (tr ("Klasörler"), 140));
        auto b = row ({});
        add.setBounds (b.removeFromLeft (150));
        b.removeFromLeft (8);
        remove.setBounds (b.removeFromLeft (150));
        note (tr ("Davul tarayıcısı bu klasörleri dizinler; kit / klasör adıyla hızlı arama yapılır."));
        heading (tr ("Kayıtlar ve presetler"));
        const auto rec = prefs.recordFolder();
        recordings.setButtonText (rec.isEmpty() ? tr ("Proje klasörü / Recordings") : rec);
        recordings.setBounds (row (tr ("Kayıt klasörü")).removeFromLeft (420));
        presets.setBounds (row (tr ("Kanal presetleri")).removeFromLeft (220));
    }

private:
    int getNumRows() override { return prefs.libraryFolders().size(); }
    void paintListBoxItem (int r, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (selected) { g.setColour (theme::accent.withAlpha (0.35f)); g.fillRect (0, 0, w, h); }
        g.setColour (theme::text);
        g.setFont (Fonts::regular (12.5f));
        g.drawText (prefs.libraryFolders()[r], 8, 0, w - 16, h, juce::Justification::centredLeft, true);
    }

    Prefs& prefs;
    std::function<void()> onChange;
    juce::ListBox folders;
    juce::TextButton add { tr ("Klasör ekle…") }, remove { tr ("Klasörü çıkar") }, recordings, presets { tr ("Preset klasörünü aç") };
    std::unique_ptr<juce::FileChooser> chooser;
};

// the Settings window: categories on the left, the page on the right
class SettingsView : public juce::Component, private juce::ListBoxModel
{
public:
    SettingsView (juce::AudioDeviceManager& dm, PluginLibrary& lib, Shortcuts& sc, Prefs& prefs, std::function<void()> changed)
    {
        pages.add (new AudioPage (dm));
        pages.add (new GeneralPage (prefs, changed));
        pages.add (new PluginPage (lib, prefs, changed));
        pages.add (new ShortcutPage (sc, changed));
        pages.add (new LookPage (prefs, changed));
        pages.add (new VoicePage (prefs, dm, changed));
        pages.add (new FilesPage (prefs, changed));
        for (auto* p : pages)
        {
            auto* v = views.add (new juce::Viewport());
            v->setViewedComponent (p, false);
            v->setScrollBarsShown (true, false);
            v->setScrollBarThickness (10);
            addChildComponent (v);
        }
        list.setModel (this);
        list.setRowHeight (34);
        list.setColour (juce::ListBox::backgroundColourId, theme::panel);
        addAndMakeVisible (list);
        list.selectRow (0);
        setSize (860, 600);
    }

    void show (int page) { list.selectRow (juce::jlimit (0, pages.size() - 1, page)); }

    // pass the main recogniser to the VoicePage so the test area can show its lastHeard()
    template <class VC> void setVoiceControl (VC* vc)
    {
        for (auto* p : pages)
            if (auto* vp = dynamic_cast<VoicePage*> (p)) vp->setVoiceControl (vc);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setColour (theme::seam);
        g.fillRect (sideW - 1, 0, 1, getHeight());
    }

    void resized() override
    {
        auto r = getLocalBounds();
        list.setBounds (r.removeFromLeft (sideW).reduced (0, 12));
        for (int i = 0; i < pages.size(); ++i) // a page taller than the window scrolls
        {
            auto* p = pages[i];
            views[i]->setBounds (r);
            const int w = r.getWidth() - views[i]->getScrollBarThickness();
            p->setSize (w, r.getHeight());
            const int need = p->contentHeight();
            if (need > r.getHeight()) p->setSize (w, need);
        }
    }

private:
    static constexpr int sideW = 200;

    int getNumRows() override { return pages.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        static const char* names[] { "Ses", "Genel", "Plug-in'ler", "Klavye Kısayolları", "Görünüm", "Sesli Komut", "Dosyalar / Kütüphane" };
        if (selected)
        {
            g.setColour (theme::accent);
            g.fillRoundedRectangle (juce::Rectangle<float> (8.0f, 2.0f, (float) w - 16.0f, (float) h - 4.0f), 5.0f);
        }
        g.setColour (selected ? juce::Colours::white : theme::text);
        g.setFont (selected ? Fonts::medium (13.5f) : Fonts::regular (13.5f));
        g.drawText (tr (names[juce::jlimit (0, 6, row)]), 22, 0, w - 30, h, juce::Justification::centredLeft);
    }

    void selectedRowsChanged (int row) override
    {
        for (int i = 0; i < pages.size(); ++i)
        {
            pages[i]->setVisible (true);
            views[i]->setVisible (i == row);
        }
    }

    juce::ListBox list;
    juce::OwnedArray<SettingsPage> pages;
    juce::OwnedArray<juce::Viewport> views; // after pages: each shows one page, without owning it
};

struct SettingsWindow : juce::DocumentWindow
{
    explicit SettingsWindow (SettingsView* view) : DocumentWindow (tr ("Ayarlar"), theme::panel, closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (view, true);
        setResizable (true, false);
        setResizeLimits (760, 520, 1400, 1000);
        centreWithSize (getWidth(), getHeight());
    }
    void closeButtonPressed() override { setVisible (false); }
};
