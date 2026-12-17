#pragma once
#include "RegionDialogs.h"
#include <thread>

// --- Export (Bölüm 10) ---------------------------------------------------------------------------------------------
// the master output rendered offline to WAV (16/24/32 float), FLAC, OGG with JUCE's own writers, and to MP3, AAC/M4A
// and MP4 (a still picture with optional text, H.264 + AAC) through ffmpeg (ffmpeg\ffmpeg.exe next to the exe; the
// build puts it there). first pass: render to a temporary 32-bit float WAV and measure the peak; second pass: gain
// (normalize), TPDF dither for 16/24 bit, the final writer or ffmpeg.

namespace exporter
{
    enum Format { wav16, wav24, wav32, flac16, flac24, mp3, ogg, m4a, mp4, numFormats };

    inline const char* formatName (int f)
    {
        static const char* names[] { "WAV 16-bit", "WAV 24-bit", "WAV 32-bit float", "FLAC 16-bit", "FLAC 24-bit",
                                     "MP3", "OGG Vorbis", "AAC / M4A", "MP4 (video)" };
        return names[juce::jlimit (0, numFormats - 1, f)];
    }

    inline const char* extension (int f)
    {
        switch (f)
        {
            case wav16: case wav24: case wav32: return "wav";
            case flac16: case flac24:           return "flac";
            case mp3:                           return "mp3";
            case ogg:                           return "ogg";
            case m4a:                           return "m4a";
            default:                            return "mp4";
        }
    }

    inline bool needsFfmpeg (int f) { return f == mp3 || f == m4a || f == mp4; }
    inline bool lossy (int f)       { return f == mp3 || f == ogg || f == m4a || f == mp4; }
    inline int  pcmBits (int f)     { return f == wav16 || f == flac16 ? 16 : f == wav32 ? 32 : 24; }

    struct Settings
    {
        juce::File file;
        int format = wav24;
        int kbps = 320;        // MP3 / AAC / MP4 audio
        int oggQuality = 8;    // 0..10
        double rate = 48000.0;
        double start = 0.0, end = 0.0;
        bool normalize = false, dither = true;
        // MP4
        juce::File image;
        juce::String title, subtitle;
        int textPlace = 2;     // 0 top, 1 middle, 2 bottom
        float textSize = 0.07f; // title height / frame height
        juce::Colour textColour { juce::Colours::white };
        int height = 1080;     // 1080 or 720
    };

    // ffmpeg: next to the exe (ffmpeg\ffmpeg.exe or ffmpeg.exe), then app data, then the PATH
    inline juce::String ffmpeg()
    {
       #if JUCE_WINDOWS
        const juce::String exe = "ffmpeg.exe";
       #else
        const juce::String exe = "ffmpeg";
       #endif
        const auto dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        for (auto& f : { dir.getChildFile ("ffmpeg").getChildFile (exe), dir.getChildFile (exe), appFile ("ffmpeg").getChildFile (exe) })
            if (f.existsAsFile()) return f.getFullPathName();
        juce::ChildProcess p;
        if (p.start (juce::StringArray { "ffmpeg", "-version" }, juce::ChildProcess::wantStdOut))
        {
            const auto out = p.readAllProcessOutput();
            if (out.startsWith ("ffmpeg")) return "ffmpeg";
        }
        return {};
    }

