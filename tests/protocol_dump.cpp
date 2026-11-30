// Saca en texto lo que genera Dx7Protocol.h, para compararlo con el editor web (tests/protocol_check.mjs).
//   protocol_dump table            -> tabla de parámetros en JSON
//   protocol_dump dumps <archivo>  -> lee "name XXXX" y líneas "g h p v"; escribe en hex:
//                                     "voice ..." , "supp ..." y "pc g h p v ..." por línea
#include "Dx7Protocol.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

static std::string hex (const std::vector<uint8_t>& b)
{
    std::string s;
    char buf[4];
    for (size_t i = 0; i < b.size(); ++i)
    {
        std::snprintf (buf, sizeof (buf), "%02x", b[i]);
        if (i) s += ' ';
        s += buf;
    }
    return s;
}

static std::string jsonStr (const std::string& s)
{
    std::string o = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o + "\"";
}

int main (int argc, char** argv)
{
    if (argc >= 2 && std::string (argv[1]) == "table")
    {
        const auto t = dx7::buildParamTable();
        std::printf ("[\n");
        for (size_t i = 0; i < t.size(); ++i)
        {
            const auto& d = t[i];
            std::string labels = "[";
            for (size_t j = 0; j < d.labels.size(); ++j)
                labels += (j ? "," : "") + jsonStr (d.labels[j]);
            labels += "]";
            std::string shown = "[";
            for (int v = d.min; v <= d.max; ++v)
                shown += (v > d.min ? "," : "") + jsonStr (dx7::formatValue (d, v));
            shown += "]";
            std::printf ("{\"id\":%s,\"name\":%s,\"g\":%d,\"h\":%d,\"p\":%d,\"min\":%d,\"max\":%d,\"def\":%d,\"bit\":%d,\"labels\":%s,\"shown\":%s}%s\n",
                         jsonStr (d.id).c_str(), jsonStr (d.name).c_str(), d.g, d.h, d.p, d.min, d.max, d.def, d.bit,
                         labels.c_str(), shown.c_str(), i + 1 < t.size() ? "," : "");
        }
        std::printf ("]\n");
        return 0;
    }

    if (argc >= 3 && std::string (argv[1]) == "dumps")
    {
        std::ifstream in (argv[2]);
        std::map<int, int> values;
        std::string name = "INIT VOICE";
        int device = 0;
        std::string line;
        std::vector<std::array<int, 4>> lines;
        while (std::getline (in, line))
        {
            if (line.rfind ("name ", 0) == 0) { name = line.substr (5); continue; }
            if (line.rfind ("device ", 0) == 0) { device = std::stoi (line.substr (7)); continue; }
            std::istringstream ss (line);
            int g, h, p, v;
            if (ss >> g >> h >> p >> v)
            {
                values[dx7::addrKey (g, h, p)] = v;
                lines.push_back ({ g, h, p, v });
            }
        }
        auto valueAt = [&values] (int g, int h, int p)
        {
            auto it = values.find (dx7::addrKey (g, h, p));
            return it == values.end() ? 0 : it->second;
        };
        std::printf ("voice %s\n", hex (dx7::voiceEditBufferDump (device, valueAt, name)).c_str());
        std::printf ("supp %s\n", hex (dx7::supplementEditBufferDump (device, valueAt)).c_str());
        for (const auto& l : lines)
            std::printf ("pc %d %d %d %d %s\n", l[0], l[1], l[2], l[3], hex (dx7::paramChange (device, l[0], l[1], l[2], l[3])).c_str());
        return 0;
    }

    std::fprintf (stderr, "uso: protocol_dump table | dumps <archivo>\n");
    return 1;
}
