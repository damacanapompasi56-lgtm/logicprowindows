#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <memory>
#include "Crash.h"

#if JUCE_PLUGINHOST_ARA && (JUCE_WINDOWS || JUCE_MAC || JUCE_LINUX)
 #define MS_ARA 1
 #include <ARA_API/ARAInterface.h>
 #include <ARA_Library/Dispatch/ARAHostDispatch.h>
#else
 #define MS_ARA 0
#endif

// "Melodyne ile düzenle" (Ctrl+M, region menu): one region in Celemony Melodyne.
//
// two ways, chosen when the window opens:
//   ARA 2   - when the program is built with the ARA SDK (JUCE_PLUGINHOST_ARA, see CMakeLists.txt) and the plug-in has an
//             ARA factory. the region's audio is handed to Melodyne as an ARA audio source + playback region: Melodyne
//             reads it directly and analyses it at once, nothing has to be played in
//   Transfer - any other case (no ARA in the build, or a Melodyne without ARA). the plug-in runs on its own (not on a
//             track); after Melodyne's "Transfer" button is pressed, "Aktar" plays the region through it in real time
//             with a host position, so Melodyne records it where it sits on the timeline
// in both, "Dinle" renders what Melodyne plays now over the region's span and plays it, and "Uygula" writes it to a new
// audio file that replaces the region's audio (undoable, like Bounce in Place). nothing of Melodyne stays in the project:
// the edit is printed. Melodyne runs inside the program (ARA cannot cross into a protected child process)
namespace melodyne
{
    inline bool isMelodyne (const juce::PluginDescription& d)
    {
        return d.name.containsIgnoreCase ("melodyne") || d.descriptiveName.containsIgnoreCase ("melodyne");
    }

    // the best Melodyne in a plug-in list (a VST3 first), or nullptr
    inline const juce::PluginDescription* find (const juce::Array<juce::PluginDescription>& all)
    {
        const juce::PluginDescription* best = nullptr;
        for (auto& d : all)
            if (isMelodyne (d) && (best == nullptr || (d.pluginFormatName == "VST3" && best->pluginFormatName != "VST3")
                                   || (d.hasARAExtension && ! best->hasARAExtension)))
                best = &d;
        return best;
    }