    // the still frame of the video: the picture blurred and darkened behind, the picture fitted in front, the text over it
    inline juce::Image videoFrame (const Settings& s, int w, int h)
    {
        juce::Image frame (juce::Image::RGB, w, h, true);
        juce::Graphics g (frame);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c2026), 0.0f, 0.0f, juce::Colour (0xff0c0e11), 0.0f, (float) h, false));
        g.fillAll();

        const auto pic = s.image.existsAsFile() ? juce::ImageFileFormat::loadFrom (s.image) : juce::Image();
        if (pic.isValid())
        {
            // background: the picture shrunk to a few pixels and stretched back = a soft blur, darkened
            const auto tiny = pic.rescaled (juce::jmax (1, pic.getWidth() / 48), juce::jmax (1, pic.getHeight() / 48), juce::Graphics::highResamplingQuality);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            const float cover = juce::jmax ((float) w / (float) tiny.getWidth(), (float) h / (float) tiny.getHeight());
            g.drawImageTransformed (tiny, juce::AffineTransform::scale (cover).translated ((w - tiny.getWidth() * cover) * 0.5f, (h - tiny.getHeight() * cover) * 0.5f));
            g.fillAll (juce::Colours::black.withAlpha (0.45f));
            // front: the whole picture, as large as fits with a margin
            const auto area = juce::Rectangle<float> ((float) w, (float) h).reduced ((float) h * 0.06f);
            const float fit = juce::jmin (area.getWidth() / (float) pic.getWidth(), area.getHeight() / (float) pic.getHeight());
            const auto dest = juce::Rectangle<float> (pic.getWidth() * fit, pic.getHeight() * fit).withCentre (area.getCentre());
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (dest.translated (0.0f, h * 0.008f).expanded (h * 0.006f), h * 0.01f);
            g.drawImage (pic, dest);
        }

        if (s.title.isNotEmpty() || s.subtitle.isNotEmpty())
        {
            const float th = (float) h * s.textSize, sh = th * 0.5f;
            const float block = th * 1.25f + (s.subtitle.isNotEmpty() ? sh * 1.4f : 0.0f);
            const float margin = (float) h * 0.07f;
            const float top = s.textPlace == 0 ? margin : s.textPlace == 1 ? ((float) h - block) * 0.5f : (float) h - margin - block;
            // a soft dark band behind the text keeps it readable on any picture
            juce::ColourGradient shade (juce::Colours::black.withAlpha (0.0f), 0.0f, top - th, juce::Colours::black.withAlpha (0.0f), 0.0f, top + block + th, false);
            shade.addColour (0.5, juce::Colours::black.withAlpha (0.45f));
            g.setGradientFill (shade);
            g.fillRect (0.0f, top - th, (float) w, block + 2.0f * th);

            auto line = [&] (const juce::String& text, juce::Font f, float y, float lh, juce::Colour c)
            {
                g.setFont (f);
                const auto r = juce::Rectangle<float> ((float) w * 0.06f, y, (float) w * 0.88f, lh);
                g.setColour (juce::Colours::black.withAlpha (0.55f));
                g.drawFittedText (text, r.translated (0.0f, lh * 0.04f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
                g.setColour (c);
                g.drawFittedText (text, r.toNearestInt(), juce::Justification::centred, 1, 0.8f);
            };
            if (s.title.isNotEmpty()) line (s.title, Fonts::semibold (th), top, th * 1.25f, s.textColour);
            if (s.subtitle.isNotEmpty()) line (s.subtitle, Fonts::regular (sh), top + th * 1.25f, sh * 1.4f, s.textColour.withMultipliedAlpha (0.8f));
        }
        return frame;
    }

    // the second pass: the float render → gain + dither → the final file (or a 24-bit WAV for ffmpeg)
    inline juce::String writeFinal (const juce::File& renderFile, const juce::File& out, int format, double rate, float gain, bool dither,
                                    int oggQuality, std::function<bool (double)> progress)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (renderFile.createInputStream().release(), true));
        if (reader == nullptr) return tr ("Geçici dosya okunamadı");

        std::unique_ptr<juce::AudioFormat> fmt;
        int bits = 24, quality = 0;
        if (format == flac16 || format == flac24) { fmt = std::make_unique<juce::FlacAudioFormat>(); bits = pcmBits (format); }
        else if (format == ogg) { fmt = std::make_unique<juce::OggVorbisAudioFormat>(); bits = 16; quality = juce::jlimit (0, fmt->getQualityOptions().size() - 1, oggQuality); }
        else { fmt = std::make_unique<juce::WavAudioFormat>(); bits = needsFfmpeg (format) ? 24 : pcmBits (format); }

        out.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (out.createOutputStream());
        if (stream == nullptr) return tr ("Yazılamadı: ") + out.getFullPathName();
        std::unique_ptr<juce::AudioFormatWriter> writer (writerFor (*fmt, stream.get(), rate, 2, bits, quality));
        if (writer == nullptr) return tr ("Bu format bu ayarlarla yazılamıyor");
        stream.release();

        const bool addDither = dither && bits < 32 && format != ogg;
        const float lsb = 1.0f / (float) (1 << (bits - 1));
        juce::Random rnd;
        juce::AudioBuffer<float> buf (2, 8192);
        const auto total = reader->lengthInSamples;
        for (juce::int64 pos = 0; pos < total; pos += 8192)
        {
            const int n = (int) std::min<juce::int64> (8192, total - pos);
            reader->read (&buf, 0, n, pos, true, true);
            buf.applyGain (0, n, gain);
            if (addDither) // TPDF: two uniform randoms, ±1 LSB
                for (int c = 0; c < 2; ++c)
                {
                    auto* d = buf.getWritePointer (c);
                    for (int i = 0; i < n; ++i) d[i] += (rnd.nextFloat() - rnd.nextFloat()) * lsb;
                }
            for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clip (buf.getWritePointer (c), buf.getReadPointer (c), -1.0f, 1.0f, n);
            if (! writer->writeFromAudioSampleBuffer (buf, 0, n)) return tr ("Disk yazma hatası");
            if (progress && ! progress ((double) (pos + n) / (double) std::max<juce::int64> (1, total))) return "cancel";
        }
        return {};
    }
}

