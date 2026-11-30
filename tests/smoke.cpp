// Prueba del procesador sin DAW ni sinte: lo que saldría por el puerto MIDI se captura.
#include "test_helpers.h"

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::cout << "Automatización del DAW -> sinte" << std::endl;
    Dx7AudioProcessor proc;
    Capture cap;
    cap.attach (proc);
    proc.handleConfig (config ("DX7-OUT", 2, 5));
    proc.prepareToPlay (48000.0, 512);

    check (proc.getDefs().size() == 227, "227 parámetros para el DAW");

    setHost (proc, "op1_TL", 63);
    settle();
    auto m = cap.take();
    check (m.size() == 1 && m[0].first == "DX7-OUT" && m[0].second == pcFor (proc, "op1_TL", 2, 63),
           "cambiar OP1 Output Level en el DAW manda un Parameter Change al puerto del sinte");

    // un barrido rápido: se fusiona y el último valor es el bueno
    for (int v = 0; v <= 99; ++v)
        setHost (proc, "LFS", v);
    settle (400);
    m = cap.take();
    check (! m.empty() && m.size() < 100 && m.back().second == pcFor (proc, "LFS", 2, 99),
           std::string ("un barrido de 100 valores se fusiona (") + std::to_string (m.size()) + " mensajes) y acaba en el último valor");

    setHost (proc, "op3_ON", 0);
    settle();
    m = cap.take();
    check (m.size() == 1 && m[0].second == dx7::paramChange (2, 0, 1, 27, 63 & ~(1 << 3)),
           "apagar OP3 manda la máscara de operadores (g=0 h=1 p=27)");

    setHost (proc, "perf_NSFTA", 30);
    setHost (proc, "aced_PBR", 7);
    settle();
    m = cap.take();
    check (m.size() == 2, "parámetros de performance y ACED también salen");

    std::cout << "Editor -> plugin" << std::endl;
    const auto fromUI = pcFor (proc, "op4_R2", 2, 12);
    proc.handleMidiOutFromUI ("DX7-OUT", fromUI);
    settle();
    m = cap.take();
    check (m.size() == 1 && m[0].second == fromUI, "un fader del editor sale una sola vez (no se duplica)");
    check (proc.getValue (indexOf (proc, "op4_R2")) == 12 && juce::roundToInt (param (proc, "op4_R2")->convertFrom0to1 (param (proc, "op4_R2")->getValue())) == 12,
           "y el parámetro del DAW se actualiza (se puede grabar como automatización)");

    proc.handleMidiOutFromUI ("DX7-OUT", dx7::paramChange (2, 0, 1, 27, 63 & ~(1 << 0))); // OP6 apagado
    settle();
    cap.take();
    check (proc.getValue (indexOf (proc, "op6_ON")) == 0 && proc.getValue (indexOf (proc, "op3_ON")) == 1,
           "el botón ON/OFF del editor actualiza los 6 operadores del DAW");

    std::vector<uint8_t> sw { 0xF0, 0x43, 0x12, 0x1B, 36, 127, 0xF7 };
    proc.handleMidiOutFromUI ("DX7-OUT", sw);
    settle();
    m = cap.take();
    check (m.size() == 1 && m[0].second == sw, "los botones del panel (switch remote) pasan tal cual");

    juce::Array<juce::var> snap;
    const auto& tlDef = proc.getDefs()[(size_t) indexOf (proc, "op2_TL")];
    snap.add (juce::Array<juce::var> { tlDef.g, tlDef.h, tlDef.p, 44 });
    proc.handleSnapshot (snap, "MI VOZ");
    settle();
    m = cap.take();
    check (m.empty() && proc.getValue (indexOf (proc, "op2_TL")) == 44, "cargar una voz entera en el editor actualiza el DAW sin mandar nada");

    // nombre de la voz escrito en el editor (p lógico 145..154)
    for (int i = 0; i < 10; ++i)
    {
        const char* nm = "BRASS 1   ";
        int h, p;
        dx7::vcedAddr (145 + i, h, p);
        proc.handleMidiOutFromUI ("DX7-OUT", dx7::paramChange (2, 0, h, p, nm[i]));
    }
    settle();
    cap.take();
    check (proc.getVoiceName() == "BRASS 1   ", "el nombre escrito en el editor se guarda");

    std::cout << "Notas de la pista -> sinte" << std::endl;
    juce::AudioBuffer<float> audio (2, 512);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 10);
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, 64), 20);
    midi.addEvent (juce::MidiMessage::noteOff (1, 60), 400);
    proc.processBlock (audio, midi);
    settle();
    m = cap.take();
    check (m.size() == 3 && m[0].second == std::vector<uint8_t> { 0x95, 60, 100 } && m[1].second[0] == 0xB5,
           "las notas y controles de la pista salen por el canal OUT (6)");
    check (audio.getMagnitude (0, 512) == 0.0f, "el plugin no suena por sí mismo (silencio)");

    auto* off = new juce::DynamicObject();
    off->setProperty ("forwardNotes", false);
    proc.handleOptions (juce::var (off));
    midi.addEvent (juce::MidiMessage::noteOn (1, 62, (juce::uint8) 90), 0);
    proc.processBlock (audio, midi);
    settle();
    check (cap.take().empty(), "con NOTES -> SYNTH apagado no se reenvían");

    std::cout << "Guardar y abrir el proyecto" << std::endl;
    proc.handleState ("{\"v\":1,\"library\":[]}");
    juce::MemoryBlock saved;
    proc.getStateInformation (saved);

    Dx7AudioProcessor proc2;
    Capture cap2;
    cap2.attach (proc2);
    proc2.setStateInformation (saved.getData(), (int) saved.getSize());
    settle (300);
    auto r = cap2.take();

    check (proc2.getValue (indexOf (proc2, "op1_TL")) == 63 && proc2.getValue (indexOf (proc2, "op4_R2")) == 12
               && proc2.getValue (indexOf (proc2, "op6_ON")) == 0,
           "los parámetros vuelven");
    check (proc2.getJsState() == "{\"v\":1,\"library\":[]}" && proc2.getVoiceName() == "BRASS 1   ", "el estado del editor y el nombre vuelven");

    auto value = [&proc2] (int g, int h, int p) { return proc2.valueAt (g, h, p); };
    const auto voiceDump = dx7::voiceEditBufferDump (2, value, "BRASS 1   ");
    const auto suppDump = dx7::supplementEditBufferDump (2, value);
    check (r.size() == 3 && r[0].first == "DX7-OUT" && r[0].second == voiceDump && r[1].second == suppDump
               && r[2].second == dx7::paramChange (2, 0, 1, 27, 63 & ~(1 << 0)),
           "al abrir, la voz guardada se manda entera al sinte (volcado + ACED + operadores apagados) y nada más");
    check (voiceDump.size() == 163 && suppDump.size() == 57, "tamaños de volcado correctos (163 y 57 bytes)");

    setHost (proc2, "op5_PF", 3);
    settle();
    check (cap2.take().size() == 1, "después de abrir, la automatización sigue saliendo");

    std::cout << (failures == 0 ? "\nTodo bien." : "\nHay fallos.") << std::endl;
    return failures == 0 ? 0 : 1;
}
