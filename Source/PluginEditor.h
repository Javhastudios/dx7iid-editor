#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

// El editor es el mismo HTML de la versión web, dentro de un navegador integrado. Un pequeño
// script (web/bridge.js) sustituye a Web MIDI y a los diálogos de archivos del navegador, y
// mantiene sincronizados los parámetros del DAW con la interfaz.
class Dx7AudioProcessorEditor : public juce::AudioProcessorEditor,
                                private juce::Timer
{
public:
    explicit Dx7AudioProcessorEditor (Dx7AudioProcessor&);
    ~Dx7AudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void runScriptForTests (const juce::String& js) { if (browser != nullptr) browser->evaluateJavascript (js); }

private:
    class Browser : public juce::WebBrowserComponent
    {
    public:
        using juce::WebBrowserComponent::WebBrowserComponent;
        bool pageAboutToLoad (const juce::String& url) override;
        void newWindowAttemptingToLoad (const juce::String& url) override;
    };

    juce::WebBrowserComponent::Options makeOptions();
    std::optional<juce::WebBrowserComponent::Resource> provide (const juce::String& path);
    void timerCallback() override;
    void emit (const char* id, const juce::var& payload);

    void openFile (const juce::var& req);
    void saveFile (const juce::var& req);

    Dx7AudioProcessor& processor;
    std::unique_ptr<Browser> browser;
    std::unique_ptr<juce::FileChooser> chooser;
    bool ready = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Dx7AudioProcessorEditor)
};
