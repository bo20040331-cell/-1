// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/StudioSound.h"

#include <tracktion_engine/tracktion_engine.h>

#include <vector>

namespace aurora::engine
{
/** The improvisation studio's sounds as an instrument on a track (jam::StudioSound). */
class StudioInstrument final : public tracktion::Plugin
{
public:
    explicit StudioInstrument (tracktion::PluginCreationInfo);
    ~StudioInstrument() override;

    static const char* getPluginName()                          { return "Studio Instrument"; }
    static const char* xmlTypeName;
    static juce::ValueTree createState (jam::StudioPart);

    juce::String getName() const override                       { return getPluginName(); }
    juce::String getPluginType() override                       { return xmlTypeName; }
    juce::String getShortName (int) override                    { return "Studio"; }
    juce::String getSelectableDescription() override            { return getName(); }
    bool takesMidiInput() override                              { return true; }
    bool takesAudioInput() override                             { return false; }
    bool isSynth() override                                     { return true; }
    bool producesAudioWhenNoAudioInput() override               { return true; }
    double getTailLength() const override                       { return 2.0; }
    int getNumOutputChannelsGivenInputs (int inputs) override   { return juce::jmax (2, inputs); }

    void initialise (const tracktion::PluginInitialisationInfo&) override;
    void deinitialise() override {}
    void applyToBuffer (const tracktion::PluginRenderContext&) override;
    void restorePluginStateFromValueTree (const juce::ValueTree&) override {}

private:
    jam::StudioSound sound;
    std::vector<float> mono;
    tracktion::tempo::Sequence::Position position { tracktion::createPosition (edit.tempoSequence) };
};
} // namespace aurora::engine
