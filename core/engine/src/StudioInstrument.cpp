// SPDX-License-Identifier: AGPL-3.0-only
#include "StudioInstrument.h"

#include <algorithm>
#include <cmath>

namespace aurora::engine
{
namespace te = tracktion;
namespace { const juce::Identifier partProperty ("studioPart"); }

const char* StudioInstrument::xmlTypeName = "auroraStudio";

juce::ValueTree StudioInstrument::createState (jam::StudioPart part)
{
    juce::ValueTree v (te::IDs::PLUGIN);
    v.setProperty (te::IDs::type, xmlTypeName, nullptr);
    v.setProperty (partProperty, (int) part, nullptr);
    return v;
}

StudioInstrument::StudioInstrument (te::PluginCreationInfo info) : Plugin (info) {}
StudioInstrument::~StudioInstrument() { notifyListenersOfDeletion(); }

void StudioInstrument::initialise (const te::PluginInitialisationInfo& info)
{
    // The part never changes: another sound is another plug-in (EditSession::setInstrumentPreset).
    const auto part = juce::jlimit (0, jam::numStudioParts - 1, (int) state.getProperty (partProperty, (int) jam::StudioPart::piano));
    sound.prepare ((jam::StudioPart) part, info.sampleRate);
    mono.assign ((size_t) juce::jmax (1, info.blockSizeSamples), 0.0f);
}

void StudioInstrument::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr)
        return;
    position.set (fc.editTime.getStart());
    const auto sixteenth = 15.0 / juce::jmax (1.0, position.getTempo());
    const auto beatsInBar = position.getBarsBeats().beats.inBeats();
    const auto stepAt = [&] (int sample) { return (int) std::lround ((beatsInBar + sample / sampleRate / (4.0 * sixteenth)) * 4.0) ; };

    if (fc.bufferForMidiMessages != nullptr && fc.bufferForMidiMessages->isAllNotesOff)
        sound.silence();

    // Every note on its own sample. An event before or after the block counts as at its edge.
    int done = 0;
    const auto renderUntil = [&] (int end)
    {
        while (done < end)
        {
            const auto n = std::min (end - done, (int) mono.size());
            std::fill_n (mono.begin(), n, 0.0f);
            sound.render (mono.data(), (size_t) n);
            for (int ch = 0; ch < fc.destBuffer->getNumChannels(); ++ch)
            {
                if (ch < 2) fc.destBuffer->copyFrom (ch, fc.bufferStartSample + done, mono.data(), n);
                else        fc.destBuffer->clear (ch, fc.bufferStartSample + done, n);
            }
            done += n;
        }
    };
    if (fc.bufferForMidiMessages != nullptr)
        for (const auto& m : *fc.bufferForMidiMessages)
        {
            const auto at = juce::jlimit (done, fc.bufferNumSamples, (int) std::lround ((m.getTimeStamp() + fc.midiBufferOffset) * sampleRate));
            renderUntil (at);
            if (m.isNoteOn())                                   sound.noteOn (m.getNoteNumber(), m.getVelocity(), sixteenth, stepAt (at));
            else if (m.isNoteOff())                             sound.noteOff (m.getNoteNumber());
            else if (m.isAllNotesOff() || m.isAllSoundOff())    sound.silence();
        }
    renderUntil (fc.bufferNumSamples);
}
} // namespace aurora::engine
