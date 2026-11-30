# DX7IID Editor (plugin)

Editor/controlador del Yamaha DX7IID como plugin VST3/AU (y app) para macOS. Es el mismo editor
web (`web/dx7iid-editor.html`, sin modificar) dentro del plugin, más:

- **MIDI directo**: el plugin abre el puerto del sinte por su cuenta, porque Ableton Live no deja
  salir SysEx de los plugins.
- **Automatización**: 227 parámetros del DAW (VCED, operadores ON/OFF, ACED y performance). Lo que
  se mueve en el editor se graba como automatización; lo que dibuja el DAW se manda al sinte como
  Parameter Change y se ve en el editor.
- **Notas de la pista** reenviadas al sinte por el puerto y canal OUT (opcional).
- **Proyecto**: guarda puertos, voz, librerías y estado del editor; al abrir puede mandar la voz al sinte.

## Cómo está hecho

| Archivo | Qué hace |
|---|---|
| `web/dx7iid-editor.html` | El editor web original, tal cual. |
| `web/bridge.js` | Puente que se inyecta en la página: Web MIDI simulado, diálogos de archivo nativos, sincronía con los parámetros del DAW y estado del proyecto. |
| `Source/Dx7Protocol.h` | Tabla de parámetros y mensajes SysEx (sin JUCE). |
| `Source/MidiSender.h` | Hilo que escribe en el puerto MIDI al ritmo del cable (31250 baudios), fusionando cambios repetidos. |
| `Source/PluginProcessor.*` | Parámetros, automatización, notas, estado. |
| `Source/PluginEditor.*` | Navegador integrado (WKWebView en Mac) con la página y el puente. |

## Pruebas (en GitHub Actions)

- `tests/protocol_check.mjs`: direcciones, rangos, valores iniciales y bytes de cada mensaje frente a las funciones del editor web.
- `tests/bridge_check.mjs`: el editor web completo con el puente en jsdom (puertos, faders, automatización, archivos, MIDI de entrada, estado).
- `tests/smoke.cpp`: el procesador (automatización → SysEx, fusión, OPE, notas, guardar/abrir proyecto).
- `tests/editor_test.cpp`: el editor real en el navegador de macOS.
- pluginval (VST3) y auval (AU).

Las descargas están en Actions → la ejecución → Artifacts. Instrucciones en `packaging/LEEME-Mac.txt`.
