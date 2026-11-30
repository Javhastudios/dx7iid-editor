#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "Dx7Protocol.h"
#include "MidiSender.h"

class Dx7AudioProcessor : public juce::AudioProcessor,
                          private juce::AudioProcessorValueTreeState::Listener,
                          private juce::MidiInputCallback,
                          private juce::Timer
{
public:
    Dx7AudioProcessor();
    ~Dx7AudioProcessor() override;

    //============================================================================== AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "DX7IID Editor"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //============================================================================== editor web -> plugin
    juce::var getInitPayload();
    void handleMidiOutFromUI (const juce::String& portId, const std::vector<uint8_t>& bytes);
    void handleConfig (const juce::var& cfg);
    void handleOpenInput (const juce::String& portId, bool open);
    void handleState (const juce::String& json);
    void handleSnapshot (const juce::var& values, const juce::String& name);
    void handleOptions (const juce::var& opts);

    //============================================================================== plugin -> editor web
    struct Incoming { juce::String port; std::vector<uint8_t> bytes; };
    void takeIncoming (std::vector<Incoming>& out);
    juce::Array<juce::var> collectDirtyParams();
    juce::String takeStatus() { return sender.takeStatus(); }
    void closeAllInputs();

    //============================================================================== para pruebas
    MidiSender& getSender() { return sender; }
    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    const std::vector<dx7::ParamDef>& getDefs() const { return defs; }
    int getValue (int index) const { return lastKnown[(size_t) index].load(); }
    int valueAt (int g, int h, int p) const;
    juce::String getVoiceName() const;
    juce::String getJsState() const;
    void queueRecall();
    static inline bool fakePortsForTests = false; // añade un puerto "TEST-OUT" (pruebas sin MIDI)

private:
    struct Addr { int g, h, p; std::vector<int> idx; };

    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& message) override;
    void timerCallback() override;

    void setFromUI (int index, int value, bool gesture);
    bool nextPendingParam (std::vector<uint8_t>& out);
    int addrValue (const Addr& a) const;
    juce::String getSynthPortId() const;

    std::vector<dx7::ParamDef> defs;
    juce::AudioProcessorValueTreeState apvts;
    std::vector<juce::RangedAudioParameter*> params;
    std::map<juce::String, int> indexById;
    std::vector<Addr> addrs;
    std::map<int, int> addrIndexByKey; // addrKey -> posición en addrs

    std::unique_ptr<std::atomic<int>[]> lastKnown;
    std::unique_ptr<std::atomic<bool>[]> pending, uiDirty;
    std::vector<double> gestureLastMs; // hilo de mensajes
    std::vector<bool> gestureOpen;
    size_t scanCursor = 0;             // hilo de envío

    std::atomic<bool> restoring { false };
    std::atomic<int> deviceNumber { 0 }, outChannel { 0 };
    std::atomic<bool> forwardNotes { true }, recallOnLoad { true };
    double currentSampleRate = 44100.0;

    mutable juce::CriticalSection dataLock;
    juce::var config;
    juce::String jsState, voiceName { "INIT VOICE" };

    MidiSender sender;

    juce::CriticalSection inLock;
    std::map<juce::String, std::unique_ptr<juce::MidiInput>> inputs;
    std::vector<Incoming> incoming;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Dx7AudioProcessor)
};