    // the host position the plug-in sees: set by whoever drives processBlock
    struct Head final : juce::AudioPlayHead
    {
        std::atomic<juce::int64> samples { 0 };
        std::atomic<bool> playing { false };
        double rate = 44100.0, bpm = 120.0;

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo p;
            const auto s = samples.load();
            const double secs = (double) s / rate, ppq = secs * bpm / 60.0;
            p.setTimeInSamples (s);
            p.setTimeInSeconds (secs);
            p.setBpm (bpm);
            p.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
            p.setPpqPosition (ppq);
            p.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
            p.setIsPlaying (playing.load());
            return p;
        }
    };

   #if MS_ARA
    // the ARA document of one region: one audio source (the region's audio, in memory), its modification and one
    // playback region at the region's place on the timeline
    class AraDoc
    {
    public:
        struct Bridge // what the plug-in asks of the host, forwarded to the window (message thread)
        {
            std::function<void (bool play)> transport;
            std::atomic<float> progress { 0.0f };
            std::atomic<bool> analysed { false };
            double position = 0.0;
        };

        static std::unique_ptr<AraDoc> create (juce::ARAFactoryWrapper factory, juce::AudioPluginInstance& plugin,
                                               const juce::AudioBuffer<float>& audio, double rate, double start, double bpm,
                                               const juce::String& name, std::shared_ptr<Bridge> bridge)
        {
            std::unique_ptr<AraDoc> doc;
            bool ok = crash::guarded (crash::u8 ("Melodyne ARA belge oluşturuluyor: ") + name, [&]
            {
                doc = std::unique_ptr<AraDoc> (new AraDoc (audio, rate, start, bpm, name, std::move (bridge)));
                doc->controller = juce::ARAHostDocumentController::create (std::move (factory), "Masallah Studio",
                                                                           std::make_unique<Access>(),
                                                                           std::make_unique<Archive> (*doc),
                                                                           std::make_unique<Content> (*doc),
                                                                           std::make_unique<Updates> (doc->bridge),
                                                                           std::make_unique<Playback> (doc->bridge));
                if (doc->controller == nullptr) return false;

                const auto roles = ARA::kARAPlaybackRendererRole | ARA::kARAEditorRendererRole | ARA::kARAEditorViewRole;
                const auto ext = doc->controller->bindDocumentToPluginInstance (plugin, roles, roles);
                doc->playback = std::make_unique<juce::ARAHostModel::PlaybackRendererInterface> (ext.getPlaybackRendererInterface());
                doc->editor = std::make_unique<juce::ARAHostModel::EditorRendererInterface> (ext.getEditorRendererInterface());

                auto& dc = doc->controller->getDocumentController();
                {
                    const juce::ARAEditGuard guard (dc);
                    doc->model = std::make_unique<Model> (dc, *doc);
                }
                doc->model->source.enableAudioSourceSamplesAccess (true); // Melodyne starts reading (and analysing) now
                if (doc->playback->isValid()) doc->playback->add (doc->model->region);
                if (doc->editor->isValid()) doc->editor->add (doc->model->region);
                return true;
            });
            if (! ok) return nullptr;
            return doc;
        }

        // store the ARA document archive (edits) for the project; message thread
        juce::MemoryBlock storeArchive()
        {
            juce::MemoryBlock out;
            if (controller == nullptr) return out;
            crash::guarded (crash::u8 ("Melodyne ARA arşivi kaydediliyor: ") + name, [&]
            {
                {
                    const std::lock_guard<std::mutex> l (archiveMutex);
                    archive.reset();
                }
                ARA::ARAStoreObjectsFilter filter {};
                filter.structSize = sizeof (filter);
                filter.documentData = ARA::kARATrue;
                filter.audioSourceRefsCount = 0;
                filter.audioSourceRefs = nullptr;
                filter.audioModificationRefsCount = 0;
                filter.audioModificationRefs = nullptr;
                if (! controller->getDocumentController().storeObjectsToArchive (reinterpret_cast<ARA::ARAArchiveWriterHostRef> (this), &filter)) return;
                const std::lock_guard<std::mutex> l (archiveMutex);
                out = archive;
            });
            return out;
        }

        // restore a saved ARA archive into the freshly built document; message thread
        void restoreArchive (const juce::MemoryBlock& data)
        {
            if (controller == nullptr || data.getSize() == 0) return;
            crash::guarded (crash::u8 ("Melodyne ARA arşivi yükleniyor: ") + name, [&]
            {
                {
                    const std::lock_guard<std::mutex> l (archiveMutex);
                    archive = data;
                }
                ARA::ARARestoreObjectsFilter filter {};
                filter.structSize = sizeof (filter);
                filter.documentData = ARA::kARATrue;
                filter.audioSourceIDsCount = 0;
                filter.audioSourceArchiveIDs = nullptr;
                filter.audioSourceCurrentIDs = nullptr;
                filter.audioModificationIDsCount = 0;
                filter.audioModificationArchiveIDs = nullptr;
                filter.audioModificationCurrentIDs = nullptr;
                controller->getDocumentController().restoreObjectsFromArchive (reinterpret_cast<ARA::ARAArchiveReaderHostRef> (this), &filter);
            });
        }

        ~AraDoc()
        {
            if (model != nullptr)
            {
                if (playback != nullptr && playback->isValid()) playback->remove (model->region);
                if (editor != nullptr && editor->isValid()) editor->remove (model->region);
                model->source.enableAudioSourceSamplesAccess (false);
            }
            model.reset();    // the model objects leave the document first,
            playback.reset();
            editor.reset();
            controller.reset(); // then the document; the plug-in instance is deleted after this, by the session
        }

    private:
        AraDoc (const juce::AudioBuffer<float>& a, double r, double s, double b, const juce::String& n, std::shared_ptr<Bridge> br)
            : audio (a), rate (r), start (s), bpm (b), name (n), id (juce::Uuid().toString()), bridge (std::move (br)) {}

        using SourceRef = juce::ARAHostModel::ConversionFunctions<AraDoc*, ARA::ARAAudioSourceHostRef>;

        struct Model
        {
            Model (ARA::Host::DocumentController& dc, AraDoc& d)
                : context (juce::ARAHostModel::ConversionFunctions<AraDoc*, ARA::ARAMusicalContextHostRef>::toHostRef (&d), dc, contextProps()),
                  sequence (juce::ARAHostModel::ConversionFunctions<AraDoc*, ARA::ARARegionSequenceHostRef>::toHostRef (&d), dc, sequenceProps (d)),
                  source (SourceRef::toHostRef (&d), dc, sourceProps (d)),
                  modification (juce::ARAHostModel::ConversionFunctions<AraDoc*, ARA::ARAAudioModificationHostRef>::toHostRef (&d), dc, source, modificationProps (d)),
                  region (juce::ARAHostModel::ConversionFunctions<AraDoc*, ARA::ARAPlaybackRegionHostRef>::toHostRef (&d), dc, modification, regionProps (d))
            {}

            ARA::ARAMusicalContextProperties contextProps()
            {
                auto p = juce::ARAHostModel::MusicalContext::getEmptyProperties();
                p.name = "Song";
                p.orderIndex = 0;
                p.color = nullptr;
                return p;
            }

            ARA::ARARegionSequenceProperties sequenceProps (AraDoc& d)
            {
                auto p = juce::ARAHostModel::RegionSequence::getEmptyProperties();
                p.name = d.name.toRawUTF8();
                p.orderIndex = 0;
                p.musicalContextRef = context.getPluginRef();
                p.color = nullptr;
                return p;
            }

            static ARA::ARAAudioSourceProperties sourceProps (AraDoc& d)
            {
                auto p = juce::ARAHostModel::AudioSource::getEmptyProperties();
                p.name = d.name.toRawUTF8();
                p.persistentID = d.id.toRawUTF8();
                p.sampleCount = d.audio.getNumSamples();
                p.sampleRate = d.rate;
                p.channelCount = d.audio.getNumChannels();
                p.merits64BitSamples = false;
                return p;
            }

            static ARA::ARAAudioModificationProperties modificationProps (AraDoc& d)
            {
                auto p = juce::ARAHostModel::AudioModification::getEmptyProperties();
                p.name = d.name.toRawUTF8();
                p.persistentID = d.id.toRawUTF8();
                return p;
            }

            ARA::ARAPlaybackRegionProperties regionProps (AraDoc& d)
            {
                auto p = juce::ARAHostModel::PlaybackRegion::getEmptyProperties();
                p.transformationFlags = ARA::kARAPlaybackTransformationNoChanges;
                p.startInModificationTime = 0.0;
                p.durationInModificationTime = (double) d.audio.getNumSamples() / d.rate;
                p.startInPlaybackTime = d.start;
                p.durationInPlaybackTime = p.durationInModificationTime;
                p.musicalContextRef = context.getPluginRef();
                p.regionSequenceRef = sequence.getPluginRef();
                p.name = d.name.toRawUTF8();
                p.color = nullptr;
                return p;
            }

            juce::ARAHostModel::MusicalContext context;
            juce::ARAHostModel::RegionSequence sequence;
            juce::ARAHostModel::AudioSource source;
            juce::ARAHostModel::AudioModification modification;
            juce::ARAHostModel::PlaybackRegion region;
        };

        // the samples come from the region's audio in memory; any thread may read (the buffer never changes)
        struct Access final : ARA::Host::AudioAccessControllerInterface
        {
            struct Reader { AraDoc* doc; bool use64; };
            using ReaderRef = juce::ARAHostModel::ConversionFunctions<Reader*, ARA::ARAAudioReaderHostRef>;
            std::map<Reader*, std::unique_ptr<Reader>> readers;
            std::mutex mutex;

            ARA::ARAAudioReaderHostRef createAudioReaderForSource (ARA::ARAAudioSourceHostRef src, bool use64) noexcept override
            {
                auto r = std::make_unique<Reader> (Reader { SourceRef::fromHostRef (src), use64 });
                auto* raw = r.get();
                const std::lock_guard<std::mutex> l (mutex);
                readers.emplace (raw, std::move (r));
                return ReaderRef::toHostRef (raw);
            }

            bool readAudioSamples (ARA::ARAAudioReaderHostRef ref, ARA::ARASamplePosition pos, ARA::ARASampleCount count,
                                   void* const* buffers) noexcept override
            {
                const auto* r = ReaderRef::fromHostRef (ref);
                const auto& a = r->doc->audio;
                for (int ch = 0; ch < a.getNumChannels(); ++ch)
                    for (ARA::ARASampleCount i = 0; i < count; ++i)
                    {
                        const auto k = pos + i;
                        const float v = k >= 0 && k < a.getNumSamples() ? a.getSample (ch, (int) k) : 0.0f;
                        if (r->use64) static_cast<double*> (buffers[ch])[i] = v;
                        else static_cast<float*> (buffers[ch])[i] = v;
                    }
                return true;
            }

            void destroyAudioReader (ARA::ARAAudioReaderHostRef ref) noexcept override
            {
                const std::lock_guard<std::mutex> l (mutex);
                readers.erase (ReaderRef::fromHostRef (ref));
            }
        };

        // the ARA archive (Melodyne's edits) is kept in memory: saved with the project and restored on load
        struct Archive final : ARA::Host::ArchivingControllerInterface
        {
            explicit Archive (AraDoc& d) : doc (d) {}
            AraDoc& doc;
            ARA::ARASize getArchiveSize (ARA::ARAArchiveReaderHostRef) noexcept override
            {
                const std::lock_guard<std::mutex> l (doc.archiveMutex);
                return (ARA::ARASize) doc.archive.getSize();
            }
            bool readBytesFromArchive (ARA::ARAArchiveReaderHostRef, ARA::ARASize pos, ARA::ARASize len, ARA::ARAByte* buf) noexcept override
            {
                const std::lock_guard<std::mutex> l (doc.archiveMutex);
                if (pos > doc.archive.getSize() || len > doc.archive.getSize() - pos) return false;
                if (len > 0) std::memcpy (buf, static_cast<const char*> (doc.archive.getData()) + pos, (size_t) len);
                return true;
            }
            bool writeBytesToArchive (ARA::ARAArchiveWriterHostRef, ARA::ARASize pos, ARA::ARASize len, const ARA::ARAByte* buf) noexcept override
            {
                const std::lock_guard<std::mutex> l (doc.archiveMutex);
                const size_t need = (size_t) pos + (size_t) len;
                if (need > doc.archive.getSize()) doc.archive.setSize (need, true);
                if (len > 0) std::memcpy (static_cast<char*> (doc.archive.getData()) + pos, buf, (size_t) len);
                return true;
            }
            void notifyDocumentArchivingProgress (float) noexcept override {}
            void notifyDocumentUnarchivingProgress (float) noexcept override {}
            ARA::ARAPersistentID getDocumentArchiveID (ARA::ARAArchiveReaderHostRef) noexcept override { return doc.id.toRawUTF8(); }
        };

        // the project tempo (one constant tempo, 4/4), so Melodyne's grid matches the program's
        struct Content final : ARA::Host::ContentAccessControllerInterface
        {
            explicit Content (AraDoc& d) : doc (d) {}
            AraDoc& doc;
            ARA::ARAContentTempoEntry tempo {};
            ARA::ARAContentBarSignature bar {};
            using Ref = juce::ARAHostModel::ConversionFunctions<ARA::ARAContentType, ARA::ARAContentReaderHostRef>;

            bool isMusicalContextContentAvailable (ARA::ARAMusicalContextHostRef, ARA::ARAContentType t) noexcept override
            {
                return t == ARA::kARAContentTypeTempoEntries || t == ARA::kARAContentTypeBarSignatures;
            }
            ARA::ARAContentGrade getMusicalContextContentGrade (ARA::ARAMusicalContextHostRef, ARA::ARAContentType) noexcept override
            {
                return ARA::kARAContentGradeAdjusted;
            }
            ARA::ARAContentReaderHostRef createMusicalContextContentReader (ARA::ARAMusicalContextHostRef, ARA::ARAContentType t,
                                                                           const ARA::ARAContentTimeRange*) noexcept override
            {
                return Ref::toHostRef (t);
            }
            bool isAudioSourceContentAvailable (ARA::ARAAudioSourceHostRef, ARA::ARAContentType) noexcept override { return false; }
            ARA::ARAContentGrade getAudioSourceContentGrade (ARA::ARAAudioSourceHostRef, ARA::ARAContentType) noexcept override { return 0; }
            ARA::ARAContentReaderHostRef createAudioSourceContentReader (ARA::ARAAudioSourceHostRef, ARA::ARAContentType,
                                                                        const ARA::ARAContentTimeRange*) noexcept override { return nullptr; }
            ARA::ARAInt32 getContentReaderEventCount (ARA::ARAContentReaderHostRef ref) noexcept override
            {
                const auto t = Ref::fromHostRef (ref);
                return t == ARA::kARAContentTypeTempoEntries ? 2 : t == ARA::kARAContentTypeBarSignatures ? 1 : 0;
            }
            const void* getContentReaderDataForEvent (ARA::ARAContentReaderHostRef ref, ARA::ARAInt32 i) noexcept override
            {
                if (Ref::fromHostRef (ref) == ARA::kARAContentTypeTempoEntries)
                {
                    tempo.timePosition = i == 0 ? 0.0 : 60.0 / doc.bpm * 4.0; // one bar later
                    tempo.quarterPosition = i == 0 ? 0.0 : 4.0;
                    return &tempo;
                }
                bar.position = 0.0;
                bar.numerator = 4;
                bar.denominator = 4;
                return &bar;
            }
            void destroyContentReader (ARA::ARAContentReaderHostRef) noexcept override {}
        };

        struct Updates final : ARA::Host::ModelUpdateControllerInterface
        {
            explicit Updates (std::shared_ptr<Bridge> b) : bridge (std::move (b)) {}
            std::shared_ptr<Bridge> bridge;
            void notifyAudioSourceAnalysisProgress (ARA::ARAAudioSourceHostRef, ARA::ARAAnalysisProgressState s, float v) noexcept override
            {
                bridge->progress = v;
                if (s == ARA::kARAAnalysisProgressCompleted) { bridge->analysed = true; bridge->progress = 1.0f; }
            }
            void notifyAudioSourceContentChanged (ARA::ARAAudioSourceHostRef, const ARA::ARAContentTimeRange*, ARA::ContentUpdateScopes) noexcept override {}
            void notifyAudioModificationContentChanged (ARA::ARAAudioModificationHostRef, const ARA::ARAContentTimeRange*, ARA::ContentUpdateScopes) noexcept override {}
            void notifyPlaybackRegionContentChanged (ARA::ARAPlaybackRegionHostRef, const ARA::ARAContentTimeRange*, ARA::ContentUpdateScopes) noexcept override {}
        };

        // Melodyne's own play / stop / locate buttons: the window plays a rendered preview instead of the transport
        struct Playback final : ARA::Host::PlaybackControllerInterface
        {
            explicit Playback (std::shared_ptr<Bridge> b) : bridge (std::move (b)) {}
            std::shared_ptr<Bridge> bridge;
            void ask (bool play)
            {
                std::weak_ptr<Bridge> weak = bridge;
                juce::MessageManager::callAsync ([weak, play]
                {
                    if (auto b = weak.lock(); b != nullptr && b->transport) b->transport (play);
                });
            }
            void requestStartPlayback() noexcept override { ask (true); }
            void requestStopPlayback() noexcept override { ask (false); }
            void requestSetPlaybackPosition (ARA::ARATimePosition t) noexcept override { bridge->position = t; }
            void requestSetCycleRange (ARA::ARATimePosition, ARA::ARATimeDuration) noexcept override {}
            void requestEnableCycle (bool) noexcept override {}
        };

        const juce::AudioBuffer<float>& audio;
        double rate, start, bpm;
        juce::String name, id;
        std::shared_ptr<Bridge> bridge;
        std::unique_ptr<juce::ARAHostDocumentController> controller;
        std::unique_ptr<juce::ARAHostModel::PlaybackRendererInterface> playback;
        std::unique_ptr<juce::ARAHostModel::EditorRendererInterface> editor;
        std::unique_ptr<Model> model;
        juce::MemoryBlock archive;
        std::mutex archiveMutex;
    };
   #endif

    // one region in Melodyne: the plug-in, its position and (with ARA) its document
    class Session
    {
    public:
        enum class Mode { starting, ara, transfer };

        Session (std::unique_ptr<juce::AudioPluginInstance> p, juce::AudioBuffer<float> regionAudio, double sampleRate,
                 double startSeconds, double tempo, juce::String regionName)
            : plugin (std::move (p)), audio (std::move (regionAudio)), rate (sampleRate), start (startSeconds), name (std::move (regionName))
        {
            head.rate = rate;
            head.bpm = tempo;
            head.samples = startSample();
            crash::guarded (tr ("Melodyne playhead atanıyor"), [&] { plugin->setPlayHead (&head); });
        }

        // ready for real-time playback: plugin created and (in ARA mode) document bound
        bool isReady() const { return mode != Mode::starting && plugin != nullptr; }

        // real-time audio processing called from the engine's audio thread during playback.
        // only logs on error: no per-block logging on the audio thread.
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
        {
            if (plugin == nullptr || ! activeForPlayback.load() || ! isReady()) return;
            try
            {
                const juce::ScopedTryLock sl (plugin->getCallbackLock());
                if (! sl.isLocked() || plugin->isSuspended()) return;
                head.playing = true;
                plugin->processBlock (buffer, midi);
            }
            catch (const std::exception& e)
            {
                crash::step (juce::String::fromUTF8 ("Melodyne processBlock hata: ") + juce::String::fromUTF8 (e.what()));
            }
            catch (...)
            {
                crash::step (juce::String::fromUTF8 ("Melodyne processBlock bilinmeyen hata"));
            }
        }

        // save the plug-in state (ARA edits included) for project persistence
        juce::MemoryBlock getState()
        {
            juce::MemoryBlock mb;
            if (plugin != nullptr)
            {
                try
                {
                    const juce::ScopedLock sl (plugin->getCallbackLock());
                    plugin->getStateInformation (mb);
                }
                catch (const std::exception& e)
                {
                    crash::step (juce::String::fromUTF8 ("Melodyne state kaydet hata: ") + juce::String::fromUTF8 (e.what()));
                }
                catch (...)
                {
                    crash::step (juce::String::fromUTF8 ("Melodyne state kaydet bilinmeyen hata"));
                }
            }
            return mb;
        }

        // restore the plug-in state (ARA edits included) after project load
        void setState (const juce::MemoryBlock& state)
        {
            if (plugin == nullptr || state.getSize() == 0) return;
            try
            {
                const juce::ScopedLock sl (plugin->getCallbackLock());
                plugin->setStateInformation (state.getData(), (int) state.getSize());
            }
            catch (const std::exception& e)
            {
                crash::step (juce::String::fromUTF8 ("Melodyne state yükle hata: ") + juce::String::fromUTF8 (e.what()));
            }
            catch (...)
            {
                crash::step (juce::String::fromUTF8 ("Melodyne state yükle bilinmeyen hata"));
            }
        }

        // tell the session whether the engine should route this region's audio through Melodyne during playback
        void setActiveForPlayback (bool active) { activeForPlayback.store (active); }
        bool isActiveForPlayback() const { return activeForPlayback.load(); }

        // update the playhead position and transport state seen by the plug-in (audio thread)
        void setPlayheadPosition (juce::int64 samples, bool isPlaying = true)
        {
            head.samples = samples;
            head.playing = isPlaying;
        }

        void setTransport (juce::int64 samples, bool isPlaying)
        {
            head.samples = samples;
            head.playing = isPlaying;
        }

        // the ARA archive (edits) for project persistence; message thread
        juce::MemoryBlock getArchive()
        {
           #if MS_ARA
            if (ara != nullptr) return ara->storeArchive();
           #endif
            return {};
        }

        void setArchive (const juce::MemoryBlock& data)
        {
           #if MS_ARA
            pendingArchive = data;
           #endif
        }

        ~Session()
        {
            cancel = true;
            while (busy.load()) juce::Thread::sleep (5); // a render thread still running stops at its next block
            plugin->setPlayHead (nullptr);
            plugin->releaseResources();
           #if MS_ARA
            ara.reset(); // the document goes before the plug-in instance
           #endif
        }

        // asks the plug-in for ARA; `ready` comes back on the message thread with the mode that will be used
        static void begin (std::shared_ptr<Session> s, std::function<void (Mode)> ready)
        {
           #if MS_ARA
            std::weak_ptr<Session> weak = s;
            juce::createARAFactoryAsync (*s->plugin, [weak, ready] (juce::ARAFactoryWrapper factory)
            {
                auto self = weak.lock();
                if (self == nullptr) return;
                if (factory.get() != nullptr)
                {
                    bool ok = crash::guarded (crash::u8 ("Melodyne ARA belge bağlanıyor: ") + self->name, [&]
                    {
                        self->ara = AraDoc::create (std::move (factory), *self->plugin, self->audio, self->rate, self->start,
                                                    self->head.bpm, self->name, self->bridge);
                        if (self->ara != nullptr && self->pendingArchive.getSize() > 0)
                            self->ara->restoreArchive (self->pendingArchive);
                        return self->ara != nullptr;
                    });
                    if (! ok)
                    {
                        crash::step (crash::u8 ("Melodyne ARA bağlantısı başarısız, Transfer'e düşülüyor"));
                        self->ara = nullptr;
                    }
                }
                self->mode = self->ara != nullptr ? Mode::ara : Mode::transfer;
                bool prepOk = crash::guarded (crash::u8 ("Melodyne hazırlanıyor: ") + self->name, [&] { self->prepare(); });
                if (! prepOk) self->mode = Mode::transfer;
                ready (self->mode);
            });
           #else
            bool prepOk = crash::guarded (crash::u8 ("Melodyne hazırlanıyor (Transfer): ") + s->name, [&] { s->prepare(); });
            s->mode = prepOk ? Mode::transfer : Mode::transfer;
            ready (s->mode);
           #endif
        }

        juce::int64 startSample() const { return (juce::int64) std::llround (start * rate); }
        int length() const { return audio.getNumSamples(); }

        // runs the region's span through the plug-in on a background thread. transfer: real time, the region's audio as
        // input, nothing kept (Melodyne records it). render: as fast as it goes, the output kept, delivered to `done`
        // on the message thread (empty if it was cancelled)
        void run (bool transfer, std::function<void (juce::AudioBuffer<float>)> done)
        {
            if (busy.exchange (true)) return;
            cancel = false;
            progress = 0.0f;
            juce::Thread::launch ([this, transfer, done]
            {
                auto out = process (transfer);
                juce::MessageManager::callAsync ([done, out = std::move (out)]() mutable { done (std::move (out)); });
                busy = false;
            });
        }

        void stop() { cancel = true; }
        bool running() const { return busy.load(); }

        std::unique_ptr<juce::AudioPluginInstance> plugin;
        Head head;
        Mode mode = Mode::starting;
        std::atomic<float> progress { 0.0f };
        std::atomic<bool> activeForPlayback { false }; // engine routes this region's audio through Melodyne during playback
       #if MS_ARA
        std::shared_ptr<AraDoc::Bridge> bridge = std::make_shared<AraDoc::Bridge>();
        std::unique_ptr<AraDoc> ara;
        juce::MemoryBlock pendingArchive;
       #endif

    private:
        static constexpr int block = 512;

        void prepare()
        {
            plugin->enableAllBuses();
            plugin->setRateAndBufferSizeDetails (rate, block);
            plugin->prepareToPlay (rate, block);
        }

        juce::AudioBuffer<float> process (bool transfer)
        {
            const int lat = juce::jmax (0, plugin->getLatencySamples());
            const int n = length(), total = n + (transfer ? 0 : lat);
            const int chans = juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
            juce::AudioBuffer<float> buf (chans, block), out (2, transfer ? 0 : n);
            out.clear();
            juce::MidiBuffer midi;
            plugin->setNonRealtime (! transfer);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            head.playing = true;
            for (int pos = 0; pos < total && ! cancel.load(); pos += block)
            {
                const int k = juce::jmin (block, total - pos);
                head.samples = startSample() + pos;
                buf.setSize (chans, k, false, false, true);
                buf.clear();
                for (int ch = 0; ch < 2; ++ch)
                    if (pos < n) buf.copyFrom (ch, 0, audio, juce::jmin (ch, audio.getNumChannels() - 1), pos, juce::jmin (k, n - pos));
                {
                    const juce::ScopedLock sl (plugin->getCallbackLock());
                    plugin->processBlock (buf, midi);
                }
                midi.clear();
                if (! transfer) // the output is `lat` samples late: it lands at pos - lat
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < k; ++i)
                            if (const int at = pos + i - lat; at >= 0 && at < n)
                                out.setSample (ch, at, buf.getSample (juce::jmin (ch, plugin->getTotalNumOutputChannels() - 1), i));
                progress = (float) (pos + k) / (float) juce::jmax (1, total);
                if (transfer) // keep to the clock: Melodyne records as it is played
                {
                    const double due = t0 + 1000.0 * (pos + k) / rate;
                    const double now = juce::Time::getMillisecondCounterHiRes();
                    if (due > now) juce::Thread::sleep ((int) (due - now));
                }
            }
            head.playing = false;
            head.samples = startSample();
            plugin->setNonRealtime (false);
            if (cancel.load() && ! transfer) return {};
            return out;
        }

        juce::AudioBuffer<float> audio;
        double rate, start;
        juce::String name;
        std::atomic<bool> busy { false }, cancel { false };
    };

    // the plug-in's editor with a bar under it: what to do next, Aktar (transfer), Dinle / Durdur, Uygula, Kapat
    class Panel final : public juce::Component, private juce::ComponentListener, private juce::Timer
    {
    public:
        std::function<void (juce::AudioBuffer<float>, double rate)> onPreview; // play this over the mix
        std::function<void()> onStopPreview;
        std::function<void (juce::AudioBuffer<float>)> onApply;                // replace the region's audio with this
        std::function<void()> onClose;

        Panel (std::shared_ptr<Session> s, double sampleRate) : session (std::move (s)), rate (sampleRate)
        {
            for (auto* b : { &transferBtn, &listenBtn, &stopBtn, &applyBtn, &closeBtn }) addAndMakeVisible (*b);
            addAndMakeVisible (info);
            info.setFont (juce::FontOptions (13.0f));
            info.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.85f));
            transferBtn.onClick = [this] { transfer(); };
            listenBtn.onClick = [this] { render (false); };
            stopBtn.onClick = [this] { session->stop(); if (onStopPreview) onStopPreview(); };
            applyBtn.onClick = [this] { render (true); };
            closeBtn.onClick = [this] { if (onClose) onClose(); };
            setSize (720, 480);
            setMode (Session::Mode::starting);
            startTimerHz (10);
        }

        ~Panel() override
        {
            if (editor != nullptr) editor->removeComponentListener (this);
            editor.reset(); // the editor goes before the plug-in
        }

        void setMode (Session::Mode m)
        {
            mode = m;
            if (m != Session::Mode::starting && editor == nullptr)
            {
                editor.reset (session->plugin->createEditorIfNeeded());
                if (editor != nullptr)
                {
                    addAndMakeVisible (*editor);
                    editor->addComponentListener (this);
                    setSize (juce::jmax (560, editor->getWidth()), editor->getHeight() + barH);
                }
               #if MS_ARA
                juce::Component::SafePointer<Panel> safe (this);
                session->bridge->transport = [safe] (bool play)
                {
                    if (safe == nullptr) return;
                    if (play) safe->render (false);
                    else if (safe->onStopPreview) safe->onStopPreview();
                };
               #endif
            }
            transferBtn.setVisible (m == Session::Mode::transfer);
            update();
            resized();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff1e1f22));
            g.setColour (juce::Colour (0xff2b2d31));
            g.fillRect (getLocalBounds().removeFromBottom (barH));
            if (busyText.isNotEmpty())
            {
                auto bar = getLocalBounds().removeFromBottom (barH).reduced (8, 0).removeFromBottom (3);
                g.setColour (juce::Colour (0xff5aa8ff));
                g.fillRect (bar.withWidth ((int) (bar.getWidth() * session->progress.load())));
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto bar = r.removeFromBottom (barH).reduced (8, 7);
            if (editor != nullptr) editor->setBounds (r.withSizeKeepingCentre (editor->getWidth(), editor->getHeight()));
            closeBtn.setBounds (bar.removeFromRight (80));
            bar.removeFromRight (6);
            applyBtn.setBounds (bar.removeFromRight (90));
            bar.removeFromRight (6);
            stopBtn.setBounds (bar.removeFromRight (80));
            bar.removeFromRight (6);
            listenBtn.setBounds (bar.removeFromRight (80));
            bar.removeFromRight (6);
            if (transferBtn.isVisible()) { transferBtn.setBounds (bar.removeFromRight (80)); bar.removeFromRight (6); }
            info.setBounds (bar);
        }

    private:
        static constexpr int barH = 44;

        void componentMovedOrResized (juce::Component& c, bool, bool resizedNow) override
        {
            if (resizedNow && &c == editor.get()) setSize (juce::jmax (560, c.getWidth()), c.getHeight() + barH);
        }

        void transfer()
        {
            if (session->running()) return;
            busyText = juce::String::fromUTF8 ("Aktarılıyor (gerçek zamanlı)…");
            transferred = false;
            juce::Component::SafePointer<Panel> safe (this);
            session->run (true, [safe] (juce::AudioBuffer<float>)
            {
                if (safe == nullptr) return;
                safe->busyText = {};
                safe->transferred = true;
                safe->update();
            });
            update();
        }

        void render (bool apply)
        {
            if (session->running()) return;
            if (onStopPreview) onStopPreview();
            busyText = apply ? juce::String::fromUTF8 ("Melodyne'in sesi yazılıyor…") : juce::String::fromUTF8 ("Önizleme hazırlanıyor…");
            juce::Component::SafePointer<Panel> safe (this);
            session->run (false, [safe, apply] (juce::AudioBuffer<float> out)
            {
                if (safe == nullptr) return;
                safe->busyText = {};
                safe->update();
                if (out.getNumSamples() == 0) return; // stopped
                if (apply) { if (safe->onApply) safe->onApply (std::move (out)); }
                else if (safe->onPreview) safe->onPreview (std::move (out), safe->rate);
            });
            update();
        }

        void timerCallback() override
        {
            update();
            repaint (getLocalBounds().removeFromBottom (barH));
        }

        void update()
        {
            const bool busy = session->running();
            juce::String text;
            if (busyText.isNotEmpty()) text = busyText + " " + juce::String (juce::roundToInt (session->progress.load() * 100.0f)) + " %";
            else if (mode == Session::Mode::starting) text = juce::String::fromUTF8 ("Melodyne açılıyor…");
           #if MS_ARA
            else if (mode == Session::Mode::ara)
                text = session->bridge->analysed.load() || session->bridge->progress.load() <= 0.0f
                           ? juce::String::fromUTF8 ("ARA: region Melodyne'de. Düzenle, sonra Uygula.")
                           : juce::String::fromUTF8 ("ARA: Melodyne analiz ediyor… ")
                                 + juce::String (juce::roundToInt (session->bridge->progress.load() * 100.0f)) + " %";
           #endif
            else if (! transferred)
                text = juce::String::fromUTF8 ("Transfer: Melodyne'de \"Transfer\"e bas, sonra Aktar.");
            else
                text = juce::String::fromUTF8 ("Aktarıldı. Düzenle, Dinle, sonra Uygula.");
            info.setText (text, juce::dontSendNotification);
            const bool ready = mode == Session::Mode::ara || (mode == Session::Mode::transfer && transferred);
            transferBtn.setEnabled (! busy && mode == Session::Mode::transfer);
            listenBtn.setEnabled (! busy && ready);
            applyBtn.setEnabled (! busy && ready);
            stopBtn.setEnabled (true);
        }

        std::shared_ptr<Session> session;
        double rate;
        Session::Mode mode = Session::Mode::starting;
        bool transferred = false;
        juce::String busyText;
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        juce::Label info;
        juce::TextButton transferBtn { "Aktar" }, listenBtn { "Dinle" }, stopBtn { "Durdur" },
                         applyBtn { "Uygula" }, closeBtn { "Kapat" };
    };

    class Window final : public juce::DocumentWindow
    {
    public:
        Window (const juce::String& title, Panel* panel) : DocumentWindow (title, juce::Colour (0xff1e1f22), closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (panel, true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        std::function<void()> onClose;
        void closeButtonPressed() override { if (onClose) onClose(); }
    };
}
