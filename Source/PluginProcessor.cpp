#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
juce::String fromStd (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

} // namespace

//==============================================================================
Dx7AudioProcessor::Dx7AudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      defs (dx7::buildParamTable()),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    const auto n = defs.size();
    lastKnown.reset (new std::atomic<int>[n]);
    pending.reset (new std::atomic<bool>[n]);
    uiDirty.reset (new std::atomic<bool>[n]);
    gestureLastMs.assign (n, 0.0);
    gestureOpen.assign (n, false);

    for (size_t i = 0; i < n; ++i)
    {
        const auto& d = defs[i];
        auto* p = apvts.getParameter (fromStd (d.id));
        jassert (p != nullptr);
        params.push_back (p);
        indexById[fromStd (d.id)] = (int) i;
        lastKnown[i] = d.def;
        pending[i] = false;
        uiDirty[i] = false;
        apvts.addParameterListener (fromStd (d.id), this);

        const int key = dx7::addrKey (d.g, d.h, d.p);
        auto it = addrIndexByKey.find (key);
        if (it == addrIndexByKey.end())
        {
            addrIndexByKey[key] = (int) addrs.size();
            addrs.push_back ({ d.g, d.h, d.p, { (int) i } });
        }
        else
        {
            addrs[(size_t) it->second].idx.push_back ((int) i);
        }
    }

    auto* cfg = new juce::DynamicObject();
    config = juce::var (cfg);

    // En macOS el cliente de CoreMIDI tiene que nacer en el hilo principal (aquí lo estamos)
    if (juce::MessageManager::existsAndIsCurrentThread())
        juce::MidiOutput::getAvailableDevices();

    sender.start ([this] (std::vector<uint8_t>& out) { return nextPendingParam (out); });
    startTimerHz (10);
}

Dx7AudioProcessor::~Dx7AudioProcessor()
{
    stopTimer();
    sender.stop();
    closeAllInputs();
    for (const auto& d : defs)
        apvts.removeParameterListener (fromStd (d.id), this);
}

juce::AudioProcessorValueTreeState::ParameterLayout Dx7AudioProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    for (const auto& d : defs)
    {
        const juce::ParameterID pid { fromStd (d.id), 1 };

        if (! d.labels.empty())
        {
            juce::StringArray choices;
            for (const auto& l : d.labels)
                choices.add (fromStd (l));
            layout.add (std::make_unique<juce::AudioParameterChoice> (pid, fromStd (d.name), choices, d.def));
        }
        else
        {
            const auto def = d; // copia para la lambda
            auto attrs = juce::AudioParameterIntAttributes()
                             .withStringFromValueFunction ([def] (int v, int) { return fromStd (dx7::formatValue (def, v)); });
            layout.add (std::make_unique<juce::AudioParameterInt> (pid, fromStd (d.name), d.min, d.max, d.def, attrs));
        }
    }
    return layout;
}

//==============================================================================
void Dx7AudioProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate = sampleRate > 0 ? sampleRate : 44100.0;
}

bool Dx7AudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono())
           && layouts.getMainInputChannelSet().isDisabled();
}

void Dx7AudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    if (forwardNotes.load())
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        const int ch = outChannel.load() + 1;

        for (const auto meta : midi)
        {
            auto m = meta.getMessage();
            const bool channelMsg = m.isNoteOnOrOff() || m.isController() || m.isPitchWheel()
                                    || m.isAftertouch() || m.isChannelPressure() || m.isProgramChange();
            if (! channelMsg)
                continue;

            m.setChannel (ch);
            const double due = now + meta.samplePosition * 1000.0 / currentSampleRate;
            sender.pushNote (due, m.getRawData(), m.getRawDataSize());
        }
    }
    midi.clear();
}

//============================================================================== parámetros
void Dx7AudioProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    const auto it = indexById.find (parameterID);
    if (it == indexById.end())
        return;

    const auto i = (size_t) it->second;
    const int v = juce::roundToInt (newValue);

    if (lastKnown[i].exchange (v) == v)
        return; // ya era ese valor (viene del propio editor o de un volcado)

    uiDirty[i] = true;

    if (restoring.load())
        return; // al abrir el proyecto no se manda parámetro a parámetro

    pending[i] = true;
    sender.wake();
}

