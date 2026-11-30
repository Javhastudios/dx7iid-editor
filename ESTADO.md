# Estado — dx7iid-editor (plugin)

> Actualizado: 30/11/2026. Para retomar: "lee el ESTADO.md de dx7iid-editor".

## Qué es

El editor web del Yamaha DX7IID (el HTML de las conversaciones "Editor SysEx Yamaha DX7IID" y
"Continuación del editor Yamaha DX7IID") convertido en plugin VST3/AU + app para Mac, para
abrirlo en Ableton y controlar el sinte mientras suena la producción.

- `web/dx7iid-editor.html` es el editor web **tal cual** (versión del 30/11/2026). Si el editor
  web cambia, basta con sustituir este archivo; las pruebas avisan si cambia algo que el plugin usa.
- `web/bridge.js` se inyecta en la página: Web MIDI simulado (los puertos los abre el plugin),
  diálogos de archivo de macOS, sincronía con los parámetros del DAW y estado en el proyecto.
- El plugin escribe directamente en el puerto MIDI del sinte porque Ableton no deja salir SysEx
  de los plugins. Va al ritmo del cable (0,32 ms por byte) y fusiona cambios repetidos.
- 227 parámetros automatizables: VCED (6 operadores + global), OPE (OP1–6 on/off), ACED (49) y
  PCED (27; FDMP y CSLD1/CSLD2/CSSW no se exponen porque el editor no los tiene).
- Notas de la pista → sinte por el puerto y canal OUT (casilla NOTES → SYNTH).
- Al abrir el proyecto puede mandar la voz guardada (volcado de voz + ACED + operadores apagados),
  casilla SEND VOICE ON LOAD.

## Compilación

Primera compilación correcta (todo en verde, incluido el editor real en macOS, pluginval y auval):
https://github.com/Javhastudios/dx7iid-editor/actions/runs/46488135739

Solo Mac (el usuario usa Mac). En Linux JUCE 8.0.10 no puede servir páginas grandes al navegador
integrado (fallo de JUCE con mensajes largos por la tubería), así que Linux solo se usa para las pruebas.

## Pendiente

1. **Probarlo con el sinte de verdad en Live** (nada de esto se ha podido probar con hardware):
   automatización de varios parámetros a la vez, notas, abrir proyecto con SEND VOICE ON LOAD.
2. Si el sinte se atasca con mucha automatización, ajustar el respiro entre mensajes
   (`MidiSender.h`: 1 ms tras cada mensaje corto, 25 ms tras volcados).
3. Fallo heredado del editor web: PEGR (Pitch EG Range) se guarda en `STATE.voice.PEGR` pero el
   volcado ACED lee `STATE.voice.aced.PEGR`, y al recibir el ACED del sinte no se actualizan los
   botones de PEGR. El plugin manda bien PEGR (desde el parámetro del DAW); arreglarlo en el HTML.
4. Lo que quedaba del editor web (algoritmos, Fractional Scaling, etc.) sigue igual que en las
   conversaciones del editor.
