// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "AutomationLane.h"

#include <functional>
#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace aurora::desktop
{

/** What the Arrange timeline shows. Built by AppController from the
    EditSession; the view never reads the engine itself. */
struct TimelineContent
{
    struct Track
    {
        juce::uint64 trackId = 0;
        juce::String name;
        bool muted = false;
        bool solo = false;
        bool recordArmed = false;
        bool instrument = false;   ///< has the built-in synth (MIDI clips go here)
        juce::String instrumentPreset; ///< display name shown in the instrument selector
    };

    /** A note drawn inside a MIDI clip (pitch, and beats from the content start). */
    struct Note
    {
        int pitch = 60;
        double startBeat = 0.0, lengthBeats = 1.0;
        bool operator== (const Note&) const;
    };

    struct Clip
    {
        juce::uint64 clipId = 0;
        int trackIndex = 0;
        juce::String name;
        juce::File source;
        double startSeconds = 0.0, lengthSeconds = 0.0, offsetSeconds = 0.0;
        double sourceSeconds = 0.0;   ///< offset + length may not exceed this (trim limit); 0 = no limit (MIDI)
        bool midi = false;            ///< a MIDI clip: no waveform, notes instead
        double contentStartBeat = 0.0;   ///< MIDI: the content beat at the clip's start
        std::vector<Note> notes;      ///< MIDI only
    };

    /** A chord of the song, drawn under the bar numbers. */
    struct Chord
    {
        double startSeconds = 0.0, endSeconds = 0.0;
        juce::String name;
        bool operator== (const Chord&) const;
    };

    std::vector<Track> tracks;
    std::vector<Clip> clips;
    std::vector<Chord> chords;
    double tempoBpm = 120.0;
    int beatsPerBar = 4, beatUnit = 4;

    bool operator== (const TimelineContent&) const;
};

struct ClipMoveRequest
{
    juce::uint64 clipId = 0, trackId = 0;
    double startSeconds = 0.0;
};

/** Waveform overviews of audio files, one per file, shared by all clips that
    play it. JUCE's AudioThumbnail reads the file on its own background thread
    and calls the listener when more of it is ready; drawing never waits. */
class WaveformCache
{
public:
    explicit WaveformCache (juce::ChangeListener&);
    ~WaveformCache();

    /** The thumbnail of a file, created (and loading in the background) on first use. */
    juce::AudioThumbnail& get (const juce::File&);

    /** Forgets thumbnails of files no longer in the list. */
    void keepOnly (const std::vector<juce::File>&);

    size_t size() const noexcept    { return thumbnails.size(); }

private:
    juce::ChangeListener& listener;
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache cache { 64 };
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbnails;
};

/** The multitrack timeline of the Arrange workspace: track headers with
    mute, solo and delete, a bar ruler, clips with their waveforms, the
    playback position, zoom and scrolling (M2a); selecting, dragging, trimming
    clips and dropping audio files (M2b). A drag only shows a preview; the
    change is reported once, when the mouse is released, so it is one command.

    Pure view, like TransportBar: it shows the content it is given and reports
    what the user wants through the callbacks; AppController turns those into
    commands. */
class ArrangeView final : public juce::Component,
                          public juce::FileDragAndDropTarget,
                          private juce::ScrollBar::Listener,
                          private juce::ChangeListener
{
public:
    ArrangeView();
    ~ArrangeView() override;

    std::function<void()> onAddTrack;
    std::function<void()> onAddInstrumentTrack;
    /** Double-click on an empty part of an instrument track's lane, at this time. */
    std::function<void (juce::uint64 trackId, double seconds)> onCreateMidiClip;
    /** Double-click on a MIDI clip: open it in the piano roll. */
    std::function<void (juce::uint64 clipId)> onOpenMidiClip;
    std::function<void (juce::uint64 trackId)> onDeleteTrack;
    std::function<void (juce::uint64 trackId, bool muted)> onSetMute;
    std::function<void (juce::uint64 trackId, bool solo)> onSetSolo;
    std::function<void (juce::uint64 trackId, bool armed)> onSetRecordArmed;
    /** A track header or lane was selected. Selection itself is view state. */
    std::function<void (juce::uint64 trackId)> onTrackSelected;
    std::function<void (juce::uint64 trackId, const juce::String& preset)> onSetInstrument;
    /** The "A" button of a track header: open the automation editor for that track (M4c). */
    std::function<void (juce::uint64 trackId)> onShowAutomation;
    /** One click on a clip (without Shift/Ctrl): it is now the only one meant. */
    std::function<void (juce::uint64 clipId)> onClipClicked;
    /** The user clicked the ruler or an empty part of a lane at this time. */
    std::function<void (double seconds)> onPositionClicked;
    /** A clip was dragged to another time and/or track. */
    std::function<void (juce::uint64 clipId, juce::uint64 trackId, double startSeconds)> onMoveClip;
    /** Several clips were dragged together; the controller commits them as one undo step. */
    std::function<void (std::vector<ClipMoveRequest>)> onMoveClips;
    /** A clip's left or right edge was dragged. */
    std::function<void (juce::uint64 clipId, double startSeconds, double lengthSeconds)> onTrimClip;
    /** Audio files were dropped: onto a track (trackId), or below the last one (trackId 0: new tracks). */
    std::function<void (const juce::StringArray& files, juce::uint64 trackId, double startSeconds)> onFilesDropped;

    /** The selected clip (click on a clip), 0 if none. Cleared when that clip disappears. */
    juce::uint64 getSelectedClipId() const noexcept   { return selectedClipId; }
    /** Track selected by clicking its header, 0 when none. */
    juce::uint64 getSelectedTrackId() const noexcept  { return selectedTrackId; }
    /** Track whose record indicator is lit in the UI: selection wins, otherwise a stored armed track. */
    juce::uint64 getVisuallyArmedTrackId() const noexcept
    {
        if (selectedTrackId != 0)
            return selectedTrackId;
        const auto it = std::find_if (content.tracks.begin(), content.tracks.end(), [] (const auto& t) { return t.recordArmed; });
        return it == content.tracks.end() ? 0 : it->trackId;
    }
    bool isTrackVisuallyArmed (juce::uint64 id) const noexcept
    {
        if (selectedTrackId != 0)
            return selectedTrackId == id;
        return std::any_of (content.tracks.begin(), content.tracks.end(), [id] (const auto& t)
                            { return t.trackId == id && t.recordArmed; });
    }
    /** Independent UI-facing query used to verify the displayed record indicators. */
    size_t getNumVisuallyArmedTracks() const noexcept
    {
        return (size_t) std::count_if (content.tracks.begin(), content.tracks.end(), [this] (const auto& t)
                                       { return isTrackVisuallyArmed (t.trackId); });
    }
    const std::vector<juce::uint64>& getSelectedClipIds() const noexcept { return selectedClipIds; }
    void setSelectedClipId (juce::uint64);
    void setSelectedClipIds (std::vector<juce::uint64>);
    void selectAllClips();
    void clearSelection() { setSelectedClipIds ({}); }

    /** Hold Alt while dragging to turn this off: clip edges snap to beats
        within this many pixels. */
    static constexpr float snapPixels = 8.0f;

    /** Nearest beat to `seconds` if it is within snapPixels, else `seconds`. */
    double snapToBeat (double seconds) const;

    // FileDragAndDropTarget
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int x, int y) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

    /** Which track a y position in the lanes is over; -1 below the last track. */
    int trackIndexAtLaneY (int y) const;

    void setContent (const TimelineContent&);
    const TimelineContent& getContent() const noexcept   { return content; }

    /** The clip lanes for the desktop smoke test's synthetic mouse gestures. */
    juce::Component& getLaneComponentForTesting() noexcept;

    /** The automation editor below the lanes (M4c); shown while its content has a track. */
    void setAutomationContent (const AutomationContent&);
    AutomationLane& getAutomationLane() noexcept         { return *automationLane; }

    /** Moves the playback line. While playing, the view scrolls to keep it visible. */
    void setPlayheadSeconds (double seconds, bool playing);

    /** While recording: where the take started (the bottom track shows it growing
        up to the playback line); -1 when not recording. */
    void setRecordingStartSeconds (double seconds, juce::uint64 trackId = 0);
    void setRecordingPeaks (std::vector<std::pair<float, float>> peaks);

    //==============================================================================
    // Zoom (horizontal) and scrolling

    static constexpr double minPixelsPerSecond = 2.0;
    static constexpr double maxPixelsPerSecond = 2000.0;

    double getPixelsPerSecond() const noexcept   { return pixelsPerSecond; }
    double getViewStartSeconds() const noexcept  { return viewStartSeconds; }

    /** Zooms by `factor` keeping the time under x (in lane coordinates) in place. */
    void zoomBy (double factor, int anchorX);
    void zoomIn()                                { zoomBy (1.5, -1); }
    void zoomOut()                               { zoomBy (1.0 / 1.5, -1); }
    /** Shows the whole project. */
    void zoomToFit();
    /** Shows the selected clips as large as they fit; the whole song if none is selected. */
    void zoomToSelection();
    juce::Button& getFitButton() noexcept          { return fitButton; }

    /** Lane x <-> project time, for the current zoom and scroll. */
    double xToSeconds (float x) const;
    float secondsToX (double seconds) const;

    static constexpr int headerWidth = 200;
    static constexpr int barRowHeight = 28, chordRowHeight = 16, rulerHeight = barRowHeight + chordRowHeight;
    static constexpr int trackHeight = 76;
    static constexpr int scrollBarSize = 12;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class TrackHeader;
    class Ruler;
    class Lanes;

    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;   // a waveform loaded more

    void updateScrollBars();
    void layoutHeaders();
    void setViewStart (double seconds);
    double getVisibleSeconds() const;
    double getTotalSeconds() const;
    int getLaneWidth() const;
    int getContentHeight() const;
    void handleWheel (const juce::MouseEvent&, const juce::MouseWheelDetails&, bool overLanes);

    TimelineContent content;
    WaveformCache waveforms { *this };

    double pixelsPerSecond = 40.0;
    double viewStartSeconds = 0.0;
    int scrollY = 0;
    double playheadSeconds = 0.0;
    double recordingStartSeconds = -1.0;
    juce::uint64 recordingTrackId = 0;
    std::vector<std::pair<float, float>> recordingPeaks;
    juce::uint64 selectedClipId = 0;
    juce::uint64 selectedTrackId = 0;
    std::vector<juce::uint64> selectedClipIds;
    std::optional<juce::Point<int>> dropPoint;   ///< lanes position of a file drag in progress

    juce::TextButton addTrackButton { "+ Audio" }, addInstrumentButton { "+ Synth" }, zoomOutButton { "-" }, zoomInButton { "+" }, fitButton;
    std::unique_ptr<Ruler> ruler;
    std::unique_ptr<Lanes> lanes;
    juce::Component headerArea;   // clips the headers
    std::vector<std::unique_ptr<TrackHeader>> headers;
    juce::ScrollBar hScroll { false }, vScroll { true };
    std::unique_ptr<AutomationLane> automationLane;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangeView)
};

} // namespace aurora::desktop


