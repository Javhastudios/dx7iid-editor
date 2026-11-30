// Protocolo SysEx del Yamaha DX7IID: tabla de parámetros automatizables y mensajes.
// Sin dependencias de JUCE (se compila también en las pruebas con g++ a secas).
//
// Todo sale del editor web (web/dx7iid-editor.html), que está comprobado contra el sinte:
//   - Parameter Change:  F0 43 1n 0ggggghh pp dd F7          (buildParamChangeSysEx)
//   - VCED (voz):        g=0, p lógico 0..154 (h = p>127), operadores en orden inverso
//                        (bloque 0 = OP6 ... bloque 5 = OP1), 145..154 = nombre
//   - OPE (operadores encendidos): g=0, h=1, p=27, bit5=OP1 ... bit0=OP6
//   - ACED (extra DX7II): g=6, h=0, p=0..38 y 64..73
//   - PCED (performance): g=6, h=1, p=0..30 (31..50 = nombre)
//   - Volcados: Voice Edit Buffer (formato 0x00, 155 bytes) y Supplement (0x05, 49 bytes)
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dx7
{

struct ParamDef
{
    std::string id;      // identificador estable para el DAW
    std::string name;    // nombre visible en el DAW
    int g = 0, h = 0, p = 0;
    int min = 0, max = 99, def = 0;
    int bit = -1;        // >= 0 solo para OPE: el parámetro es un bit del byte de datos
    std::vector<std::string> labels; // no vacío = parámetro de opciones
    enum class Fmt { plain, plusOne, offset, breakPoint } fmt = Fmt::plain;
    int offset = 0;      // para Fmt::offset (se muestra valor - offset, con signo)
};

inline int addrKey (int g, int h, int p) { return (g << 9) | (h << 7) | p; }

// p lógico de VCED -> (h, p) del mensaje
inline void vcedAddr (int logical, int& h, int& p)
{
    h = logical > 127 ? 1 : 0;
    p = logical > 127 ? logical - 128 : logical;
}

inline const char* const* opParamOrder()
{
    static const char* const k[] = { "R1","R2","R3","R4","L1","L2","L3","L4","BP","LD","RD","LC","RC","RS","AMS","TS","TL","PM","PC","PF","PD" };
    return k;
}

inline const char* const* globalParamOrder()
{
    static const char* const k[] = { "PR1","PR2","PR3","PR4","PL1","PL2","PL3","PL4","ALS","FBL","OPI",
                                     "LFS","LFD","LPMD","LAMD","LFKS","LFW","LPMS","TRNP" };
    return k;
}

inline std::vector<ParamDef> buildParamTable()
{
    std::vector<ParamDef> t;
    using Fmt = ParamDef::Fmt;

    auto add = [&t] (ParamDef d) { t.push_back (std::move (d)); };

    // ---------- Operadores (VCED) ----------
    struct OpInfo { const char* key; const char* name; int max; };
    static const OpInfo opInfo[21] = {
        { "R1", "EG Rate 1", 99 }, { "R2", "EG Rate 2", 99 }, { "R3", "EG Rate 3", 99 }, { "R4", "EG Rate 4", 99 },
        { "L1", "EG Level 1", 99 }, { "L2", "EG Level 2", 99 }, { "L3", "EG Level 3", 99 }, { "L4", "EG Level 4", 99 },
        { "BP", "Break Point", 99 }, { "LD", "Left Depth", 99 }, { "RD", "Right Depth", 99 },
        { "LC", "Left Curve", 3 }, { "RC", "Right Curve", 3 }, { "RS", "Rate Scaling", 7 },
        { "AMS", "Amp Mod Sens", 3 }, { "TS", "Velocity Sens", 7 }, { "TL", "Output Level", 99 },
        { "PM", "Freq Mode", 1 }, { "PC", "Freq Coarse", 31 }, { "PF", "Freq Fine", 99 }, { "PD", "Detune", 14 } };

    for (int op = 1; op <= 6; ++op)
    {
        const int hw = 6 - op; // bloque de bytes del operador (OP6 = 0 ... OP1 = 5)
        for (int i = 0; i < 21; ++i)
        {
            ParamDef d;
            d.id = "op" + std::to_string (op) + "_" + opInfo[i].key;
            d.name = "OP" + std::to_string (op) + " " + opInfo[i].name;
            vcedAddr (hw * 21 + i, d.h, d.p);
            d.min = 0; d.max = opInfo[i].max;
            const std::string k = opInfo[i].key;
            // valores de INIT VOICE (initVoice() del editor)
            if (k == "R1" || k == "R2" || k == "R3" || k == "R4") d.def = 99;
            if (k == "L1" || k == "L2" || k == "L3") d.def = 99;
            if (k == "BP") { d.def = 39; d.fmt = Fmt::breakPoint; }
            if (k == "TL") d.def = (op == 1 ? 0 : 99);
            if (k == "PC") d.def = 1;
            if (k == "PD") { d.def = 7; d.fmt = Fmt::offset; d.offset = 7; }
            if (k == "LC" || k == "RC") d.labels = { "-LIN", "-EXP", "+EXP", "+LIN" };
            if (k == "PM") d.labels = { "RATIO", "FIXED" };
            add (d);
        }
    }

    // ---------- Global de la voz (VCED 126..144) ----------
    struct GInfo { const char* key; const char* name; int max; int def; };
    static const GInfo gInfo[19] = {
        { "PR1", "Pitch EG Rate 1", 99, 99 }, { "PR2", "Pitch EG Rate 2", 99, 99 },
        { "PR3", "Pitch EG Rate 3", 99, 99 }, { "PR4", "Pitch EG Rate 4", 99, 99 },
        { "PL1", "Pitch EG Level 1", 99, 50 }, { "PL2", "Pitch EG Level 2", 99, 50 },
        { "PL3", "Pitch EG Level 3", 99, 50 }, { "PL4", "Pitch EG Level 4", 99, 50 },
        { "ALS", "Algorithm", 31, 0 }, { "FBL", "Feedback", 7, 0 }, { "OPI", "Osc Key Sync", 1, 1 },
        { "LFS", "LFO Speed", 99, 35 }, { "LFD", "LFO Delay", 99, 0 }, { "LPMD", "LFO Pitch Mod Depth", 99, 0 },
        { "LAMD", "LFO Amp Mod Depth", 99, 0 }, { "LFKS", "LFO Key Sync", 1, 1 }, { "LFW", "LFO Wave", 5, 0 },
        { "LPMS", "Pitch Mod Sens", 7, 3 }, { "TRNP", "Transpose", 48, 24 } };

    for (int i = 0; i < 19; ++i)
    {
        ParamDef d;
        d.id = gInfo[i].key;
        d.name = gInfo[i].name;
        vcedAddr (126 + i, d.h, d.p);
        d.max = gInfo[i].max; d.def = gInfo[i].def;
        const std::string k = gInfo[i].key;
        if (k == "ALS") d.fmt = Fmt::plusOne;
        if (k == "OPI" || k == "LFKS") d.labels = { "OFF", "ON" };
        if (k == "LFW") d.labels = { "TRI", "SAW DOWN", "SAW UP", "SQUARE", "SINE", "S&H" };
        if (k == "TRNP") { d.fmt = Fmt::offset; d.offset = 24; }
        add (d);
    }

    // ---------- OPE: operador encendido/apagado (un bit cada uno) ----------
    for (int op = 1; op <= 6; ++op)
    {
        ParamDef d;
        d.id = "op" + std::to_string (op) + "_ON";
        d.name = "OP" + std::to_string (op) + " On";
        d.g = 0; d.h = 1; d.p = 27;
        d.min = 0; d.max = 1; d.def = 1;
        d.bit = 6 - op;
        d.labels = { "OFF", "ON" };
        add (d);
    }

    // ---------- ACED (g=6, h=0) ----------
    for (int op = 1; op <= 6; ++op)
    {
        ParamDef d;
        d.id = "op" + std::to_string (op) + "_SCM";
        d.name = "OP" + std::to_string (op) + " Scaling Mode";
        d.g = 6; d.h = 0; d.p = 6 - op; // p=0 OP6 ... p=5 OP1
        d.max = 1; d.labels = { "NORMAL", "FRACTIONAL" };
        add (d);
    }
    for (int op = 1; op <= 6; ++op)
    {
        ParamDef d;
        d.id = "op" + std::to_string (op) + "_AMS2";
        d.name = "OP" + std::to_string (op) + " Amp Mod Sens Ext";
        d.g = 6; d.h = 0; d.p = 12 - op; // p=6 OP6 ... p=11 OP1
        d.max = 7;
        add (d);
    }

    struct AInfo { const char* key; const char* name; int p; int max; int def; std::vector<std::string> labels; };
    const std::vector<AInfo> aInfo = {
        { "PEGR", "Pitch EG Range", 12, 3, 0, { "8 OCT", "4 OCT", "1 OCT", "1/2 OCT" } },
        { "LTRG", "LFO Key Trigger", 13, 1, 0, { "SINGLE", "MULTI" } },
        { "VPSW", "Pitch EG by Velocity", 14, 1, 0, { "OFF", "ON" } },
        { "PMOD", "Voice Mode", 15, 3, 0, { "POLY", "MONO", "POLY UNISON", "MONO UNISON" } },
        { "PBR", "Pitch Bend Range", 16, 12, 2, {} },
        { "PBS", "Pitch Bend Step", 17, 12, 0, {} },
        { "PBM", "Pitch Bend Mode", 18, 2, 0, { "NORMAL", "LOW NOTE", "HIGH NOTE" } },
        { "RNDP", "Random Pitch", 19, 7, 0, {} },
        { "PORM", "Portamento Mode", 20, 1, 0, { "RETAIN/FOLLOW", "FULL TIME" } },
        { "PQNT", "Portamento Step", 21, 12, 0, {} },
        { "POS", "Portamento Time", 22, 99, 0, {} },
        { "MWPM", "Mod Wheel Pitch Mod", 23, 99, 0, {} },
        { "MWAM", "Mod Wheel Amp Mod", 24, 99, 0, {} },
        { "MWEB", "Mod Wheel EG Bias", 25, 99, 0, {} },
        { "FC1PM", "Foot Ctrl 1 Pitch Mod", 26, 99, 0, {} },
        { "FC1AM", "Foot Ctrl 1 Amp Mod", 27, 99, 0, {} },
        { "FC1EB", "Foot Ctrl 1 EG Bias", 28, 99, 0, {} },
        { "FC1VL", "Foot Ctrl 1 Volume", 29, 99, 0, {} },
        { "BCPM", "Breath Pitch Mod", 30, 99, 0, {} },
        { "BCAM", "Breath Amp Mod", 31, 99, 0, {} },
        { "BCEB", "Breath EG Bias", 32, 99, 0, {} },
        { "BCPB", "Breath Pitch Bias", 33, 100, 50, {} },
        { "ATPM", "Aftertouch Pitch Mod", 34, 99, 0, {} },
        { "ATAM", "Aftertouch Amp Mod", 35, 99, 0, {} },
        { "ATEB", "Aftertouch EG Bias", 36, 99, 0, {} },
        { "ATPB", "Aftertouch Pitch Bias", 37, 100, 50, {} },
        { "PGRS", "Pitch EG Rate Scaling", 38, 7, 0, {} },
        { "FC2PM", "Foot Ctrl 2 Pitch Mod", 64, 99, 0, {} },
        { "FC2AM", "Foot Ctrl 2 Amp Mod", 65, 99, 0, {} },
        { "FC2EB", "Foot Ctrl 2 EG Bias", 66, 99, 0, {} },
        { "FC2VL", "Foot Ctrl 2 Volume", 67, 99, 0, {} },
        { "MCPM", "MIDI Ctrl Pitch Mod", 68, 99, 0, {} },
        { "MCAM", "MIDI Ctrl Amp Mod", 69, 99, 0, {} },
        { "MCEB", "MIDI Ctrl EG Bias", 70, 99, 0, {} },
        { "MCVL", "MIDI Ctrl Volume", 71, 99, 0, {} },
        { "UDTN", "Unison Detune", 72, 7, 0, {} },
        { "FCCS1", "Foot Ctrl 1 as CS1", 73, 1, 0, { "OFF", "ON" } } };

    for (const auto& a : aInfo)
    {
        ParamDef d;
        d.id = std::string ("aced_") + a.key;
        d.name = a.name;
        d.g = 6; d.h = 0; d.p = a.p;
        d.max = a.max; d.def = a.def; d.labels = a.labels;
        add (d);
    }

    // ---------- PCED: performance (g=6, h=1) ----------
    // FDMP (8), CSLD1/CSLD2/CSSW (17-19) no tienen control en el editor: no se exponen.
    const std::vector<AInfo> pInfo = {
        { "PLMD", "Perf Mode", 0, 2, 0, { "SINGLE", "DUAL", "SPLIT" } },
        { "VNMA", "Perf Voice A", 1, 127, 0, {} },
        { "VNMB", "Perf Voice B", 2, 127, 0, {} },
        { "MCTB", "Micro Tuning Table", 3, 12, 0, {} },
        { "MCKY", "Micro Tuning Key", 4, 11, 0, {} },
        { "MCSW", "Micro Tuning Switch", 5, 3, 0, { "OFF", "A ON", "B ON", "A+B ON" } },
        { "DDTN", "Dual Detune", 6, 7, 0, {} },
        { "SPPT", "Split Point", 7, 127, 60, {} },
        { "SFSW", "Sustain Foot Sw", 9, 3, 3, { "OFF", "A ON", "B ON", "A+B ON" } },
        { "FSAS", "Foot Sw Assign", 10, 3, 1, { "SUSTAIN", "PORTAMENTO", "KEY HOLD", "SOFT" } },
        { "FSW", "Foot Sw", 11, 3, 3, { "OFF", "A ON", "B ON", "A+B ON" } },
        { "SPRNG", "Soft Pedal Range", 12, 7, 0, {} },
        { "NSFTA", "Note Shift A", 13, 48, 24, {} },
        { "NSFTB", "Note Shift B", 14, 48, 24, {} },
        { "BLNC", "Volume Balance", 15, 100, 50, {} },
        { "TVLM", "Total Volume", 16, 99, 99, {} },
        { "PNMD", "Pan Mode", 20, 3, 1, { "MIX", "ON-ON", "ON-OFF", "OFF-ON" } },
        { "PANRNG", "Pan Range", 21, 99, 0, {} },
        { "PANASN", "Pan Assign", 22, 2, 0, { "LFO", "VELOCITY", "KEY#" } },
        { "PNEGR1", "Pan EG Rate 1", 23, 99, 99, {} },
        { "PNEGR2", "Pan EG Rate 2", 24, 99, 99, {} },
        { "PNEGR3", "Pan EG Rate 3", 25, 99, 99, {} },
        { "PNEGR4", "Pan EG Rate 4", 26, 99, 99, {} },
        { "PNEGL1", "Pan EG Level 1", 27, 99, 50, {} },
        { "PNEGL2", "Pan EG Level 2", 28, 99, 50, {} },
        { "PNEGL3", "Pan EG Level 3", 29, 99, 50, {} },
        { "PNEGL4", "Pan EG Level 4", 30, 99, 50, {} } };

    for (const auto& a : pInfo)
    {
        ParamDef d;
        d.id = std::string ("perf_") + a.key;
        d.name = a.name;
        d.g = 6; d.h = 1; d.p = a.p;
        d.max = a.max; d.def = a.def; d.labels = a.labels;
        const std::string k = a.key;
        if (k == "NSFTA" || k == "NSFTB") { d.fmt = ParamDef::Fmt::offset; d.offset = 24; }
        if (k == "BLNC") { d.fmt = ParamDef::Fmt::offset; d.offset = 50; }
        if (k == "VNMA" || k == "VNMB") d.fmt = ParamDef::Fmt::plusOne;
        add (d);
    }

    return t;
}

inline std::string formatValue (const ParamDef& d, int v)
{
    if (! d.labels.empty())
        return (v >= 0 && v < (int) d.labels.size()) ? d.labels[(size_t) v] : std::to_string (v);

    switch (d.fmt)
    {
        case ParamDef::Fmt::plusOne: return std::to_string (v + 1);
        case ParamDef::Fmt::offset:
        {
            const int s = v - d.offset;
            return (s > 0 ? "+" : "") + std::to_string (s);
        }
        case ParamDef::Fmt::breakPoint:
        {
            // 0 = A-1 ... 99 = C8 (convención DX7, igual que BP_NOTE_NAMES del editor)
            static const char* names[] = { "A","A#","B","C","C#","D","D#","E","F","F#","G","G#" };
            const int octave = (v + 9) / 12;
            return std::string (names[v % 12]) + std::to_string (octave);
        }
        case ParamDef::Fmt::plain: break;
    }
    return std::to_string (v);
}

//============================================================================== mensajes
inline uint8_t yamahaChecksum (const uint8_t* data, size_t n)
{
    int s = 0;
    for (size_t i = 0; i < n; ++i)
        s = (s + data[i]) & 0x7F;
    return (uint8_t) ((-s) & 0x7F);
}

inline std::vector<uint8_t> paramChange (int deviceNumber, int g, int h, int p, int value)
{
    const uint8_t gh = (uint8_t) ((((g & 0x1F) << 2) | (h & 0x03)) & 0x7F);
    return { 0xF0, 0x43, (uint8_t) (0x10 | (deviceNumber & 0x0F)), gh,
             (uint8_t) (p & 0x7F), (uint8_t) (value & 0x7F), 0xF7 };
}

struct ParsedParamChange { int g = 0, h = 0, p = 0, value = 0; };

inline bool parseParamChange (const uint8_t* b, size_t n, ParsedParamChange& out)
{
    if (n != 7 || b[0] != 0xF0 || b[1] != 0x43 || (b[2] & 0xF0) != 0x10 || b[6] != 0xF7)
        return false;
    if (b[3] == 0x1B) // "switch remote" (botones del panel), no es un parámetro
        return false;
    out.g = (b[3] >> 2) & 0x1F;
    out.h = b[3] & 0x03;
    out.p = b[4] & 0x7F;
    out.value = b[5] & 0x7F;
    return true;
}

inline std::vector<uint8_t> wrapBulk (int deviceNumber, uint8_t format, const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> m { 0xF0, 0x43, (uint8_t) (deviceNumber & 0x0F), format,
                             (uint8_t) ((data.size() >> 7) & 0x7F), (uint8_t) (data.size() & 0x7F) };
    m.insert (m.end(), data.begin(), data.end());
    m.push_back (yamahaChecksum (data.data(), data.size()));
    m.push_back (0xF7);
    return m;
}

// Voice Edit Buffer (VCED, 155 bytes): los datos son exactamente los p lógicos 0..144 + nombre.
// valueAt(g, h, p) devuelve el valor actual de esa dirección.
template <typename ValueAt>
std::vector<uint8_t> voiceEditBufferDump (int deviceNumber, ValueAt valueAt, const std::string& name)
{
    std::vector<uint8_t> data;
    for (int logical = 0; logical < 145; ++logical)
    {
        int h, p;
        vcedAddr (logical, h, p);
        data.push_back ((uint8_t) (valueAt (0, h, p) & 0x7F));
    }
    std::string n = name;
    n.resize (10, ' ');
    for (int i = 0; i < 10; ++i)
        data.push_back ((uint8_t) (n[(size_t) i] & 0x7F));
    return wrapBulk (deviceNumber, 0x00, data);
}

// Supplement Edit Buffer (ACED, 49 bytes): p 0..38 y 64..73 en orden.
template <typename ValueAt>
std::vector<uint8_t> supplementEditBufferDump (int deviceNumber, ValueAt valueAt)
{
    std::vector<uint8_t> data;
    for (int p = 0; p <= 38; ++p) data.push_back ((uint8_t) (valueAt (6, 0, p) & 0x7F));
    for (int p = 64; p <= 73; ++p) data.push_back ((uint8_t) (valueAt (6, 0, p) & 0x7F));
    return wrapBulk (deviceNumber, 0x05, data);
}

} // namespace dx7