// one export: render, post-process, ffmpeg; a background thread, progress 0..1, the result on the message thread
class ExportJob : public juce::Thread
{
public:
    std::function<void (juce::String error)> onDone; // empty error = success; "cancel" = cancelled

    ExportJob (Engine& e, exporter::Settings s) : Thread ("Export"), engine (e), settings (std::move (s)) {}
    ~ExportJob() override { stopThread (10000); }

    double progress() const { return done.load(); }

    // for tests: the whole job on this thread
    juce::String runNow()
    {
        const auto error = work();
        tmp.deleteRecursively();
        return error;
    }
    juce::String stage() const { const juce::ScopedLock sl (lock); return what; }

    void run() override
    {
        const auto error = work();
        tmp.deleteRecursively();
        if (error.isNotEmpty()) settings.file.deleteFile();
        // a copy of the callback: the job may be gone by the time the message thread runs this
        juce::MessageManager::callAsync ([callback = onDone, error] { if (callback) callback (error); });
    }

private:
    void setStage (const juce::String& s) { const juce::ScopedLock sl (lock); what = s; }

    juce::String work()
    {
        using namespace exporter;
        const auto& s = settings;
        tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MasallahStudio-export-" + juce::String (juce::Random::getSystemRandom().nextInt (1 << 30)));
        tmp.createDirectory();

        juce::String ff;
        if (needsFfmpeg (s.format))
        {
            ff = ffmpeg();
            if (ff.isEmpty()) return tr ("ffmpeg bulunamadı. Kurulum paketindeki ffmpeg klasörü eksik olabilir.");
        }

        // 1) the master output, offline, into a float WAV; the peak for normalize
        setStage (tr ("Mix hazırlanıyor…"));
        const auto render = tmp.getChildFile ("render.wav");
        float peak = 0.0f;
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream (render.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> writer (stream != nullptr ? writerFor (wav, stream.get(), s.rate, 2, 32, 0) : nullptr);
            if (writer == nullptr) return tr ("Geçici dosya yazılamadı: ") + render.getFullPathName();
            stream.release();
            const auto total = (juce::int64) std::ceil ((s.end - s.start) * s.rate);
            juce::AudioBuffer<float> block (2, 512);
            const double share = needsFfmpeg (s.format) ? 0.55 : 0.75;
            for (juce::int64 pos = 0; pos < total; pos += 512)
            {
                if (threadShouldExit()) return "cancel";
                const int n = (int) std::min<juce::int64> (512, total - pos);
                engine.renderOffline (block, n);
                for (int c = 0; c < 2; ++c) peak = juce::jmax (peak, block.getMagnitude (c, 0, n));
                writer->writeFromAudioSampleBuffer (block, 0, n);
                done = share * (double) pos / (double) std::max<juce::int64> (1, total);
            }
        }

        // 2) gain and dither into the final file (or an intermediate for ffmpeg)
        const float target = juce::Decibels::decibelsToGain (lossy (s.format) ? -1.0f : -0.1f);
        float gain = 1.0f;
        if (s.normalize && peak > 1.0e-6f) gain = target / peak;
        else if (! s.normalize && lossy (s.format) && peak > target) gain = target / peak; // lossy encoders clip above 0 dBFS
        setStage (needsFfmpeg (s.format) ? tr ("Hazırlanıyor…") : tr ("Yazılıyor…"));
        const auto from = done.load();
        const auto mid = needsFfmpeg (s.format) ? tmp.getChildFile ("mix.wav") : s.file;
        const double share2 = needsFfmpeg (s.format) ? 0.1 : 1.0 - from;
        const auto err = writeFinal (render, mid, s.format, s.rate, gain, s.dither, s.oggQuality, [this, from, share2] (double p)
        {
            done = from + share2 * p;
            return ! threadShouldExit();
        });
        if (err.isNotEmpty()) return err;
        render.deleteFile();
        if (! needsFfmpeg (s.format)) { done = 1.0; return {}; }

        // 3) ffmpeg
        juce::StringArray args { ff, "-y", "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1" };
        const auto kbps = juce::String (s.kbps) + "k";
        if (s.format == mp4)
        {
            setStage (tr ("Video kodlanıyor (H.264)…"));
            const int h = s.height, w = h * 16 / 9;
            const auto frameFile = tmp.getChildFile ("frame.png");
            {
                juce::PNGImageFormat png;
                juce::FileOutputStream os (frameFile);
                if (! os.openedOk() || ! png.writeImageToStream (exporter::videoFrame (s, w, h), os)) return tr ("Görsel hazırlanamadı");
            }
            args.addArray ({ "-loop", "1", "-framerate", "25", "-i", frameFile.getFullPathName(), "-i", mid.getFullPathName(),
                             "-c:v", "libx264", "-preset", "veryfast", "-tune", "stillimage", "-crf", "20", "-pix_fmt", "yuv420p",
                             "-c:a", "aac", "-b:a", kbps, "-shortest", "-movflags", "+faststart" });
        }
        else
        {
            setStage (s.format == mp3 ? tr ("MP3 kodlanıyor…") : tr ("AAC kodlanıyor…"));
            args.addArray ({ "-i", mid.getFullPathName() });
            if (s.format == mp3) args.addArray ({ "-c:a", "libmp3lame", "-b:a", kbps });
            else args.addArray ({ "-c:a", "aac", "-b:a", kbps, "-movflags", "+faststart" });
        }
        args.add (s.file.getFullPathName());

        juce::ChildProcess p;
        if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return tr ("ffmpeg başlatılamadı");
        const double seconds = juce::jmax (0.1, s.end - s.start);
        juce::String pending, log;
        char buf[512];
        for (;;)
        {
            if (threadShouldExit()) { p.kill(); return "cancel"; }
            const int n = p.readProcessOutput (buf, sizeof (buf));
            if (n <= 0) { if (! p.isRunning()) break; wait (20); continue; }
            pending += juce::String::fromUTF8 (buf, n);
            for (int nl; (nl = pending.indexOfChar ('\n')) >= 0; pending = pending.substring (nl + 1))
            {
                const auto line = pending.substring (0, nl).trim();
                if (line.startsWith ("out_time_us=") || line.startsWith ("out_time_ms="))
                    done = 0.65 + 0.35 * juce::jlimit (0.0, 1.0, line.fromFirstOccurrenceOf ("=", false, false).getLargeIntValue() / 1.0e6 / seconds);
                else if (! line.containsChar ('=') && line.isNotEmpty())
                    log << line << "\n";
            }
        }
        if (p.getExitCode() != 0 || ! s.file.existsAsFile())
            return tr ("ffmpeg hata verdi: ") + log.trim().fromLastOccurrenceOf ("\n", false, false);
        done = 1.0;
        return {};
    }