bool Dx7AudioProcessor::nextPendingParam (std::vector<uint8_t>& out)
{
    const auto n = defs.size();
    for (size_t k = 0; k < n; ++k)
    {
        const auto i = (scanCursor + k) % n;
        if (! pending[i].exchange (false))
            continue;

        scanCursor = (i + 1) % n;
        const auto& d = defs[i];
        const auto& a = addrs[(size_t) addrIndexByKey.at (dx7::addrKey (d.g, d.h, d.p))];

        for (int j : a.idx) // OPE: un solo mensaje para los 6 operadores
            pending[(size_t) j] = false;

        out = dx7::paramChange (deviceNumber.load(), a.g, a.h, a.p, addrValue (a));
        return true;
    }
    return false;
}

int Dx7AudioProcessor::addrValue (const Addr& a) const
{
    const auto& first = defs[(size_t) a.idx.front()];
    if (first.bit < 0)
        return lastKnown[(size_t) a.idx.front()].load();

    int mask = 0;
    for (int j : a.idx)
        if (lastKnown[(size_t) j].load() != 0)
            mask |= 1 << defs[(size_t) j].bit;
    return mask;
}

int Dx7AudioProcessor::valueAt (int g, int h, int p) const
{
    const auto it = addrIndexByKey.find (dx7::addrKey (g, h, p));
    return it == addrIndexByKey.end() ? 0 : addrValue (addrs[(size_t) it->second]);
}

void Dx7AudioProcessor::setFromUI (int index, int value, bool gesture)
{
    const auto i = (size_t) index;
    const auto& d = defs[i];
    value = juce::jlimit (d.min, d.max, value);
    auto* p = params[i];

    if (lastKnown[i].load() == value && ! gesture)
        return;

    lastKnown[i] = value; // así parameterChanged no lo reenvía al sinte ni al editor

    if (gesture && ! gestureOpen[i])
    {
        p->beginChangeGesture();
        gestureOpen[i] = true;
    }
    if (gesture)
        gestureLastMs[i] = juce::Time::getMillisecondCounterHiRes();

    p->setValueNotifyingHost (p->convertTo0to1 ((float) value));
}

void Dx7AudioProcessor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    for (size_t i = 0; i < defs.size(); ++i)
    {
        if (gestureOpen[i] && now - gestureLastMs[i] > 400.0)
        {
            params[i]->endChangeGesture();
            gestureOpen[i] = false;
        }
    }
}

//============================================================================== editor web -> plugin
void Dx7AudioProcessor::handleMidiOutFromUI (const juce::String& portId, const std::vector<uint8_t>& bytes)
{
    if (bytes.empty())
        return;

    int coalesce = -1;
    dx7::ParsedParamChange pc;
    if (dx7::parseParamChange (bytes.data(), bytes.size(), pc))
    {
        const int key = dx7::addrKey (pc.g, pc.h, pc.p);
        coalesce = key;

        const auto it = addrIndexByKey.find (key);
        if (it != addrIndexByKey.end())
        {
            for (int j : addrs[(size_t) it->second].idx)
            {
                const auto& d = defs[(size_t) j];
                const int v = d.bit >= 0 ? ((pc.value >> d.bit) & 1) : pc.value;
                setFromUI (j, v, true);
            }
        }

        // nombre de la voz (VCED p lógico 145..154)
        const int logical = pc.h * 128 + pc.p;
        if (pc.g == 0 && logical >= 145 && logical <= 154)
        {
            const juce::ScopedLock sl (dataLock);
            auto name = voiceName.paddedRight (' ', 10).substring (0, 10);
            const int pos = logical - 145;
            name = name.substring (0, pos) + juce::String::charToString ((juce::juce_wchar) pc.value) + name.substring (pos + 1);
            voiceName = name;
        }
    }

    sender.push (portId, bytes, coalesce);
}

void Dx7AudioProcessor::handleConfig (const juce::var& cfg)
{
    if (! cfg.isObject())
        return;
    {
        const juce::ScopedLock sl (dataLock);
        config = cfg;
    }
    const auto outId = cfg.getProperty ("outId", "").toString();
    sender.setSynthPort (outId);
    sender.openPort (outId); // abrirlo ya, para que la automatización no espere
    deviceNumber = juce::jlimit (0, 15, (int) cfg.getProperty ("deviceNumber", 0));
    outChannel = juce::jlimit (0, 15, (int) cfg.getProperty ("outChannel", 0));
}

