#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "RecipeImport.h"
#include "ToneRecommendation.h"
#include "VocalChainImport.h"

/**
 * Web-based UI: the actual interface (plugin browser, rack, presets, record &
 * suggest) is HTML/CSS/JS served from the Resources/webui folder (embedded
 * via BinaryData, no network access, no build step) and rendered in a
 * juce::WebBrowserComponent - real interactive web UI, but the plugin ships
 * as one self-contained binary with no external process/server.
 *
 * Everything the frontend can do goes through a small set of native
 * functions (withNativeFunction) that call straight into
 * GHSFXCompanionProcessor; async results and out-of-band events (a live
 * recording timer, toasts, import/analysis completion) go back to the page
 * via emitEventIfBrowserIsVisible(). See Resources/webui/app.js for the
 * matching frontend-side protocol.
 *
 * A hosted third-party plugin's own editor is a native juce::Component and
 * can't live inside the webview, so "Edit" opens it in its own native
 * juce::DocumentWindow instead.
 */
class GHSFXCompanionEditor : public juce::AudioProcessorEditor,
                              private juce::Timer
{
public:
    explicit GHSFXCompanionEditor(GHSFXCompanionProcessor&);
    ~GHSFXCompanionEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override; // 30 Hz: "rhLive" always, "toneCaptureTick" while recording

    std::optional<juce::WebBrowserComponent::Resource> getResource(const juce::String& url);

    juce::var handleGetState();
    juce::var handleSearchPlugins(const juce::Array<juce::var>& args);
    void handleLoadPluginIntoSlot(const juce::Array<juce::var>& args,
                                   juce::WebBrowserComponent::NativeFunctionCompletion completion);
    juce::var handleUnloadSlot(const juce::Array<juce::var>& args);
    juce::var handleMoveSlot(const juce::Array<juce::var>& args);
    juce::var handleToggleBypass(const juce::Array<juce::var>& args);
    juce::var handleToggleSlotMidi(const juce::Array<juce::var>& args);
    juce::var handleToggleSlotMidSide(const juce::Array<juce::var>& args);
    juce::var handleRefreshPluginScan();
    void handleSavePreset(const juce::Array<juce::var>& args,
                           juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleLoadPreset(const juce::Array<juce::var>& args,
                           juce::WebBrowserComponent::NativeFunctionCompletion completion);
    juce::var handleDeletePreset(const juce::Array<juce::var>& args);
    void handleImportRecipe();
    void handleImportVocalChainReference(juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleStartToneCapture();
    void handleStopToneCaptureAndAnalyze(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleOpenHostedEditor(const juce::Array<juce::var>& args);

    juce::var handleVzGetParams();
    void handleVzSetParam(const juce::Array<juce::var>& args);
    void handleVzMidiLearn(const juce::Array<juce::var>& args);
    void handleVzClearBinding(const juce::Array<juce::var>& args);
    void handleVzEnterFullscreen();
    void handleVzExitFullscreen();

    juce::var handleVcGetParams();
    void handleVcSetParam(const juce::Array<juce::var>& args);
    void handleVcSetTargetSlot(const juce::Array<juce::var>& args);

    void handleFlLoadFile(juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlPress(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlTurn(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlReverse(juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlSetPitch(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlSetFilter(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlBack(juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlHeart(juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlUnheart(const juce::Array<juce::var>& args);
    void handleFlLoadFromTray(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion);
    void handleFlExport(juce::WebBrowserComponent::NativeFunctionCompletion completion);

    const juce::PluginDescription* findKnownPluginByIdentifier(const juce::String& identifier);
    void emitToast(const juce::String& text, const juce::String& tone = "info");

    GHSFXCompanionProcessor& ghsProcessor;

    struct SinglePageBrowser : juce::WebBrowserComponent
    {
        using WebBrowserComponent::WebBrowserComponent;

        // We only ever navigate to our own embedded resource root - refuse
        // anything else (there are no external links in this UI, but a
        // right-click "reload"/history action on some backends could try).
        bool pageAboutToLoad(const juce::String& newURL) override
        {
            return newURL == getResourceProviderRoot();
        }
    };

    /** A DocumentWindow whose close button just runs a callback - used for a hosted plugin's own editor. */
    struct HostedEditorWindow : juce::DocumentWindow
    {
        HostedEditorWindow(const juce::String& name, std::function<void()> onClose)
            : juce::DocumentWindow(name, juce::Colours::black, juce::DocumentWindow::closeButton),
              closeCallback(std::move(onClose))
        {
        }

        void closeButtonPressed() override { closeCallback(); }

        std::function<void()> closeCallback;
    };

    /** Fullscreen pop-out for the Visuals tab: reparents the single existing
        webView (never owns it - setContentNonOwned) rather than running a
        second WebBrowserComponent. No title bar/close button by design (true
        fullscreen for a projector) - the only way out is an on-canvas button
        calling vzExitFullscreen. */
    struct VisualsWindow : juce::DocumentWindow
    {
        explicit VisualsWindow(std::function<void()> onClose)
            : juce::DocumentWindow("Visuals", juce::Colours::black, 0),
              closeCallback(std::move(onClose))
        {
        }

        void closeButtonPressed() override { closeCallback(); }

        std::function<void()> closeCallback;
    };

    // Built in the constructor body (not as a default member initialiser) since
    // its Options need lambdas capturing `this`, which isn't valid yet in an
    // in-class initialiser.
    std::unique_ptr<SinglePageBrowser> webView;

    std::unique_ptr<HostedEditorWindow> hostedEditorWindow;
    std::unique_ptr<VisualsWindow> visualsWindow;
    bool visualsFullscreen = false;

    /** Refreshed on construction and whenever the frontend asks for a rescan. */
    juce::Array<juce::PluginDescription> allScannedPlugins;

    std::unique_ptr<juce::FileChooser> recipeFileChooser;
    std::unique_ptr<juce::FileChooser> vocalChainFileChooser;
    std::unique_ptr<juce::FileChooser> flipFileChooser;
    std::unique_ptr<juce::FileChooser> riffFileChooser;
    std::unique_ptr<juce::FileChooser> studioFileChooser;
    std::unique_ptr<juce::FileChooser> chordFileChooser;
    int toneTickDivider = 0;
    int midiLinkTickDivider = 0;

    juce::WebBrowserComponent::Options& addRiffHouseFunctions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addStudioFunctions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addVisualsFunctions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addConsole1Functions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addVoiceFunctions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addFlipFunctions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addChordFunctions(juce::WebBrowserComponent::Options& options);
    juce::WebBrowserComponent::Options& addMidiLinkFunctions(juce::WebBrowserComponent::Options& options);
    juce::var handleMlGetState();
    juce::var handleChGetState();
    void handleChImportLibrary(juce::WebBrowserComponent::NativeFunctionCompletion completion);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GHSFXCompanionEditor)
};