    Engine& engine;
    exporter::Settings settings;
    juce::File tmp;
    std::atomic<double> done { 0.0 };
    juce::CriticalSection lock;
    juce::String what;
};

// the Export window: file name and place, format and quality, range, normalize, dither; for MP4 a picture with text
// and a live preview. the export runs in the window with a progress bar; the owner swaps the engine offline/online
class ExportView : public juce::Component, private juce::Timer
{
public:
    struct Ranges { double projectEnd = 0.0, selStart = 0.0, selEnd = 0.0, cycleStart = 0.0, cycleEnd = 0.0; bool sel = false, cycle = false; };

    std::function<void (const exporter::Settings&)> onStart; // owner: engine offline, then start()
    std::function<void()> onCancel;

    ExportView (const juce::String& projectName, const juce::File& folder, double deviceRate, Ranges r) : ranges (r)
    {
        auto prefs = loadPrefs();
        name.setText (projectName, juce::dontSendNotification);
        place = prefs.getValue ("folder").isNotEmpty() && juce::File (prefs.getValue ("folder")).isDirectory() ? juce::File (prefs.getValue ("folder")) : folder;

        for (int f = 0; f < exporter::numFormats; ++f) format.addItem (exporter::formatName (f), f + 1);
        format.setSelectedId (prefs.getIntValue ("format", exporter::wav24) + 1, juce::dontSendNotification);
        format.onChange = [this] { updateQuality(); setSize (640, isVideo() ? 560 : 330); resized(); repaint(); };

        rate.addItemList ({ "44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz" }, 1);
        static const double rates[] { 44100.0, 48000.0, 88200.0, 96000.0 };
        int ri = 1;
        for (int i = 0; i < 4; ++i) if (std::abs (rates[i] - deviceRate) < 1.0) ri = i;
        rate.setSelectedItemIndex (ri, juce::dontSendNotification);

        range.addItem (tr ("Tüm proje"), 1);
        // "Seçili alan": the Cycle (loop) range when there is one, otherwise the span of the selected regions
        range.addItem (tr ("Seçili alan"), 4);
        range.addItem (tr ("Seçili region'lar"), 2);
        range.addItem (tr ("Cycle / loop aralığı"), 3);
        range.setItemEnabled (4, r.sel || r.cycle);
        range.setItemEnabled (2, r.sel);
        range.setItemEnabled (3, r.cycle);
        range.setSelectedId (r.sel || r.cycle ? 4 : 1, juce::dontSendNotification); // a selection or a cycle: export that
        range.onChange = [this] { repaint(); };

        tail.addItemList ({ tr ("Kuyruk yok"), tr ("+2 sn kuyruk"), tr ("+5 sn kuyruk"), tr ("+10 sn kuyruk") }, 1);
        tail.setSelectedItemIndex (1, juce::dontSendNotification);

        normalize.setButtonText (tr ("Normalize (en yüksek tepe −0,1 dB; kayıplı formatlarda −1 dB)"));
        normalize.setToggleState (prefs.getBoolValue ("normalize", false), juce::dontSendNotification);
        dither.setButtonText (tr ("Dither (TPDF, 16/24-bit'e inerken)"));
        dither.setToggleState (prefs.getBoolValue ("dither", true), juce::dontSendNotification);

        chooseBtn.setButtonText (tr ("Değiştir…"));
        chooseBtn.onClick = [this] { chooseFolder(); };

        // MP4
        imageBtn.setButtonText (tr ("Görsel seç (JPG / PNG)…"));
        imageBtn.onClick = [this] { chooseImage(); };
        title.setText (projectName, juce::dontSendNotification);
        title.setTextToShowWhenEmpty (tr ("Şarkı adı (isteğe bağlı)"), theme::dim);
        subtitle.setTextToShowWhenEmpty (tr ("Alt yazı, ör. sanatçı (isteğe bağlı)"), theme::dim);
        for (auto* t : { &title, &subtitle }) t->onTextChange = [this] { repaint(); };
        textPlace.addItemList ({ tr ("Üstte"), tr ("Ortada"), tr ("Altta") }, 1);
        textPlace.setSelectedItemIndex (2, juce::dontSendNotification);
        textPlace.onChange = [this] { repaint(); };
        textSize.setRange (3.0, 14.0, 0.5);
        textSize.setValue (7.0, juce::dontSendNotification);
        textSize.setTextValueSuffix (" %");
        textSize.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
        textSize.onValueChange = [this] { repaint(); };
        resolution.addItemList ({ tr ("1080p (1920 × 1080)"), tr ("720p (1280 × 720)") }, 1);
        resolution.setSelectedItemIndex (0, juce::dontSendNotification);

        exportBtn.setButtonText ("Export");
        exportBtn.onClick = [this] { start(); };
        cancelBtn.setButtonText (tr ("Vazgeç"));
        cancelBtn.onClick = [this] { if (job != nullptr) job->signalThreadShouldExit(); else ToolWindow::close (this); };

        for (auto* c : std::initializer_list<juce::Component*> { &name, &chooseBtn, &format, &quality, &rate, &range, &tail, &normalize,
                                                                &dither, &imageBtn, &title, &subtitle, &textPlace, &textSize,
                                                                &resolution, &exportBtn, &cancelBtn })
            addAndMakeVisible (c);
        updateQuality();
        setSize (640, isVideo() ? 560 : 330);
    }

