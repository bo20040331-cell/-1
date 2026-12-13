// SPDX-License-Identifier: AGPL-3.0-only
// A tiny VST3 effect built only for AURORA's engine tests (M4d): one "Gain"
// parameter in dB. The tests scan it, load it on a track and check the
// rendered level, so plug-in hosting is tested with a real VST3 file.

#include <juce_audio_processors/juce_audio_processors.h>

namespace
{
class TestGainProcessor final : public juce::AudioProcessor
{
public:
    TestGainProcessor()
        : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
        addParameter (gain = new juce::AudioParameterFloat (juce::ParameterID { "gain", 1 }, "Gain",
                                                            juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
                                                            juce::AudioParameterFloatAttributes().withLabel ("dB")));
    }

    const juce::String getName() const override              { return "AURORA Test Gain"; }
    void prepareToPlay (double, int) override                {}
    void releaseResources() override                         {}

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override
    {
        return layouts.getMainOutputChannelSet() == layouts.getMainInputChannelSet()
            && ! layouts.getMainOutputChannelSet().isDisabled();
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        buffer.applyGain (juce::Decibels::decibelsToGain (gain->get(), -100.0f));
    }

    juce::AudioProcessorEditor* createEditor() override      { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override                          { return true; }
    bool acceptsMidi() const override                        { return false; }
    bool producesMidi() const override                       { return false; }
    double getTailLengthSeconds() const override             { return 0.0; }
    int getNumPrograms() override                            { return 1; }
    int getCurrentProgram() override                         { return 0; }
    void setCurrentProgram (int) override                    {}
    const juce::String getProgramName (int) override         { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& data) override
    {
        juce::MemoryOutputStream (data, false).writeFloat (gain->get());
    }

    void setStateInformation (const void* data, int size) override
    {
        if (size >= (int) sizeof (float))
            *gain = juce::MemoryInputStream (data, (size_t) size, false).readFloat();
    }

private:
    juce::AudioParameterFloat* gain = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TestGainProcessor)
};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TestGainProcessor();
}
