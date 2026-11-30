// Hilo que escribe directamente en el puerto MIDI del DX7IID (sin pasar por el DAW, que en
// Ableton no deja salir SysEx de los plugins).
//
// - Respeta la velocidad del cable MIDI (31250 baudios = 0,32 ms por byte) para no saturar el
//   sinte, y deja un respiro extra tras los volcados grandes.
// - Fusiona cambios del mismo parámetro: si un fader se mueve más deprisa de lo que el cable
//   puede llevar, solo se envía el último valor.
// - Las notas que llegan de la pista (hilo de audio) entran por una cola sin bloqueos y tienen
//   prioridad.
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <deque>
#include <functional>
#include <map>
#include <array>
#include <memory>
#include <set>

class MidiSender : private juce::Thread
{
public:
    // Devuelve el mensaje pendiente de un parámetro del DAW (o vacío si no hay nada pendiente).
    // Lo llama el hilo de envío.
    using PendingParamSource = std::function<bool (std::vector<uint8_t>& out)>;

    MidiSender() : juce::Thread ("DX7IID MIDI out") {}
    ~MidiSender() override { stop(); }

    void start (PendingParamSource src)
    {
        pendingParams = std::move (src);
        startThread (juce::Thread::Priority::high);
    }

    void stop()
    {
        signalThreadShouldExit();
        notify();
        stopThread (2000);
        const juce::ScopedLock sl (pool->lock);
        pool->outputs.clear();
    }

    // Abre un puerto de salida. En macOS, CoreMIDI quiere el hilo principal: si se llama desde
    // otro hilo, se encarga al hilo principal.
    void openPort (const juce::String& id) { openPortIn (pool, id); }

    void setSynthPort (const juce::String& id)
    {
        const juce::ScopedLock sl (lock);
        synthPort = id;
    }

    juce::String getSynthPort() const
    {
        const juce::ScopedLock sl (lock);
        return synthPort;
    }

    // coalesceKey >= 0: sustituye a un mensaje pendiente con la misma clave y puerto.
    void push (const juce::String& portId, std::vector<uint8_t> bytes, int coalesceKey = -1)
    {
        if (bytes.empty())
            return;
        {
            const juce::ScopedLock sl (lock);
            if (coalesceKey >= 0)
            {
                for (auto& item : queue)
                {
                    if (item.key == coalesceKey && item.port == portId)
                    {
                        item.bytes = std::move (bytes);
                        notify();
                        return;
                    }
                }
            }
            if (queue.size() > 4000) // algo va muy mal (puerto colgado): no crecer sin límite
                queue.pop_front();
            queue.push_back ({ portId, std::move (bytes), coalesceKey });
        }
        notify();
    }

    void pushToSynth (std::vector<uint8_t> bytes, int coalesceKey = -1)
    {
        push (getSynthPort(), std::move (bytes), coalesceKey);
    }

    // Hilo de audio: sin bloqueos ni memoria nueva.
    void pushNote (double dueMs, const uint8_t* b, int len)
    {
        int s1, n1, s2, n2;
        notesFifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 + n2 == 0)
            return; // cola llena: se pierde (no debería pasar)
        auto& e = notes[(size_t) (n1 > 0 ? s1 : s2)];
        e.due = dueMs;
        e.len = (uint8_t) juce::jlimit (1, 3, len);
        for (int i = 0; i < e.len; ++i) e.b[i] = b[i];
        notesFifo.finishedWrite (1);
    }

    void wake() { notify(); }

    // Último error de puerto (para mostrarlo en la interfaz). Se vacía al leerlo.
    juce::String takeStatus()
    {
        const juce::ScopedLock sl (pool->lock);
        auto s = pool->status;
        pool->status.clear();
        return s;
    }

    // Para las pruebas: lo que se habría enviado (si se activa, no se abre ningún puerto).
    void setCaptureForTests (std::function<void (const juce::String&, const std::vector<uint8_t>&)> fn)
    {
        const juce::ScopedLock sl (lock);
        capture = std::move (fn);
    }

