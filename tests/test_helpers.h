// Utilidades comunes de las pruebas
#pragma once
#include "PluginProcessor.h"
#include <iostream>

namespace
{
int failures = 0;

void check (bool cond, const std::string& msg)
{
    std::cout << (cond ? "  ok  " : "FALLO: ") << msg << std::endl;
    if (! cond)
        ++failures;
}
void check (bool cond, const juce::String& msg) { check (cond, msg.toStdString()); }
void check (bool cond, const char* msg) { check (cond, std::string (msg)); }

struct Capture
{
    juce::CriticalSection lock;
    std::vector<std::pair<juce::String, std::vector<uint8_t>>> msgs;

    void attach (Dx7AudioProcessor& p)
    {
        p.getSender().setCaptureForTests ([this] (const juce::String& port, const std::vector<uint8_t>& b)
        {
            const juce::ScopedLock sl (lock);
            msgs.push_back ({ port, b });
        });
    }
    std::vector<std::pair<juce::String, std::vector<uint8_t>>> take()
    {
        const juce::ScopedLock sl (lock);
        auto m = msgs;
        msgs.clear();
        return m;
    }
};

void settle (int ms = 150)
{
    // deja trabajar al hilo de envío y a los temporizadores
    juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
}

int indexOf (Dx7AudioProcessor& p, const std::string& id)
{
    const auto& defs = p.getDefs();
    for (size_t i = 0; i < defs.size(); ++i)
        if (defs[i].id == id)
            return (int) i;
    return -1;
}

juce::RangedAudioParameter* param (Dx7AudioProcessor& p, const char* id)
{
    return p.getAPVTS().getParameter (id);
}

void setHost (Dx7AudioProcessor& p, const char* id, int value)
{
    auto* prm = param (p, id);
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) value));
}

juce::var config (const juce::String& out, int dev, int ch)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("outId", out);
    o->setProperty ("inId", "IN-1");
    o->setProperty ("deviceNumber", dev);
    o->setProperty ("outChannel", ch);
    return juce::var (o);
}

std::vector<uint8_t> pcFor (Dx7AudioProcessor& p, const std::string& id, int dev, int value)
{
    const auto& d = p.getDefs()[(size_t) indexOf (p, id)];
    return dx7::paramChange (dev, d.g, d.h, d.p, value);
}
} // namespace
