// Abre el editor de verdad (navegador WebKit, el mismo motor que usa el plugin en Mac) con el
// procesador, y comprueba el viaje completo: página + puente + plugin.
// Es una app de JUCE porque en Linux el navegador vive en un proceso hijo que relanza la app.
#include "test_helpers.h"
#include "PluginEditor.h"

// Abre el editor de verdad (WebKit, el mismo motor que en Mac) y comprueba el viaje completo.
static int editorTest()
{
    std::cout << "Editor real (WebKit)" << std::endl;
    Dx7AudioProcessor::fakePortsForTests = true;
    Dx7AudioProcessor proc;
    Capture cap;
    cap.attach (proc);

    std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
    ed->setVisible (true);
    ed->addToDesktop (juce::ComponentPeer::windowHasTitleBar);

    auto waitFor = [] (std::function<bool()> cond, int ms)
    {
        for (int t = 0; t < ms && ! cond(); t += 100)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        return cond();
    };
    auto jsVoice = [&proc]() { return juce::JSON::parse (proc.getJsState()).getProperty ("voice", {}); };

    check (waitFor ([&] { return proc.getJsState().isNotEmpty(); }, 20000), "la página carga y el editor guarda su estado en el plugin");
    check (jsVoice().getProperty ("name", "").toString() == "INIT VOICE", "el editor arranca con INIT VOICE");
    check (waitFor ([&] { return proc.getSender().getSynthPort() == "TEST-OUT"; }, 3000), "el editor elige el puerto de salida y se lo dice al plugin");

    setHost (proc, "op1_TL", 37);
    check (waitFor ([&] { return (int) jsVoice().getProperty ("op1", {}).getProperty ("TL", -1) == 37; }, 4000),
           "un cambio del DAW llega a la interfaz");
    cap.take();

    auto* editor = dynamic_cast<Dx7AudioProcessorEditor*> (ed.get());
    editor->runScriptForTests ("var e=document.getElementById('op2TL'); e.value='21'; e.dispatchEvent(new Event('input'));");
    const auto want = pcFor (proc, "op2_TL", 0, 21);
    bool seen = false;
    waitFor ([&] { for (auto& m : cap.take()) if (m.first == "TEST-OUT" && m.second == want) seen = true; return seen; }, 3000);
    check (seen, "mover un fader en la interfaz manda el SysEx al puerto del sinte");
    check (proc.getValue (indexOf (proc, "op2_TL")) == 21, "y mueve el parámetro del DAW");

    ed.reset();
    juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
    std::cout << (failures == 0 ? "\nTodo bien." : "\nHay fallos.") << std::endl;
    return failures == 0 ? 0 : 1;
}


class EditorTestApp : public juce::JUCEApplicationBase
{
public:
    const juce::String getApplicationName() override { return "dx7_editor_test"; }
    const juce::String getApplicationVersion() override { return "1.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void anotherInstanceStarted (const juce::String&) override {}
    void suspended() override {}
    void resumed() override {}
    void systemRequestedQuit() override { quit(); }
    void unhandledException (const std::exception*, const juce::String&, int) override {}
    void shutdown() override {}

    void initialise (const juce::String&) override
    {
        juce::MessageManager::callAsync ([this]
        {
            setApplicationReturnValue (editorTest());
            quit();
        });
    }
};

START_JUCE_APPLICATION (EditorTestApp)