private:
    struct Item { juce::String port; std::vector<uint8_t> bytes; int key; };
    struct NoteEvent { double due = 0; uint8_t b[3] {}; uint8_t len = 0; };

    static constexpr double msPerByte = 10.0 * 1000.0 / 31250.0; // 0,32 ms

    struct Pool
    {
        juce::CriticalSection lock;
        std::map<juce::String, std::unique_ptr<juce::MidiOutput>> outputs;
        std::map<juce::String, double> failedAt;
        std::set<juce::String> opening;
        juce::String status;
    };

    static void openPortIn (std::shared_ptr<Pool> p, const juce::String& id)
    {
        if (id.isEmpty())
            return;

        if (! juce::MessageManager::existsAndIsCurrentThread())
        {
            {
                const juce::ScopedLock sl (p->lock);
                if (p->outputs.count (id) || p->opening.count (id))
                    return;
                p->opening.insert (id);
            }
            std::weak_ptr<Pool> weak = p;
            juce::MessageManager::callAsync ([weak, id] { if (auto sp = weak.lock()) openPortIn (sp, id); });
            return;
        }

        {
            const juce::ScopedLock sl (p->lock);
            if (p->outputs.count (id))
            {
                p->opening.erase (id);
                return;
            }
        }
        auto dev = juce::MidiOutput::openDevice (id);
        const juce::ScopedLock sl (p->lock);
        p->opening.erase (id);
        if (dev != nullptr)
            p->outputs[id] = std::move (dev);
        else
        {
            p->failedAt[id] = juce::Time::getMillisecondCounterHiRes();
            p->status = "NO SE PUEDE ABRIR EL PUERTO MIDI DE SALIDA";
        }
    }

    enum class PortState { ready, waiting, unavailable };

    // Hilo de envío: el puerto si ya está abierto; si no, pide abrirlo.
    PortState getPort (const juce::String& id, juce::MidiOutput*& out)
    {
        out = nullptr;
        if (id.isEmpty())
            return PortState::unavailable;
        {
            const juce::ScopedLock sl (pool->lock);
            auto it = pool->outputs.find (id);
            if (it != pool->outputs.end())
            {
                out = it->second.get();
                return PortState::ready;
            }
            if (pool->opening.count (id))
                return PortState::waiting;
            auto f = pool->failedAt.find (id);
            if (f != pool->failedAt.end() && juce::Time::getMillisecondCounterHiRes() - f->second < 2000.0)
                return PortState::unavailable; // falló hace poco: no insistir en cada mensaje
        }
        openPortIn (pool, id);
        return PortState::waiting;
    }

    PortState sendNow (const juce::String& port, const std::vector<uint8_t>& bytes)
    {
        if (capture)
        {
            capture (port, bytes);
            return PortState::ready;
        }
        juce::MidiOutput* out = nullptr;
        const auto st = getPort (port, out);
        if (out != nullptr)
        {
            if (bytes[0] == 0xF0)
                out->sendMessageNow (juce::MidiMessage::createSysExMessage (bytes.data() + 1, (int) bytes.size() - 2));
            else
                out->sendMessageNow (juce::MidiMessage (bytes.data(), (int) bytes.size()));
        }
        return st;
    }

    void run() override
    {
        double nextFree = 0.0;

        while (! threadShouldExit())
        {
            const double now = juce::Time::getMillisecondCounterHiRes();

            if (now < nextFree)
            {
                wait (juce::jmax (1, (int) (nextFree - now)));
                continue;
            }

            // 1) notas de la pista (prioridad)
            if (notesFifo.getNumReady() > 0)
            {
                int s1, n1, s2, n2;
                notesFifo.prepareToRead (1, s1, n1, s2, n2);
                const auto& e = notes[(size_t) (n1 > 0 ? s1 : s2)];
                if (e.due <= now + 0.5)
                {
                    std::vector<uint8_t> b (e.b, e.b + e.len);
                    notesFifo.finishedRead (1);
                    const juce::ScopedLock sl (lock);
                    sendNow (synthPort, b);
                    nextFree = now + (double) b.size() * msPerByte;
                    continue;
                }
                notesFifo.finishedRead (0);
            }

            // 2) mensajes del editor (volcados, botones, faders) en orden
            {
                const juce::ScopedLock sl (lock);
                if (! queue.empty())
                {
                    if (! capture && queue.front().port.isNotEmpty())
                    {
                        juce::MidiOutput* out = nullptr;
                        if (getPort (queue.front().port, out) == PortState::waiting)
                        {
                            const juce::ScopedUnlock ul (lock);
                            wait (5); // el puerto se está abriendo: el mensaje espera
                            continue;
                        }
                    }
                    auto item = std::move (queue.front());
                    queue.pop_front();
                    sendNow (item.port, item.bytes);
                    const double extra = item.bytes.size() > 16 ? 25.0 : 1.0; // respiro tras volcados
                    nextFree = now + (double) item.bytes.size() * msPerByte + extra;
                    continue;
                }
            }

            // 3) automatización del DAW
            if (pendingParams != nullptr)
            {
                std::vector<uint8_t> msg;
                if (pendingParams (msg))
                {
                    const juce::ScopedLock sl (lock);
                    sendNow (synthPort, msg);
                    nextFree = now + (double) msg.size() * msPerByte + 1.0;
                    continue;
                }
            }

            wait (1);
        }
    }

    juce::CriticalSection lock;
    juce::String synthPort;
    std::deque<Item> queue;
    std::shared_ptr<Pool> pool = std::make_shared<Pool>();
    std::function<void (const juce::String&, const std::vector<uint8_t>&)> capture;
    PendingParamSource pendingParams;

    juce::AbstractFifo notesFifo { 1024 };
    std::array<NoteEvent, 1024> notes;
};
