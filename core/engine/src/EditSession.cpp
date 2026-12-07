// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/EditSession.h"

#include <tracktion_engine/tracktion_engine.h>

#include <cmath>

namespace aurora::engine
{

namespace te = tracktion;
using core::Result;

std::string toUtf8 (const juce::File& f)              { return f.getFullPathName().toStdString(); }
juce::File fileFromUtf8 (const std::string& utf8)     { return juce::File (juce::String::fromUTF8 (utf8.c_str())); }

//==============================================================================
EditSession::EditSession (EngineHost& h)
    : host (h), engine (h.getEngine())
{
    createEmptyEdit();
}

EditSession::~EditSession()
{
    if (edit != nullptr)
        edit->getTransport().stop (false, true);
}

void EditSession::createEmptyEdit()
{
    te::Edit::Options options {
        engine,
        {},
        te::ProjectItemID::createNewID (0)
    };
    options.editState = te::loadEditFromFile (engine, {}, options.editProjectItemID);   // fresh, unsaved state
    options.role = te::Edit::forEditing;
    options.numAudioTracks = 0;          // tracks are created by commands
    options.numUndoLevelsToStore = 1;    // undo is AURORA's CommandBus, not Tracktion's

    edit = te::Edit::createEdit (std::move (options));
    clearEngineUndoHistory();
}

void EditSession::reset()
{
    if (edit != nullptr)
        edit->getTransport().stop (false, true);

    edit.reset();
    createEmptyEdit();
}

void EditSession::clearEngineUndoHistory()
{
    edit->getUndoManager().clearUndoHistory();
}

//==============================================================================
void EditSession::play()
{
    auto& transport = edit->getTransport();
    transport.ensureContextAllocated();
    transport.play (false);
}

void EditSession::stop()
{
    edit->getTransport().stop (false, false);
}

bool EditSession::isPlaying() const                 { return edit->getTransport().isPlaying(); }
double EditSession::getPositionSeconds() const      { return edit->getTransport().getPosition().inSeconds(); }

void EditSession::setPositionSeconds (double seconds)
{
    edit->getTransport().setPosition (te::TimePosition::fromSeconds (std::max (0.0, seconds)));
}

void EditSession::playFromStartIfAtEnd()
{
    const auto end = getContentEndSeconds();
    if (end > 0.0 && getPositionSeconds() >= end)
        setPositionSeconds (0.0);

    play();
}

bool EditSession::stopIfPastEnd()
{
    const auto end = getContentEndSeconds();
    if (! isPlaying() || end <= 0.0 || getPositionSeconds() < end)
        return false;

    stop();
    return true;
}

//==============================================================================
void EditSession::applySettings (const project::ProjectSettings& settings)
{
    auto& tempos = edit->tempoSequence;

    if (auto* tempo = tempos.getTempo (0); tempo != nullptr && ! juce::exactlyEqual (tempo->getBpm(), settings.tempoBpm))
        tempo->setBpm (settings.tempoBpm);

    if (auto* sig = tempos.getTimeSig (0); sig != nullptr
         && (sig->numerator.get() != settings.timeSignature.numerator
             || sig->denominator.get() != settings.timeSignature.denominator))
    {
        sig->numerator = settings.timeSignature.numerator;
        sig->denominator = settings.timeSignature.denominator;
    }

    clearEngineUndoHistory();
}

double EditSession::getTempoBpm() const
{
    auto* tempo = edit->tempoSequence.getTempo (0);
    return tempo != nullptr ? tempo->getBpm() : 0.0;
}

project::TimeSignature EditSession::getTimeSignature() const
{
    auto* sig = edit->tempoSequence.getTimeSig (0);
    return sig != nullptr ? project::TimeSignature { sig->numerator.get(), sig->denominator.get() }
                          : project::TimeSignature {};
}

//==============================================================================
Result EditSession::checkAudioFile (const juce::File& file) const
{
    if (! file.existsAsFile())
        return Result::fail ("File not found: " + toUtf8 (file));

    te::AudioFile audioFile (engine, file);

    if (! audioFile.isValid() || audioFile.getLength() <= 0.0)
        return Result::fail ("Not a supported audio file: " + file.getFileName().toStdString());

    return Result::ok();
}

Result EditSession::insertAudioClip (const juce::File& file, double startSeconds, ClipId& newClipId)
{
    if (auto r = checkAudioFile (file); r.failed())
        return r;

    if (! std::isfinite (startSeconds) || startSeconds < 0.0)
        return Result::fail ("Clip start must be zero or later");

    const auto length = te::AudioFile (engine, file).getLength();
    auto track = edit->insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getTopLevelTracks (*edit).getLast()), nullptr);

    if (track == nullptr)
        return Result::fail ("Could not create an audio track");

    const auto start = te::TimePosition::fromSeconds (startSeconds);
    auto clip = track->insertWaveClip (file.getFileNameWithoutExtension(), file,
                                       { { start, start + te::TimeDuration::fromSeconds (length) }, {} },
                                       false);
    if (clip == nullptr)
    {
        edit->deleteTrack (track.get());
        clearEngineUndoHistory();
        return Result::fail ("Could not add " + file.getFileName().toStdString() + " to the project");
    }

    newClipId = clip->itemID.getRawID();
    clearEngineUndoHistory();
    return Result::ok();
}

bool EditSession::removeAudioClip (ClipId clipId)
{
    if (clipId == 0)
        return false;

    auto* clip = te::findClipForID (*edit, te::EditItemID::fromRawID (clipId));
    if (clip == nullptr)
        return false;

    auto* track = clip->getClipTrack();
    clip->removeFromParent();

    if (track != nullptr && track->getClips().isEmpty())
        edit->deleteTrack (track);

    clearEngineUndoHistory();
    return true;
}

std::vector<AudioClipInfo> EditSession::getAudioClips() const
{
    std::vector<AudioClipInfo> result;
    const auto tracks = te::getAudioTracks (*edit);

    for (int t = 0; t < tracks.size(); ++t)
    {
        for (auto* clip : tracks[t]->getClips())
        {
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip))
            {
                const auto pos = wave->getPosition();
                result.push_back ({ wave->itemID.getRawID(),
                                    wave->getName().toStdString(),
                                    toUtf8 (wave->getSourceFileReference().getFile()),
                                    t,
                                    pos.getStart().inSeconds(),
                                    pos.getLength().inSeconds() });
            }
        }
    }
    return result;
}

int EditSession::getNumAudioTracks() const
{
    return te::getAudioTracks (*edit).size();
}

double EditSession::getContentEndSeconds() const
{
    double end = 0.0;
    for (const auto& c : getAudioClips())
        end = std::max (end, c.startSeconds + c.lengthSeconds);
    return end;
}

float EditSession::measureOutputPeak (double startSeconds, double endSeconds)
{
    if (! (endSeconds > startSeconds))
        return 0.0f;

    juce::BigInteger allTracks;
    allTracks.setRange (0, te::getAllTracks (*edit).size(), true);

    const auto stats = te::Renderer::measureStatistics ("AURORA peak", *edit,
                                                        { te::TimePosition::fromSeconds (std::max (0.0, startSeconds)),
                                                          te::TimePosition::fromSeconds (endSeconds) },
                                                        allTracks, 512, 44100.0);
    return stats.peak;
}

} // namespace aurora::engine
