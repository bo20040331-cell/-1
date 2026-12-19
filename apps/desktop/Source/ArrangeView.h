// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/project/ProjectSettings.h"

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "AutomationLane.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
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

    std::vector<Track> tracks;
    std::vector<Clip> clips;
    double tempoBpm = 120.0;                               ///< at the start
    std::vector<aurora::project::TempoChange> tempoChanges;   ///< later steps (M3g); beats as in TempoChange
    int beatsPerBar = 4, beatUnit = 4;
    std::optional<std::pair<double, double>> loopRangeBeats; ///< Cycle positions are quarter-note beats, as in ProjectSettings.
    bool loopEnabled = false;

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
    std::function<void (juce::uint64 trackId, const juce::String& preset)> onSetInstrument;
    /** The "A" button of a track header: open the automation editor for that track (M4c). */
    std::function<void (juce::uint64 trackId)> onShowAutomation;
    /** The user clicked the ruler or an empty part of a lane at this time. */
    std::function<void (double seconds)> onPositionClicked;
    /** Shift-drag reports a quarter-note beat range for the Cycle command. */
    std::function<void (double startBeat, double endBeat)> onSetLoopRange;
    /** Right-click on the ruler (M3g): add a tempo change at the start of a
        bar (beat), or change / delete content.tempoChanges[index]. */
    std::function<void (double beat)> onAddTempoChange;
    std::function<void (int index)> onEditTempoChange;
    std::function<void (int index)> onDeleteTempoChange;

    /** The ruler's right-click menu at `seconds` (public for the smoke test);
        item ids: tempoMenuAdd, tempoMenuEdit, tempoMenuDelete. */
    enum { tempoMenuAdd = 1, tempoMenuEdit, tempoMenuDelete };
    juce::PopupMenu makeTempoMenu (double seconds) const;
    void handleTempoMenuResult (int itemId, double seconds);

    /** Beats <-> seconds as the timeline draws them (the content's tempo map). */
    const aurora::project::TempoMap& getTempoMap() const noexcept   { return tempoMap; }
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
    juce::Component& getLaneComponentForTesting() noexcept { return *lanes; }
    /** The ruler for the desktop smoke test's synthetic mouse gestures. */
    juce::Component& getRulerComponentForTesting() noexcept { return *ruler; }

    /** The automation editor below the lanes (M4c); shown while its content has a track. */
    void setAutomationContent (const AutomationContent&);
    AutomationLane& getAutomationLane() noexcept         { return *automationLane; }

    /** Moves the playback line. While playing, the view scrolls to keep it visible. */
    void setPlayheadSeconds (double seconds, bool playing);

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

    /** Lane x <-> project time, for the current zoom and scroll. */
    double xToSeconds (float x) const;
    float secondsToX (double seconds) const;

    static constexpr int headerWidth = 200;
    static constexpr int rulerHeight = 28;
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

    aurora::project::TempoMap tempoMap;   ///< built from content in setContent
    WaveformCache waveforms { *this };

    double pixelsPerSecond = 40.0;
    double viewStartSeconds = 0.0;
    int scrollY = 0;
    double playheadSeconds = 0.0;
    juce::uint64 selectedClipId = 0;
    std::vector<juce::uint64> selectedClipIds;
    std::optional<juce::Point<int>> dropPoint;   ///< lanes position of a file drag in progress

    juce::TextButton addTrackButton { "+ Audio" }, addInstrumentButton { "+ Synth" }, zoomOutButton { "-" }, zoomInButton { "+" };
    std::unique_ptr<Ruler> ruler;
    std::unique_ptr<Lanes> lanes;
    juce::Component headerArea;   // clips the headers
    std::vector<std::unique_ptr<TrackHeader>> headers;
    juce::ScrollBar hScroll { false }, vScroll { true };
    std::unique_ptr<AutomationLane> automationLane;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangeView)
};

} // namespace aurora::desktop