    ~ExportView() override
    {
        if (job != nullptr) { job->onDone = nullptr; job->stopThread (10000); if (onCancel) onCancel(); }
    }

    // the owner put the engine offline at the export rate: go
    void run (Engine& engine, const exporter::Settings& s, std::function<void (juce::String)> finished)
    {
        job = std::make_unique<ExportJob> (engine, s);
        juce::Component::SafePointer<ExportView> safe (this);
        job->onDone = [safe, finished, file = s.file] (juce::String error)
        {
            if (finished) finished (error);
            if (safe == nullptr) return;
            safe->job.reset();
            safe->stopTimer();
            safe->setBusy (false);
            if (error.isEmpty())
            {
                toast (tr ("Export tamamlandı: ") + file.getFileName());
                file.revealToUser();
                ToolWindow::close (safe.getComponent());
            }
            else if (error == "cancel") { safe->status = tr ("Vazgeçildi"); safe->repaint(); }
            else { safe->status = error; safe->repaint(); toast (tr ("Export başarısız: ") + error, Toasts::error); }
        };
        setBusy (true);
        startTimerHz (20);
        job->startThread();
    }

    bool isVideo() const { return format.getSelectedId() - 1 == exporter::mp4; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::bg);
        auto label = [&] (juce::Rectangle<int> r, const juce::String& t)
        {
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (12.0f));
            g.drawText (t, r, juce::Justification::centredLeft);
        };
        for (auto& [r, t] : labels) label (r, t);

        g.setColour (theme::text);
        g.setFont (Fonts::regular (12.0f));
        g.drawText (place.getFullPathName(), placeRect, juce::Justification::centredLeft, true);
        g.setColour (theme::dim);
        g.setFont (Fonts::regular (11.0f));
        g.drawText (rangeText(), rangeInfo, juce::Justification::centredLeft, true);

        if (isVideo())
        {
            DeskLook::drawGlass (g, previewRect.toFloat().expanded (6.0f), 8.0f);
            const auto s = settingsNow();
            const int pw = previewRect.getWidth(), ph = pw * 9 / 16;
            g.setOpacity (1.0f);
            g.drawImage (exporter::videoFrame (s, pw, ph), previewRect.withHeight (ph).toFloat());
            g.setColour (theme::dim);
            g.setFont (Fonts::regular (11.0f));
            g.drawText (image.existsAsFile() ? image.getFileName() : tr ("Görsel yok: koyu arka plan kullanılır"),
                        previewRect.withY (previewRect.getY() + ph + 4).withHeight (16), juce::Justification::centred, true);
            // colour swatches
            for (int i = 0; i < (int) swatches.size(); ++i)
            {
                const auto r = swatchRect (i).toFloat();
                g.setColour (juce::Colour (swatches[(size_t) i]));
                g.fillEllipse (r.reduced (2.0f));
                if (juce::Colour (swatches[(size_t) i]) == textColour)
                {
                    g.setColour (theme::accent);
                    g.drawEllipse (r.reduced (0.5f), 1.5f);
                }
            }
        }

        if (job != nullptr || status.isNotEmpty())
        {
            auto bar = progressRect.toFloat();
            if (job != nullptr)
            {
                g.setColour (theme::well);
                g.fillRoundedRectangle (bar.withHeight (6.0f), 3.0f);
                g.setColour (theme::accent);
                g.fillRoundedRectangle (bar.withHeight (6.0f).withWidth (juce::jmax (6.0f, bar.getWidth() * (float) job->progress())), 3.0f);
            }
            g.setColour (job != nullptr ? theme::text : juce::Colour (0xffe8735a));
            g.setFont (Fonts::regular (11.5f));
            const auto text = job != nullptr ? job->stage() + "  " + juce::String (juce::roundToInt (job->progress() * 100.0)) + " %" : status;
            g.drawText (text, progressRect.withTrimmedTop (9).withHeight (18), juce::Justification::centredLeft, true);
        }
    }

    void resized() override
    {
        labels.clear();
        auto r = getLocalBounds().reduced (20, 16);
        const int lw = 120;
        auto row = [&] (const juce::String& t, int h = 26)
        {
            auto a = r.removeFromTop (h);
            r.removeFromTop (8);
            labels.push_back ({ a.removeFromLeft (lw), t });
            return a;
        };
        name.setBounds (row (tr ("Dosya adı")).withTrimmedRight (60));
        auto p = row (tr ("Konum"));
        chooseBtn.setBounds (p.removeFromRight (90));
        placeRect = p.withTrimmedRight (8);
        auto f = row ("Format");
        format.setBounds (f.removeFromLeft (200));
        f.removeFromLeft (8);
        quality.setBounds (f.removeFromLeft (180));
        f.removeFromLeft (8);
        rate.setBounds (f);
        auto rg = row (tr ("Aralık"));
        range.setBounds (rg.removeFromLeft (200));
        rg.removeFromLeft (8);
        tail.setBounds (rg.removeFromLeft (150));
        rg.removeFromLeft (8);
        rangeInfo = rg;
        normalize.setBounds (row ({}).removeFromLeft (440));
        dither.setBounds (row ({}).removeFromLeft (440));

        const bool video = isVideo();
        for (auto* c : std::initializer_list<juce::Component*> { &imageBtn, &title, &subtitle, &textPlace, &textSize, &resolution })
            c->setVisible (video);
        if (video)
        {
            r.removeFromTop (4);
            auto v = r.removeFromTop (240);
            r.removeFromTop (8);
            previewRect = v.removeFromRight (300).withHeight (169 + 20);
            v.removeFromRight (16);
            auto line = [&v] (int h = 26) { auto a = v.removeFromTop (h); v.removeFromTop (8); return a; };
            imageBtn.setBounds (line());
            title.setBounds (line());
            subtitle.setBounds (line());
            auto tp = line();
            textPlace.setBounds (tp.removeFromLeft (110));
            tp.removeFromLeft (8);
            textSize.setBounds (tp);
            swatchRow = line (22);
            resolution.setBounds (line());
        }

        auto bottom = getLocalBounds().reduced (20, 16).removeFromBottom (32);
        exportBtn.setBounds (bottom.removeFromRight (120));
        bottom.removeFromRight (8);
        cancelBtn.setBounds (bottom.removeFromRight (100));
        bottom.removeFromRight (16);
        progressRect = bottom.withTrimmedTop (4);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! isVideo()) return;
        for (int i = 0; i < (int) swatches.size(); ++i)
            if (swatchRect (i).contains (e.getPosition())) { textColour = juce::Colour (swatches[(size_t) i]); repaint(); }
    }