void Dx7AudioProcessor::handleOpenInput (const juce::String& portId, bool open)
{
    if (portId.isEmpty())
        return;

    std::unique_ptr<juce::MidiInput> toClose;
    {
        const juce::ScopedLock sl (inLock);
        auto it = inputs.find (portId);
        if (open)
        {
            if (it != inputs.end())
                return;
            if (auto dev = juce::MidiInput::openDevice (portId, this))
            {
                dev->start();
                inputs[portId] = std::move (dev);
            }
            return;
        }
        if (it != inputs.end())
        {
            toClose = std::move (it->second);
            inputs.erase (it);
        }
    }
    // se cierra fuera del bloqueo: el hilo de entrada podría estar esperándolo
    toClose.reset();
}

void Dx7AudioProcessor::closeAllInputs()
{
    std::map<juce::String, std::unique_ptr<juce::MidiInput>> old;
    {
        const juce::ScopedLock sl (inLock);
        old.swap (inputs);
        incoming.clear();
    }
    old.clear();
}

void Dx7AudioProcessor::handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& m)
{
    if (m.isActiveSense() || m.isMidiClock() || m.isMidiStart() || m.isMidiStop() || m.isMidiContinue())
        return;

    const auto* raw = m.getRawData();
    Incoming in { source->getIdentifier(), std::vector<uint8_t> (raw, raw + m.getRawDataSize()) };

    const juce::ScopedLock sl (inLock);
    if (incoming.size() < 5000)
        incoming.push_back (std::move (in));
}

void Dx7AudioProcessor::takeIncoming (std::vector<Incoming>& out)
{
    const juce::ScopedLock sl (inLock);
    out.swap (incoming);
    incoming.clear();
}

void Dx7AudioProcessor::handleState (const juce::String& json)
{
    const juce::ScopedLock sl (dataLock);
    jsState = json;
}

void Dx7AudioProcessor::handleSnapshot (const juce::var& values, const juce::String& name)
{
    if (auto* arr = values.getArray())
    {
        for (const auto& item : *arr)
        {
            auto* t = item.getArray();
            if (t == nullptr || t->size() < 4)
                continue;
            const int g = (*t)[0], h = (*t)[1], p = (*t)[2], value = (*t)[3];
            const auto it = addrIndexByKey.find (dx7::addrKey (g, h, p));
            if (it == addrIndexByKey.end())
                continue;
            for (int j : addrs[(size_t) it->second].idx)
            {
                const auto& d = defs[(size_t) j];
                setFromUI (j, d.bit >= 0 ? ((value >> d.bit) & 1) : value, false);
            }
        }
    }

    if (name.isNotEmpty())
    {
        const juce::ScopedLock sl (dataLock);
        voiceName = name.substring (0, 10);
    }
}

void Dx7AudioProcessor::handleOptions (const juce::var& opts)
{
    if (opts.hasProperty ("forwardNotes")) forwardNotes = (bool) opts.getProperty ("forwardNotes", true);
    if (opts.hasProperty ("recallOnLoad")) recallOnLoad = (bool) opts.getProperty ("recallOnLoad", true);
}

