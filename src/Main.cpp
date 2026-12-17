#include "Mixer.h"
#include "BeatTests.h"

class App : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return APP_NAME; }
    const juce::String getApplicationVersion() override { return APP_VERSION; }

    void initialise (const juce::String& commandLine) override
    {
        const auto args = getCommandLineParameterArray();
        if (args.size() == 3 && args[0] == "--scan") // child process of the plugin scanner
        {
            juce::SystemStats::setApplicationCrashHandler ([] (void*) { std::_Exit (1); });
            scanChild (args[1].unquoted(), juce::File (args[2].unquoted()));
            quit();
            return;
        }

        if (sandbox::isWorkerCommandLine (commandLine)) // one sandboxed plug-in (Ayarlar > Plug-in'ler > korumalı mod)
        {
            crash::start (tr ("korumalı plug-in işlemi"));
            crash::setThreadRole ("arayüz (korumalı)");
            worker = std::make_unique<sandbox::Worker>();
            if (! worker->initialiseFromCommandLine (commandLine, sandbox::uid, 15000))
            {
                crash::step (crash::u8 ("Korumalı işlem ana programa bağlanamadı, kapanıyor"));
                std::_Exit (0);
            }
            crash::step (crash::u8 ("Korumalı işlem ana programa bağlandı"));
            return;
        }

        // every crash from here on goes into %APPDATA%/<APP_NAME>/crash.log with its stack trace and the last steps
        crash::start ("ana program");
        crash::setThreadRole ("arayüz");
        appDataFolder().getChildFile ("dumps").createDirectory(); // Windows Error Reporting puts its dumps here (Setup)
        crash::step (crash::u8 ("Program başladı: ") + juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName()
                     + "  " + juce::SystemStats::getOperatingSystemName());
        if (commandLine.contains ("--sandboxtest")) // the sandbox host starts from this folder and answers
        {
            juce::String result;
            const bool ok = sandbox::hostTest (result);
            std::printf ("%s\n", result.toRawUTF8());
            std::fflush (stdout);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }
        if (commandLine.contains ("--crashtest")) // checks that the crash report is written
        {
            crash::note ("--crashtest: bilerek çökertiliyor");
            crash::crashNow();
        }

        if (commandLine.contains ("--selftest"))
        {
            bool all = true;
            auto run = [&all] (const char* name, bool ok)
            {
                std::printf ("selftest %-8s %s\n", name, ok ? "ok" : "FAILED");
                all = all && ok;
            };
            run ("fonts", fontSelfTest());
            run ("clips", clipSelfTest());
            run ("engine", engineSelfTest());
            run ("project", projectSelfTest());
            run ("reverse", revSelfTest());
            run ("analysis", analysis::selfTest());
            run ("beat", BeatTest::run());
            run ("voice", voice::selfTest());
            run ("export", exportSelfTest());
            std::printf ("selftest melodyne %s\n", MS_ARA ? "ARA 2 host derlendi (ARA modu)" : "ARA SDK yok: yalnizca Transfer modu");
            if (const auto vst = juce::SystemStats::getEnvironmentVariable ("MS_TEST_VST3", {}); vst.isNotEmpty())
            {
                run ("sandbox", sandbox::selfTest (vst));
                run ("engine-sb", engineSandboxTest (vst));
            }
            std::fflush (stdout);
            setApplicationReturnValue (all ? 0 : 1);
            quit();
            return;
        }

        lang::english() = Prefs().english(); // Ayarlar > Genel > Dil (English after a restart)
        look = std::make_unique<DeskLook>(); // after JUCE is up, before any component
        juce::LookAndFeel::setDefaultLookAndFeel (look.get());
        window = std::make_unique<Window>();
    }

    void systemRequestedQuit() override
    {
        if (window == nullptr) quit();
        else window->mixer->guard ([this] { quit(); }); // asks about unsaved changes first
    }

    void shutdown() override
    {
        crash::note ("Program kapanıyor");
        window.reset();
        Toasts::shutdown();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        look.reset();
        Fonts::shutdown();
    }

private:
    struct Window : juce::DocumentWindow
    {
        Window() : DocumentWindow (APP_NAME, theme::bg, allButtons)
        {
            setUsingNativeTitleBar (true);
            if (const auto& logo = DeskLook::logoImage(); logo.isValid())
                setIcon (logo.rescaled (256, 256, juce::Graphics::highResamplingQuality)); // title bar / taskbar where the system takes it from the window
            mixer = new Mixer();
            setContentOwned (mixer, true);
            setMenuBar (mixer);
            setResizable (true, false);
            setResizeLimits (900, 600, 4000, 2400);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        ~Window() override { setMenuBar (nullptr); } // the menu bar must not outlive its model

        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

        Mixer* mixer = nullptr;
    };

    std::unique_ptr<sandbox::Worker> worker; // only in a sandbox process
    std::unique_ptr<DeskLook> look; // before window: outlives it
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (App)
