// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace aurora::desktop
{

/** One note as the piano roll shows it. Beats are from the start of the
    clip's content (like engine::MidiNoteInfo). */
struct PianoRollNote
{
    int pitch = 60;
    double startBeat = 0.0;
    double lengthBeats = 1.0;
    int velocity = 100;

    bool operator== (const PianoRollNote&) const;
    /** Same pitch and start: identifies a note in a clip. */
    bool samePlace (const PianoRollNote&) const;
};

/** What the piano roll shows: one MIDI clip. clipId 0 = no clip open. */
struct PianoRollContent
{
    juce::uint64 clipId = 0;
    juce::String title;                     ///< e.g. "Track 2 - MIDI"
    double contentStartBeat = 0.0;          ///< the part of the content the clip plays
    double contentEndBeat = 4.0;
    double beatsPerBar = 4.0;               ///< quarter-note beats per bar (numerator * 4 / denominator)
    std::vector<PianoRollNote> notes;

    bool operator== (const PianoRollContent&) const;
};

/** The piano roll of the Compose workspace (M3a): a keyboard on the left, a
    beat grid, and the notes of one MIDI clip.

    - Click an empty spot inside the clip: add a note there (as long as the
      last note drawn). The darker area outside the clip is not played.
    - Click a note: select it and hear it (Shift: add to the selection).
      Drag on an empty spot: select the notes inside the rectangle.
    - Velocity lane below the grid: drag a bar up or down to change how
      loud that note is (all selected notes if it is selected).
    - Quantize button (or Q): move the selected notes (all if none is
      selected) to the grid.
    - Drag a note: move the selected notes in time and pitch. Drag its right
      edge: change their length. Times snap to the grid; hold Alt not to snap.
    - Double-click or right-click a note: delete it. Delete key: AppController
      deletes the selected notes.

    Pure view: a drag only shows a preview; on release one change is reported
    through the callbacks, which AppController turns into one command. */
class PianoRollView final : public juce::Component,
                            private juce::ScrollBar::Listener
{
public:
    PianoRollView();
    ~PianoRollView() override;

    std::function<void (juce::uint64 clipId, PianoRollNote)> onAddNote;
    std::function<void (juce::uint64 clipId, std::vector<PianoRollNote> from, std::vector<PianoRollNote> to)> onChangeNotes;
    std::function<void (juce::uint64 clipId, std::vector<PianoRollNote>)> onDeleteNotes;
    /** Quantize button: the selected notes (all notes if none is selected) to the grid. */
    std::function<void (juce::uint64 clipId, std::vector<PianoRollNote> selected, double gridBeats)> onQuantize;
    /** A note should sound while the mouse holds it (clicking, adding, dragging to another pitch). */
    std::function<void (int pitch, int velocity)> onPreviewNote;
    std::function<void()> onStopPreview;

    void setContent (const PianoRollContent&);
    const PianoRollContent& getContent() const noexcept         { return content; }

    /** Selected notes (by value). Kept across content updates while they exist. */
    const std::vector<PianoRollNote>& getSelectedNotes() const noexcept   { return selected; }
    void setSelectedNotes (std::vector<PianoRollNote>);
    void selectAll();

    /** Grid in beats (1 = quarter note). Default 1/4 beat (sixteenth notes). */
    double getGridBeats() const noexcept                        { return gridBeats; }

    /** Quantize options next to the Quantize button (M3e): strength 0-1 and
        whether note ends move too. The setters are for tests. */
    double getQuantizeStrength() const noexcept   { return 1.0 - 0.25 * (strengthBox.getSelectedId() - 1); }
    bool getQuantizeLengths() const noexcept      { return lengthsButton.getToggleState(); }
    void setQuantizeOptions (double strength, bool lengths);
    void setGridBeats (double);

    /** Grid snapping of a beat position (down to the grid line before it). */
    double snapBeat (double beat) const;

    static constexpr int keyboardWidth = 56;
    static constexpr int rulerHeight = 24;
    static constexpr int toolbarHeight = 34;
    static constexpr int rowHeight = 14;
    static constexpr int scrollBarSize = 12;
    static constexpr int numRows = 128;
    static constexpr int velocityHeight = 72;

    /** Grid area coordinates <-> beats and pitches. */
    double xToBeat (float x) const;
    float beatToX (double beat) const;
    int yToPitch (float y) const;
    float pitchToY (int pitch) const;

    /** Scrolls so that the pitch is in the middle of the view. */
    void centreOnPitch (int pitch);

    /** The note grid and the velocity lane (coordinates as xToBeat/pitchToY),
        so the smoke test can drive them with real mouse gestures. */
    juce::Component& getGridComponent() noexcept;
    juce::Component& getKeyboardComponent() noexcept;
    juce::Component& getVelocityComponent() noexcept;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class Grid;
    class Keyboard;
    class Ruler;
    class VelocityLane;

    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void updateScrollBars();
    int gridWidth() const;
    int gridHeight() const;

    PianoRollContent content;
    std::vector<PianoRollNote> selected;
    double gridBeats = 0.25;
    double lastLengthBeats = 1.0;
    double pixelsPerBeat = 80.0;
    double viewStartBeat = 0.0;
    int scrollY = 0;
    int pitchToCentre = 60;   ///< applied once the grid has a size
    bool centred = false;
    juce::Rectangle<int> velocityLabelArea;

    juce::Label titleLabel;
    juce::ComboBox gridBox;
    juce::TextButton zoomOutButton { "-" }, zoomInButton { "+" }, quantizeButton { "Quantize" }, lengthsButton { "Lengths" };
    juce::ComboBox strengthBox;
    std::unique_ptr<Grid> grid;
    std::unique_ptr<Keyboard> keyboard;
    std::unique_ptr<Ruler> ruler;
    std::unique_ptr<VelocityLane> velocityLane;
    juce::ScrollBar hScroll { false }, vScroll { true };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRollView)
};

} // namespace aurora::desktop