juce::var Dx7AudioProcessor::getInitPayload()
{
    auto* o = new juce::DynamicObject();

    auto portList = [] (const juce::Array<juce::MidiDeviceInfo>& devs)
    {
        juce::Array<juce::var> list;
        for (const auto& d : devs)
        {
            auto* p = new juce::DynamicObject();
            p->setProperty ("id", d.identifier);
            p->setProperty ("name", d.name);
            list.add (juce::var (p));
        }
        return list;
    };

    auto outs = juce::MidiOutput::getAvailableDevices();
    if (fakePortsForTests)
        outs.add ({ "TEST OUT", "TEST-OUT" });
    o->setProperty ("outputs", portList (outs));
    o->setProperty ("inputs", portList (juce::MidiInput::getAvailableDevices()));

    {
        const juce::ScopedLock sl (dataLock);
        o->setProperty ("config", config);
        o->setProperty ("state", jsState);
    }

    juce::Array<juce::var> values, addrList;
    for (const auto& a : addrs)
    {
        values.add (juce::Array<juce::var> { a.g, a.h, a.p, addrValue (a) });
        addrList.add (juce::Array<juce::var> { a.g, a.h, a.p });
    }
    o->setProperty ("params", values);
    o->setProperty ("addrs", addrList);

    auto* opts = new juce::DynamicObject();
    opts->setProperty ("forwardNotes", forwardNotes.load());
    opts->setProperty ("recallOnLoad", recallOnLoad.load());
    o->setProperty ("options", juce::var (opts));

    for (size_t i = 0; i < defs.size(); ++i)
        uiDirty[i] = false; // el editor recibe ahora todos los valores

    return juce::var (o);
}

juce::Array<juce::var> Dx7AudioProcessor::collectDirtyParams()
{
    juce::Array<juce::var> list;
    for (const auto& a : addrs)
    {
        bool any = false;
        for (int j : a.idx)
            any = uiDirty[(size_t) j].exchange (false) || any;
        if (any)
            list.add (juce::Array<juce::var> { a.g, a.h, a.p, addrValue (a) });
    }
    return list;
}

juce::String Dx7AudioProcessor::getVoiceName() const
{
    const juce::ScopedLock sl (dataLock);
    return voiceName;
}

juce::String Dx7AudioProcessor::getJsState() const
{
    const juce::ScopedLock sl (dataLock);
    return jsState;
}

juce::String Dx7AudioProcessor::getSynthPortId() const
{
    return sender.getSynthPort();
}

void Dx7AudioProcessor::queueRecall()
{
    auto value = [this] (int g, int h, int p) { return valueAt (g, h, p); };
    const int dev = deviceNumber.load();
    const auto name = getVoiceName().toStdString();

    sender.pushToSynth (dx7::voiceEditBufferDump (dev, value, name));
    sender.pushToSynth (dx7::supplementEditBufferDump (dev, value));

    const int mask = valueAt (0, 1, 27);
    if (mask != 63)
        sender.pushToSynth (dx7::paramChange (dev, 0, 1, 27, mask));
}

//============================================================================== estado del proyecto
void Dx7AudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    juce::ValueTree extra ("DX7EXTRA");
    {
        const juce::ScopedLock sl (dataLock);
        extra.setProperty ("config", juce::JSON::toString (config, true), nullptr);
        extra.setProperty ("jsState", jsState, nullptr);
        extra.setProperty ("voiceName", voiceName, nullptr);
    }
    extra.setProperty ("forwardNotes", forwardNotes.load(), nullptr);
    extra.setProperty ("recallOnLoad", recallOnLoad.load(), nullptr);
    state.appendChild (extra, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void Dx7AudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    auto tree = juce::ValueTree::fromXml (*xml);
    if (! tree.hasType (apvts.state.getType()))
        return;

    auto extra = tree.getChildWithName ("DX7EXTRA");
    if (extra.isValid())
        tree.removeChild (extra, nullptr);

    restoring = true;
    apvts.replaceState (tree);
    for (size_t i = 0; i < defs.size(); ++i)
    {
        lastKnown[i] = juce::roundToInt (params[i]->convertFrom0to1 (params[i]->getValue()));
        pending[i] = false;
        uiDirty[i] = true;
    }
    restoring = false;

    if (extra.isValid())
    {
        handleConfig (juce::JSON::parse (extra.getProperty ("config").toString()));
        {
            const juce::ScopedLock sl (dataLock);
            jsState = extra.getProperty ("jsState").toString();
            voiceName = extra.getProperty ("voiceName", "INIT VOICE").toString();
        }
        forwardNotes = (bool) extra.getProperty ("forwardNotes", true);
        recallOnLoad = (bool) extra.getProperty ("recallOnLoad", true);
    }

    if (recallOnLoad.load() && getSynthPortId().isNotEmpty())
        queueRecall();
}

//==============================================================================
juce::AudioProcessorEditor* Dx7AudioProcessor::createEditor()
{
    return new Dx7AudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Dx7AudioProcessor();
}
