#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

class PolvoProcessor : public juce::AudioProcessor
{
public:
    PolvoProcessor();
    ~PolvoProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Polvo"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    struct Channel
    {
        // filtro de banda (SVF)
        float ic1 = 0, ic2 = 0;
        // saturador
        float xPrev = 0, dcX = 0, dcY = 0;
        // calidez
        float lpLow = 0, lpHigh = 0;
        // polvo
        float env = 0, lpA = 0, lpB = 0, hiss = 0;
        float ph1 = 0, ph2 = 0;
        uint32_t rng = 1;

        float rnd() noexcept
        {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            return (float) (rng & 0xFFFFFF) / 16777216.0f;
        }
    };

    Channel chans[2];
    double sr = 44100.0;
    float envA = 0, envR = 0, aPopA = 0, aPopB = 0, aLow = 0, aHiss = 0;

    juce::SmoothedValue<float> sNivel, sCalor, sPolvo, sMezcla, sSalida;

    std::atomic<float> *pNivel, *pFreq, *pAncho, *pCalor, *pPolvo, *pMezcla, *pSalida;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PolvoProcessor)
};