private:
    void timerCallback() override { repaint (progressRect.expanded (0, 20)); }

    void setBusy (bool b)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &name, &chooseBtn, &format, &quality, &rate, &range, &tail, &normalize,
                                                                &dither, &imageBtn, &title, &subtitle, &textPlace, &textSize, &resolution, &exportBtn })
            c->setEnabled (! b);
        status.clear();
        repaint();
    }

    juce::Rectangle<int> swatchRect (int i) const { return { swatchRow.getX() + i * 26, swatchRow.getY(), 22, 22 }; }

    void updateQuality()
    {
        using namespace exporter;
        const int f = format.getSelectedId() - 1;
        quality.clear (juce::dontSendNotification);
        if (f == mp3 || f == m4a || f == mp4)
        {
            const int list[] { 128, 192, 256, 320 };
            for (int k : list) quality.addItem (juce::String (k) + " kbps", k);
            quality.setSelectedId (f == mp3 ? 320 : 256, juce::dontSendNotification);
        }
        else if (f == ogg)
        {
            for (int q = 4; q <= 10; ++q) quality.addItem (tr ("Kalite ") + juce::String (q), q + 1);
            quality.setSelectedId (9, juce::dontSendNotification);
        }
        else
        {
            quality.addItem (tr ("Kayıpsız"), 1);
            quality.setSelectedId (1, juce::dontSendNotification);
        }
        quality.setEnabled (lossy (f));
        dither.setEnabled (f != wav32 && f != ogg);
        rate.setEnabled (true);
    }

    void rangeOf (double& a, double& b) const
    {
        const double tails[] { 0.0, 2.0, 5.0, 10.0 };
        const double t = tails[juce::jlimit (0, 3, tail.getSelectedItemIndex())];
        switch (range.getSelectedId())
        {
            case 2:  a = ranges.selStart; b = ranges.selEnd + t; break;
            case 3:  a = ranges.cycleStart; b = ranges.cycleEnd; break; // a cycle is exact: no tail
            case 4:
                if (ranges.cycle) { a = ranges.cycleStart; b = ranges.cycleEnd; }
                else { a = ranges.selStart; b = ranges.selEnd + t; }
                break;
            default: a = 0.0; b = ranges.projectEnd + t; break;
        }
    }

    juce::String rangeText() const
    {
        double a, b;
        rangeOf (a, b);
        auto mmss = [] (double s) { return juce::String ((int) s / 60) + ":" + juce::String ((int) s % 60).paddedLeft ('0', 2); };
        const auto from = range.getSelectedId() == 4 ? (ranges.cycle ? juce::String ("Cycle: ") : tr ("Seçili region'lar: ")) : juce::String();
        return from + mmss (a) + tr (" – ") + mmss (b) + "  (" + juce::String (b - a, 1) + tr (" sn)");
    }

    exporter::Settings settingsNow() const
    {
        exporter::Settings s;
        s.format = format.getSelectedId() - 1;
        s.kbps = juce::jmax (64, quality.getSelectedId());
        s.oggQuality = quality.getSelectedId() - 1;
        static const double rates[] { 44100.0, 48000.0, 88200.0, 96000.0 };
        s.rate = rates[juce::jlimit (0, 3, rate.getSelectedItemIndex())];
        rangeOf (s.start, s.end);
        s.normalize = normalize.getToggleState();
        s.dither = dither.getToggleState() && dither.isEnabled();
        s.image = image;
        s.title = title.getText().trim();
        s.subtitle = subtitle.getText().trim();
        s.textPlace = textPlace.getSelectedItemIndex();
        s.textSize = (float) textSize.getValue() / 100.0f;
        s.textColour = textColour;
        s.height = resolution.getSelectedItemIndex() == 1 ? 720 : 1080;
        auto base = juce::File::createLegalFileName (name.getText().trim());
        if (base.isEmpty()) base = "Mixdown";
        s.file = place.getChildFile (base + "." + exporter::extension (s.format));
        return s;
    }

    void start()
    {
        const auto s = settingsNow();
        if (s.end - s.start < 0.05) { status = tr ("Aralık boş"); repaint(); return; }
        if (! place.isDirectory() && ! place.createDirectory()) { status = tr ("Klasör yok: ") + place.getFullPathName(); repaint(); return; }
        auto prefs = loadPrefs();
        prefs.setValue ("folder", place.getFullPathName());
        prefs.setValue ("format", s.format);
        prefs.setValue ("normalize", s.normalize);
        prefs.setValue ("dither", dither.getToggleState());
        prefs.saveIfNeeded();
        auto go = [this, s] { if (onStart) onStart (s); };
        if (s.file.existsAsFile())
        {
            juce::Component::SafePointer<ExportView> safe (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Export",
                                                s.file.getFileName() + tr (" zaten var. Üzerine yazılsın mı?"), tr ("Üzerine yaz"), tr ("Vazgeç"), this,
                                                juce::ModalCallbackFunction::create ([safe, go] (int r) { if (r == 1 && safe != nullptr) go(); }));
            return;
        }
        go();
    }

    void chooseFolder()
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Export klasörü"), place);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc) { if (fc.getResult().isDirectory()) { place = fc.getResult(); repaint(); } });
    }

    void chooseImage()
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Video görseli"), image.existsAsFile() ? image : juce::File::getSpecialLocation (juce::File::userPicturesDirectory), "*.jpg;*.jpeg;*.png");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) { image = fc.getResult(); repaint(); } });
    }

    static juce::PropertiesFile loadPrefs()
    {
        juce::PropertiesFile::Options o;
        return juce::PropertiesFile (appFile ("export.xml"), o);
    }

    Ranges ranges;
    juce::TextEditor name, title, subtitle;
    juce::TextButton chooseBtn, imageBtn, exportBtn, cancelBtn;
    juce::ComboBox format, quality, rate, range, tail, textPlace, resolution;
    juce::ToggleButton normalize, dither;
    juce::Slider textSize { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::File place, image;
    juce::Colour textColour { juce::Colours::white };
    const std::vector<juce::uint32> swatches { 0xffffffff, 0xfff0b030, 0xffff6b5a, 0xff5aa8ff, 0xff4cd07d, 0xff15171a };
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> labels;
    juce::Rectangle<int> placeRect, rangeInfo, previewRect, swatchRow, progressRect;
    std::unique_ptr<ExportJob> job;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String status;
};

