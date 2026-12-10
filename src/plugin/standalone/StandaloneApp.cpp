// The Standalone app of Badoom (PLAN v3.1 C13, decision 16): our own JUCEApplication instead of the JUCE default
// StandaloneFilterApp, so the window has no system title bar. Built only into Badoom_Standalone, with
// JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1 (CMakeLists.txt): juce_audio_plugin_client_Standalone.cpp then skips its own
// app class and calls juce_CreateApplication() below; main() stays the JUCE one.
//
// What the default app did and this one keeps: the StandalonePluginHolder (the processor, the audio device manager, the
// state saved in ~/Library/Application Support/Badoom.settings, the same file as before), the window position in the
// settings ("windowX" / "windowY"), quit saves the plugin state.
// What changes: a borderless window (no title bar, no Options button, no "audio input is muted" strip); the editor fills
// it. The window actions live in the logo line of the editor (WindowChrome, wired here): close = quit, minimise, default
// size, the gear = the JUCE audio device and MIDI dialog. The holder gets 0 inputs / 2 outputs: Badoom is a synth, no
// audio input is opened (no microphone permission prompt). The window is resized only by the editor's own corner.
#include <memory>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <juce_audio_plugin_client/detail/juce_CreatePluginFilter.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#include "plugin/ui/Editor.h"
#include "plugin/ui/WindowChrome.h"

namespace bd::plugin::standalone
{

namespace
{

// The window: a DocumentWindow with no title bar at all and the editor as its content.
class MainWindow final : public juce::DocumentWindow
{
public:
    MainWindow (const juce::String& name, juce::StandalonePluginHolder& holder)
        : juce::DocumentWindow (name, juce::Colours::black, 0, true),
          holder_ (holder)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setDropShadowEnabled (true);
        setResizable (false, false);   // the editor's corner resizes it; the window follows its content

        auto* p = holder_.processor.get();
        editor_.reset (p->hasEditor() ? p->createEditorAndMakeActive() : new juce::GenericAudioProcessorEditor (*p));
        setContentNonOwned (editor_.get(), true);

        if (auto* chrome = ui::WindowChrome::findIn (*editor_))
        {
            ui::WindowChrome::Callbacks cb;
            cb.close = [] {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            };
            cb.minimise = [this] { setMinimised (true); };
            cb.defaultSize = [this] {
                if (editor_ != nullptr)
                    editor_->setSize (ui::Editor::kDefaultW, ui::Editor::kDefaultH);
            };
            cb.settings = [this] { holder_.showAudioSettingsDialog(); };
            chrome->setOnWindow (std::move (cb));
        }

        setBounds (startBounds());
    }

    ~MainWindow() override
    {
        if (auto* props = holder_.settings.get())
        {
            props->setValue ("windowX", getX());
            props->setValue ("windowY", getY());
        }
        clearContentComponent();
        if (editor_ != nullptr)
        {
            holder_.processor->editorBeingDeleted (editor_.get());
            editor_ = nullptr;
        }
    }

    // No title bar, but the window can still be minimised (NSWindowStyleMaskMiniaturizable) and closed by the system.
    int getDesktopWindowStyleFlags() const override
    {
        return juce::DocumentWindow::getDesktopWindowStyleFlags()
             | juce::ComponentPeer::windowHasMinimiseButton
             | juce::ComponentPeer::windowHasCloseButton;
    }

    void closeButtonPressed() override
    {
        if (auto* app = juce::JUCEApplicationBase::getInstance())
            app->systemRequestedQuit();
    }

private:
    // The saved position (kept on the screen it was on), else the middle of the main display (as the JUCE window).
    juce::Rectangle<int> startBounds() const
    {
        const int w = getWidth(), h = getHeight();
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        if (displays.displays.isEmpty())
            return { w, h };
        if (auto* props = holder_.settings.get())
        {
            constexpr int unset = -100;
            const int x = props->getIntValue ("windowX", unset), y = props->getIntValue ("windowY", unset);
            if (x != unset && y != unset)
            {
                const auto area = displays.getDisplayForRect ({ x, y, w, h })->userBounds.toNearestInt();
                return { juce::jlimit (area.getX(), juce::jmax (area.getX(), area.getRight() - w), x),
                         juce::jlimit (area.getY(), juce::jmax (area.getY(), area.getBottom() - h), y), w, h };
            }
        }
        const auto area = displays.getPrimaryDisplay()->userBounds.toNearestInt();
        return { area.getCentreX() - w / 2, area.getCentreY() - h / 2, w, h };
    }

    juce::StandalonePluginHolder& holder_;
    std::unique_ptr<juce::AudioProcessorEditor> editor_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};

class App final : public juce::JUCEApplication
{
public:
    App()
    {
        // The same settings file as the JUCE default app (juce_audio_plugin_client_Standalone.cpp:69-81).
        juce::PropertiesFile::Options options;
        options.applicationName     = juce::CharPointer_UTF8 (JucePlugin_Name);
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        options.folderName          = "";
        props_.setStorageParameters (options);
    }

    const juce::String getApplicationName() override           { return juce::CharPointer_UTF8 (JucePlugin_Name); }
    const juce::String getApplicationVersion() override        { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override                 { return true; }
    void anotherInstanceStarted (const juce::String&) override {}

    void initialise (const juce::String&) override
    {
        // Badoom is a synth: no audio input (0 in, 2 out), MIDI devices are opened from the settings dialog.
        const juce::StandalonePluginHolder::PluginInOuts io[] { { 0, 2 } };
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channels (io, 1);
        holder_ = std::make_unique<juce::StandalonePluginHolder> (props_.getUserSettings(), false, juce::String {},
                                                                  nullptr, channels, false);

        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
            return;   // no screen: the holder plays, there is no window (as the JUCE app)

        window_ = std::make_unique<MainWindow> (getApplicationName(), *holder_);
        window_->setVisible (true);
    }

    void shutdown() override
    {
        window_ = nullptr;
        holder_ = nullptr;
        props_.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (holder_ != nullptr)
            holder_->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            juce::Timer::callAfterDelay (100, [] {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            });
            return;
        }
        quit();
    }

private:
    juce::ApplicationProperties props_;
    std::unique_ptr<juce::StandalonePluginHolder> holder_;
    std::unique_ptr<MainWindow> window_;
};

} // namespace

} // namespace bd::plugin::standalone

// Called by juce_audio_plugin_client_Standalone.cpp (JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP).
juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication()
{
    return new bd::plugin::standalone::App();
}
