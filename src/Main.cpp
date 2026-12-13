#include "Mixer.h"

class App : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "MixDesk"; }
    const juce::String getApplicationVersion() override { return "0.2.0"; }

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

        if (commandLine.contains ("--selftest"))
        {
            setApplicationReturnValue (engineSelfTest() && projectSelfTest() && revSelfTest() ? 0 : 1);
            quit();
            return;
        }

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
        window.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        look.reset();
    }

private:
    struct Window : juce::DocumentWindow
    {
        Window() : DocumentWindow ("MixDesk", theme::bg, allButtons)
        {
            setUsingNativeTitleBar (true);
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

    std::unique_ptr<DeskLook> look; // before window: outlives it
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (App)