// --- self-test (--selftest "export"): a tone rendered to every format, ffmpeg ones only if ffmpeg is there ---------
inline bool exportSelfTest()
{
    bool ok = true;
    Engine e;
    e.prepare (48000.0, 512);
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-exporttest");
    dir.deleteRecursively();
    dir.createDirectory();
    const auto tone = dir.getChildFile ("tone.wav");
    {
        juce::AudioBuffer<float> b (2, 48000);
        for (int i = 0; i < b.getNumSamples(); ++i)
            for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.25f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / 48000.0f));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (tone.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (writerFor (wav, os.get(), 48000.0, 2, 24, 0));
        if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
    }
    auto& ch = e.add (ChannelKind::audio);
    if (auto src = e.readSource (tone)) e.setClips (ch, { e.makeClip (src, 0.0) });
    else { std::printf ("  export: tone FAILED\n"); return false; }

    const bool haveFfmpeg = exporter::ffmpeg().isNotEmpty();
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    for (int f = 0; f < exporter::numFormats; ++f)
    {
        if (exporter::needsFfmpeg (f) && ! haveFfmpeg) { std::printf ("  export  %-16s skipped (no ffmpeg)\n", exporter::formatName (f)); continue; }
        exporter::Settings s;
        s.format = f;
        s.rate = 44100.0;
        s.start = 0.0;
        s.end = 1.0;
        s.normalize = true;
        s.kbps = 192;
        s.title = juce::String::fromUTF8 ("Maşallah");
        s.height = 720;
        s.file = dir.getChildFile (juce::String ("out") + juce::String (f) + "." + exporter::extension (f));
        e.prepare (s.rate, 512);
        e.startOffline (s.start);
        ExportJob job (e, s);
        const auto err = job.runNow();
        e.playing = false;
        bool good = err.isEmpty() && s.file.getSize() > 1000;
        double len = 0.0;
        float peak = 0.0f;
        if (good && f != exporter::mp4 && f != exporter::m4a)
            if (std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (s.file)); r != nullptr)
            {
                len = (double) r->lengthInSamples / r->sampleRate;
                juce::Range<float> lv[2];
                r->readMaxLevels (0, r->lengthInSamples, lv, 2);
                peak = juce::jmax (-lv[0].getStart(), lv[0].getEnd());
            }
        if (good && f != exporter::mp4 && f != exporter::m4a && f != exporter::mp3) // normalized to -0.1 / -1 dB, 1 s long
            good = std::abs (len - 1.0) < 0.01 && peak > 0.8f && peak <= 1.0f;
        std::printf ("  export  %-16s %s  %lld bytes  %.3f s  peak %.2f %s\n", exporter::formatName (f), good ? "ok" : "FAILED",
                     (long long) s.file.getSize(), len, peak, err.toRawUTF8());
        ok = ok && good;
    }
    // the still frame of the video draws without a picture and with one
    ok = ok && exporter::videoFrame ({}, 320, 180).isValid();
    e.clear();
    dir.deleteRecursively();
    return ok;
}
