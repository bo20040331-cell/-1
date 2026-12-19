// SPDX-License-Identifier: AGPL-3.0-only
#include "PianoRollView.h"

#include "Theme.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

namespace aurora::desktop
{

namespace
{
    constexpr double tolerance = 1.0e-6;

    const juce::Colour whiteRow  { 0xff1b1e25 };
    const juce::Colour blackRow  { 0xff16181e };
    const juce::Colour noteColour { 0xff6fd3c7 };
    const juce::Colour outsideColour { 0xaa0e0f13 };

    bool isBlackKey (int pitch)
    {
        const auto n = pitch % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    juce::String pitchName (int pitch)
    {
        return juce::MidiMessage::getMidiNoteName (pitch, true, true, 4);   // 60 = C4
    }

    bool containsNote (const std::vector<PianoRollNote>& notes, const PianoRollNote& n)
    {
        return std::any_of (notes.begin(), notes.end(), [&n] (const PianoRollNote& x) { return x.samePlace (n); });
    }

    void setupButton (juce::Button& b)   { b.setWantsKeyboardFocus (false); }
}

bool PianoRollNote::samePlace (const PianoRollNote& o) const
{
    return pitch == o.pitch && std::abs (startBeat - o.startBeat) < tolerance;
}

bool PianoRollNote::operator== (const PianoRollNote& o) const
{
    return samePlace (o) && velocity == o.velocity && std::abs (lengthBeats - o.lengthBeats) < tolerance;
}

bool PianoRollContent::operator== (const PianoRollContent& o) const
{
    return clipId == o.clipId && title == o.title && std::abs (beatsPerBar - o.beatsPerBar) < tolerance
        && std::abs (contentStartBeat - o.contentStartBeat) < tolerance
        && std::abs (contentEndBeat - o.contentEndBeat) < tolerance
        && notes == o.notes;
}

//==============================================================================
/** Bar and beat numbers above the grid. */
class PianoRollView::Ruler final : public juce::Component
{
public:
    explicit Ruler (PianoRollView& o) : owner (o) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panelRaised);
        const auto& c = owner.content;
        const auto perBar = std::max (0.25, c.beatsPerBar);
        const auto firstBeat = std::max (0.0, owner.xToBeat (0.0f));
        const auto lastBeat = owner.xToBeat ((float) getWidth());

        g.setFont (juce::FontOptions (12.0f));
        // Bar lines with bar numbers (a bar can end between quarter beats, e.g. 7/8).
        for (auto bar = (int) std::floor (firstBeat / perBar); bar * perBar <= lastBeat; ++bar)
        {
            const auto x = owner.beatToX (bar * perBar);
            g.setColour (theme::text);
            g.drawVerticalLine ((int) x, 0.0f, (float) getHeight());
            g.drawText (juce::String (bar + 1), (int) x + 3, 0, 60, getHeight() - 4, juce::Justification::bottomLeft, false);
        }
        // Quarter-beat ticks inside each bar.
        for (auto beat = std::floor (firstBeat); beat <= lastBeat; beat += 1.0)
        {
            const auto bar = std::floor (beat / perBar + tolerance);
            const auto inBar = beat - bar * perBar;
            if (inBar < tolerance)
                continue;   // drawn as a bar line above
            const auto x = owner.beatToX (beat);
            g.setColour (theme::dimText);
            g.drawVerticalLine ((int) x, (float) getHeight() * 0.6f, (float) getHeight());
            if (owner.pixelsPerBeat > 50.0)
                g.drawText (juce::String ((int) bar + 1) + "." + juce::String ((int) std::round (inBar) + 1),
                            (int) x + 3, 0, 60, getHeight() - 4, juce::Justification::bottomLeft, false);
        }
        g.setColour (theme::outline);
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
    }

private:
    PianoRollView& owner;
};

//==============================================================================
/** Piano keys with the C notes labelled. */
class PianoRollView::Keyboard final : public juce::Component
{
public:
    explicit Keyboard (PianoRollView& o) : owner (o) {}

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isLeftButtonDown())
            previewPitchAt (e.position.y);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isLeftButtonDown())
            previewPitchAt (e.position.y);
    }

    void mouseUp (const juce::MouseEvent&) override   { stopPreview(); }

    void stopPreview()
    {
        if (previewingPitch >= 0 && owner.onStopPreview)
            owner.onStopPreview();
        previewingPitch = -1;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        for (int pitch = 0; pitch < numRows; ++pitch)
        {
            const auto y = owner.pitchToY (pitch);
            if (y > (float) getHeight() || y + rowHeight < 0.0f)
                continue;

            const juce::Rectangle<float> key (0.0f, y, (float) getWidth(), (float) rowHeight);
            g.setColour (pitch == previewingPitch ? theme::accent
                                                  : isBlackKey (pitch) ? juce::Colour (0xff2a2d35) : juce::Colour (0xffcfd5e0));
            g.fillRect (key.reduced (0.0f, 0.5f));

            if (pitch % 12 == 0)
            {
                g.setColour (juce::Colour (0xff15171c));
                g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                g.drawText (pitchName (pitch), key.withTrimmedRight (4.0f), juce::Justification::centredRight, false);
            }
        }
    }

private:
    void previewPitchAt (float y)
    {
        const auto pitch = juce::jlimit (0, 127, owner.yToPitch (y));
        if (pitch == previewingPitch)
            return;

        if (previewingPitch >= 0 && owner.onStopPreview)
            owner.onStopPreview();
        previewingPitch = pitch;
        if (owner.onPreviewNote)
            owner.onPreviewNote (pitch, 100);
        repaint();
    }

    PianoRollView& owner;
    int previewingPitch = -1;
};

//==============================================================================
/** The notes and the beat grid; all note editing happens here. */
class PianoRollView::Grid final : public juce::Component
{
public:
    explicit Grid (PianoRollView& o) : owner (o) { setWantsKeyboardFocus (false); }

    void paint (juce::Graphics& g) override
    {
        const auto& c = owner.content;
        g.fillAll (theme::background);

        if (c.clipId == 0)
        {
            g.setColour (theme::dimText);
            g.setFont (juce::FontOptions (14.0f));
            g.drawText ("Double-click a MIDI clip in Arrange (or click + Synth) to edit notes here. Click the piano keys to hear a note; click in the grid to add a note.",
                        getLocalBounds().reduced (24), juce::Justification::centred, true);
            return;
        }

        for (int pitch = 0; pitch < numRows; ++pitch)
        {
            const auto y = owner.pitchToY (pitch);
            if (y > (float) getHeight() || y + rowHeight < 0.0f)
                continue;
            g.setColour (isBlackKey (pitch) ? blackRow : whiteRow);
            g.fillRect (0.0f, y, (float) getWidth(), (float) rowHeight);
            if (pitch % 12 == 0)
            {
                g.setColour (theme::outline);
                g.drawHorizontalLine ((int) (y + rowHeight) - 1, 0.0f, (float) getWidth());
            }
        }

        // Grid lines: bars strong, beats medium, grid steps faint.
        const auto perBar = std::max (0.25, c.beatsPerBar);
        const auto step = owner.gridBeats;
        const auto first = std::floor (owner.xToBeat (0.0f) / step) * step;
        const auto last = owner.xToBeat ((float) getWidth());
        if (step * owner.pixelsPerBeat >= 4.0)
        {
            for (auto beat = first; beat <= last; beat += step)
            {
                const auto x = (int) owner.beatToX (beat);
                const auto whole = std::abs (beat - std::round (beat)) < tolerance;
                const auto inBar = beat - std::floor (beat / perBar + tolerance) * perBar;
                const auto bar = std::abs (inBar) < tolerance;
                g.setColour (bar ? theme::outline.brighter (0.3f) : whole ? theme::outline : theme::outline.withAlpha (0.4f));
                g.drawVerticalLine (x, 0.0f, (float) getHeight());
            }
        }

        // Outside the part of the content the clip plays.
        g.setColour (outsideColour);
        const auto startX = owner.beatToX (c.contentStartBeat);
        const auto endX = owner.beatToX (c.contentEndBeat);
        if (startX > 0.0f)
            g.fillRect (0.0f, 0.0f, startX, (float) getHeight());
        if (endX < (float) getWidth())
            g.fillRect (endX, 0.0f, (float) getWidth() - endX, (float) getHeight());

        if (c.clipId == 0)
        {
            g.setColour (theme::dimText);
            g.setFont (juce::FontOptions (15.0f));
            g.drawText ("No MIDI clip open. In Arrange, add an instrument track (Ctrl+Shift+T), double-click its lane "
                        "to create a MIDI clip, then double-click the clip to edit it here.",
                        getLocalBounds().reduced (40), juce::Justification::centred, true);
            return;
        }

        for (const auto& n : notesToDraw())
        {
            const auto box = noteBox (n);
            if (! box.intersects (getLocalBounds().toFloat()))
                continue;

            const bool isSelected = containsNote (owner.selected, n) || (drag && drag->moved && containsNote (drag->preview, n));
            const auto inside = n.startBeat < c.contentEndBeat && n.startBeat + n.lengthBeats > c.contentStartBeat;
            const auto shade = 0.45f + 0.55f * (float) n.velocity / 127.0f;   // louder notes are brighter
            g.setColour (noteColour.withMultipliedBrightness (shade).withMultipliedAlpha (inside ? 1.0f : 0.4f));
            g.fillRoundedRectangle (box, 2.0f);
            g.setColour (isSelected ? theme::text : juce::Colour (0xff0e0f13));
            g.drawRoundedRectangle (box.reduced (0.5f), 2.0f, isSelected ? 2.0f : 1.0f);
        }

        if (band)
        {
            g.setColour (theme::accent.withAlpha (0.15f));
            g.fillRect (*band);
            g.setColour (theme::accent);
            g.drawRect (*band, 1.0f);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto [note, edge] = hitTestNote (e.position);
        setMouseCursor (note == nullptr ? juce::MouseCursor::NormalCursor
                        : edge ? juce::MouseCursor::LeftRightResizeCursor
                               : juce::MouseCursor::DraggingHandCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag.reset();
        const auto clipId = owner.content.clipId;
        if (clipId == 0)
            return;

        const auto [note, edge] = hitTestNote (e.position);

        if (note == nullptr)
        {
            if (e.mods.isPopupMenu())
                return;

            // Add a note on release, or select with a rectangle if the mouse is dragged.
            const bool extend = e.mods.isShiftDown() || e.mods.isCtrlDown() || e.mods.isCommandDown();
            emptyClick = EmptyClick { e.position, e.mods.isAltDown(), extend ? owner.selected : std::vector<PianoRollNote>{}, false };
            const auto pitch = juce::jlimit (0, 127, owner.yToPitch (e.position.y));
            previewPitch (pitch, 100);
            return;
        }

        const auto hit = *note;
        if (e.mods.isPopupMenu())
        {
            deleteNote (hit);
            return;
        }

        if (e.mods.isShiftDown() || e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            if (containsNote (owner.selected, hit))
                owner.selected.erase (std::remove_if (owner.selected.begin(), owner.selected.end(),
                                                      [&hit] (const PianoRollNote& x) { return x.samePlace (hit); }),
                                      owner.selected.end());
            else
                owner.selected.push_back (hit);
        }
        else if (! containsNote (owner.selected, hit))
        {
            owner.selected = { hit };
        }

        // Drag every selected note that is still in the clip.
        std::vector<PianoRollNote> moving;
        for (const auto& n : owner.content.notes)
            if (containsNote (owner.selected, n))
                moving.push_back (n);

        if (! moving.empty() && containsNote (moving, hit))
            drag = Drag { edge, hit, moving, moving, false };
        previewPitch (hit.pitch, hit.velocity);
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (const auto [note, edge] = hitTestNote (e.position); note != nullptr)
            deleteNote (*note);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (emptyClick)
        {
            if (! emptyClick->selecting && e.getDistanceFromDragStart() < 3)
                return;

            emptyClick->selecting = true;
            stopPreview();
            band = juce::Rectangle<float> (emptyClick->start, e.position);
            auto selection = emptyClick->keep;
            for (const auto& n : owner.content.notes)
                if (noteBox (n).intersects (*band) && ! containsNote (selection, n))
                    selection.push_back (n);
            owner.selected = std::move (selection);
            repaint();
            return;
        }

        if (! drag || (! drag->moved && e.getDistanceFromDragStart() < 3))
            return;

        drag->moved = true;
        const bool snap = ! e.mods.isAltDown();
        const auto& anchor = drag->anchor;
        const auto beatDelta = owner.xToBeat (e.position.x) - owner.xToBeat ((float) e.getMouseDownX());

        if (drag->resize)
        {
            auto newEnd = anchor.startBeat + anchor.lengthBeats + beatDelta;
            if (snap)
                newEnd = std::round (newEnd / owner.gridBeats) * owner.gridBeats;
            const auto lengthDelta = std::max (newEnd - anchor.startBeat, minLength (snap)) - anchor.lengthBeats;

            for (size_t i = 0; i < drag->original.size(); ++i)
                drag->preview[i].lengthBeats = std::max (minLength (snap), drag->original[i].lengthBeats + lengthDelta);
        }
        else
        {
            auto newStart = anchor.startBeat + beatDelta;
            if (snap)
                newStart = std::round (newStart / owner.gridBeats) * owner.gridBeats;
            auto timeDelta = newStart - anchor.startBeat;
            auto pitchDelta = owner.yToPitch (e.position.y) - owner.yToPitch ((float) e.getMouseDownY());

            // Keep every note inside 0-127 and at beat 0 or later.
            for (const auto& n : drag->original)
            {
                timeDelta = std::max (timeDelta, -n.startBeat);
                pitchDelta = juce::jlimit (-n.pitch, 127 - n.pitch, pitchDelta);
            }

            for (size_t i = 0; i < drag->original.size(); ++i)
            {
                drag->preview[i].startBeat = drag->original[i].startBeat + timeDelta;
                drag->preview[i].pitch = drag->original[i].pitch + pitchDelta;
            }

            if (anchor.pitch + pitchDelta != previewingPitch)
                previewPitch (anchor.pitch + pitchDelta, anchor.velocity);   // hear the new pitch
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        stopPreview();

        if (emptyClick)
        {
            const auto click = *emptyClick;
            emptyClick.reset();
            band.reset();
            repaint();

            if (! click.selecting)
                addNoteAt (click.start, click.noSnap);
            return;
        }

        if (! drag)
            return;

        const auto finished = *drag;
        drag.reset();
        repaint();

        if (! finished.moved || finished.preview == finished.original)
            return;

        if (finished.resize)
            owner.lastLengthBeats = finished.preview.front().lengthBeats;

        owner.selected = finished.preview;
        if (owner.onChangeNotes)
            owner.onChangeNotes (owner.content.clipId, finished.original, finished.preview);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown())
        {
            const auto anchor = owner.xToBeat (e.position.x);
            owner.pixelsPerBeat = juce::jlimit (8.0, 600.0, owner.pixelsPerBeat * (w.deltaY > 0 ? 1.25 : 0.8));
            owner.viewStartBeat = std::max (0.0, anchor - e.position.x / owner.pixelsPerBeat);
        }
        else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        {
            const auto delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
            owner.viewStartBeat = std::max (0.0, owner.viewStartBeat - delta * 400.0 / owner.pixelsPerBeat);
        }
        else
        {
            owner.scrollY = juce::jlimit (0, std::max (0, numRows * rowHeight - getHeight()),
                                          owner.scrollY - (int) (w.deltaY * 300.0f));
        }
        owner.updateScrollBars();
        owner.repaint();
    }

private:
    struct EmptyClick
    {
        juce::Point<float> start;
        bool noSnap;
        std::vector<PianoRollNote> keep;   ///< Shift: the selection to add to
        bool selecting;
    };

    void addNoteAt (juce::Point<float> p, bool noSnap)
    {
        PianoRollNote n;
        n.pitch = juce::jlimit (0, 127, owner.yToPitch (p.y));
        n.startBeat = std::max (0.0, noSnap ? owner.xToBeat (p.x) : owner.snapBeat (owner.xToBeat (p.x)));
        n.lengthBeats = owner.lastLengthBeats;
        if (n.startBeat < owner.content.contentStartBeat - tolerance || n.startBeat >= owner.content.contentEndBeat - tolerance)
            return;   // outside the part the clip plays: the note would not be heard
        owner.selected = { n };
        if (owner.onAddNote)
            owner.onAddNote (owner.content.clipId, n);
    }

    void previewPitch (int pitch, int velocity)
    {
        previewingPitch = pitch;
        if (owner.onPreviewNote)
            owner.onPreviewNote (pitch, velocity);
    }

    void stopPreview()
    {
        if (previewingPitch >= 0 && owner.onStopPreview)
            owner.onStopPreview();
        previewingPitch = -1;
    }

    struct Drag
    {
        bool resize;
        PianoRollNote anchor;   ///< the note under the mouse
        std::vector<PianoRollNote> original, preview;
        bool moved;
    };

    double minLength (bool snap) const
    {
        return snap ? owner.gridBeats : 1.0 / 64.0;
    }

    /** The notes as they would be after the drag in progress. */
    std::vector<PianoRollNote> notesToDraw() const
    {
        if (! drag || ! drag->moved)
            return owner.content.notes;

        std::vector<PianoRollNote> result;
        for (const auto& n : owner.content.notes)
            if (! containsNote (drag->original, n))
                result.push_back (n);
        result.insert (result.end(), drag->preview.begin(), drag->preview.end());
        return result;
    }

    juce::Rectangle<float> noteBox (const PianoRollNote& n) const
    {
        const auto x1 = owner.beatToX (n.startBeat);
        const auto x2 = owner.beatToX (n.startBeat + n.lengthBeats);
        return { x1, owner.pitchToY (n.pitch) + 1.0f, std::max (3.0f, x2 - x1), (float) rowHeight - 2.0f };
    }

    /** The topmost note under a point, and whether the point is on its right edge. */
    std::pair<const PianoRollNote*, bool> hitTestNote (juce::Point<float> p) const
    {
        const auto& notes = owner.content.notes;
        for (auto it = notes.rbegin(); it != notes.rend(); ++it)
        {
            const auto box = noteBox (*it);
            if (box.contains (p))
                return { &*it, p.x > box.getRight() - std::min (6.0f, box.getWidth() / 3.0f) };
        }
        return { nullptr, false };
    }

    void deleteNote (PianoRollNote n)
    {
        owner.selected.clear();
        repaint();
        // Deleting changes the content; report after the mouse event has finished.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PianoRollView> (&owner), n,
                                          clipId = owner.content.clipId]
        {
            if (safe != nullptr && safe->onDeleteNotes)
                safe->onDeleteNotes (clipId, { n });
        });
    }

    PianoRollView& owner;
    std::optional<Drag> drag;
    std::optional<EmptyClick> emptyClick;
    std::optional<juce::Rectangle<float>> band;
    int previewingPitch = -1;
};

//==============================================================================
/** One bar per note: its velocity. Drag a bar to change it. */
class PianoRollView::VelocityLane final : public juce::Component
{
public:
    explicit VelocityLane (PianoRollView& o) : owner (o) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panelRaised.darker (0.3f));
        g.setColour (theme::outline);
        g.drawHorizontalLine (0, 0.0f, (float) getWidth());

        for (const auto& n : notesToDraw())
        {
            const auto x = owner.beatToX (n.startBeat);
            if (x < -6.0f || x > (float) getWidth())
                continue;
            const auto h = (float) (getHeight() - 6) * (float) n.velocity / 127.0f;
            const bool sel = containsNote (owner.selected, n);
            g.setColour (sel ? theme::text : noteColour.withMultipliedBrightness (0.45f + 0.55f * (float) n.velocity / 127.0f));
            g.fillRect (x, (float) getHeight() - h, 4.0f, h);
            g.fillEllipse (x - 2.0f, (float) getHeight() - h - 3.0f, 8.0f, 6.0f);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag.reset();
        const auto* hit = noteAt (e.position.x);
        if (hit == nullptr || owner.content.clipId == 0)
            return;

        std::vector<PianoRollNote> targets;
        if (containsNote (owner.selected, *hit))
        {
            for (const auto& n : owner.content.notes)
                if (containsNote (owner.selected, n))
                    targets.push_back (n);
        }
        else
        {
            targets = { *hit };
            owner.selected = { *hit };
            owner.repaint();
        }
        drag = Drag { *hit, targets, targets };
        mouseDrag (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag)
            return;

        const auto value = juce::jlimit (1, 127, (int) std::round (127.0 * (1.0 - (e.position.y - 3.0) / (getHeight() - 6))));
        const auto delta = value - drag->anchor.velocity;
        for (size_t i = 0; i < drag->original.size(); ++i)
            drag->preview[i].velocity = juce::jlimit (1, 127, drag->original[i].velocity + delta);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (! drag)
            return;
        const auto finished = *drag;
        drag.reset();
        repaint();

        if (finished.preview == finished.original)
            return;
        owner.selected = finished.preview;
        if (owner.onChangeNotes)
            owner.onChangeNotes (owner.content.clipId, finished.original, finished.preview);
    }

private:
    struct Drag
    {
        PianoRollNote anchor;
        std::vector<PianoRollNote> original, preview;
    };

    std::vector<PianoRollNote> notesToDraw() const
    {
        if (! drag)
            return owner.content.notes;
        std::vector<PianoRollNote> result;
        for (const auto& n : owner.content.notes)
            if (! containsNote (drag->original, n))
                result.push_back (n);
        result.insert (result.end(), drag->preview.begin(), drag->preview.end());
        return result;
    }

    /** The note whose bar is nearest to x (within 6 pixels), preferring selected ones. */
    const PianoRollNote* noteAt (float x) const
    {
        const PianoRollNote* best = nullptr;
        float bestDistance = 6.0f;
        for (const auto& n : owner.content.notes)
        {
            const auto d = std::abs (owner.beatToX (n.startBeat) + 2.0f - x);
            if (d < bestDistance || (best != nullptr && d <= bestDistance + 0.01f && containsNote (owner.selected, n)))
            {
                best = &n;
                bestDistance = d;
            }
        }
        return best;
    }

    PianoRollView& owner;
    std::optional<Drag> drag;
};

//==============================================================================
PianoRollView::PianoRollView()
    : grid (std::make_unique<Grid> (*this)), keyboard (std::make_unique<Keyboard> (*this)), ruler (std::make_unique<Ruler> (*this)),
      velocityLane (std::make_unique<VelocityLane> (*this))
{
    titleLabel.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, theme::text);
    addAndMakeVisible (titleLabel);

    gridBox.addItem ("Grid 1/4", 1);
    gridBox.addItem ("Grid 1/8", 2);
    gridBox.addItem ("Grid 1/16", 3);
    gridBox.addItem ("Grid 1/32", 4);
    gridBox.setSelectedId (3, juce::dontSendNotification);
    gridBox.setWantsKeyboardFocus (false);
    gridBox.setTooltip ("Notes snap to this grid (hold Alt while dragging not to snap)");
    gridBox.onChange = [this] { setGridBeats (1.0 / (1 << (gridBox.getSelectedId() - 1))); };
    addAndMakeVisible (gridBox);

    strengthBox.addItem ("100%", 1);
    strengthBox.addItem ("75%", 2);
    strengthBox.addItem ("50%", 3);
    strengthBox.addItem ("25%", 4);
    strengthBox.setSelectedId (1, juce::dontSendNotification);
    strengthBox.setWantsKeyboardFocus (false);
    strengthBox.setTooltip ("Quantize strength: how far notes move towards the grid");
    addAndMakeVisible (strengthBox);

    lengthsButton.setClickingTogglesState (true);
    lengthsButton.setTooltip ("Quantize also moves note ends to the grid");
    lengthsButton.setColour (juce::TextButton::buttonOnColourId, theme::accent);

    quantizeButton.setTooltip ("Move the selected notes (all notes if none is selected) to the grid (Q)");
    quantizeButton.onClick = [this]
    {
        if (content.clipId != 0 && onQuantize)
            onQuantize (content.clipId, selected, gridBeats);
    };

    for (auto* b : { &zoomOutButton, &zoomInButton, &quantizeButton, &lengthsButton })
    {
        setupButton (*b);
        addAndMakeVisible (*b);
    }
    zoomOutButton.setTooltip ("Zoom out (Ctrl+wheel)");
    zoomInButton.setTooltip ("Zoom in (Ctrl+wheel)");
    zoomOutButton.onClick = [this] { pixelsPerBeat = std::max (8.0, pixelsPerBeat * 0.8); updateScrollBars(); repaint(); };
    zoomInButton.onClick = [this] { pixelsPerBeat = std::min (600.0, pixelsPerBeat * 1.25); updateScrollBars(); repaint(); };

    addAndMakeVisible (*ruler);
    addAndMakeVisible (*keyboard);
    addAndMakeVisible (*grid);
    addAndMakeVisible (*velocityLane);

    for (auto* s : { &hScroll, &vScroll })
    {
        s->setAutoHide (false);
        s->addListener (this);
        addAndMakeVisible (*s);
    }

    setContent ({});
    centreOnPitch (60);
}

PianoRollView::~PianoRollView()
{
    hScroll.removeListener (this);
    vScroll.removeListener (this);
}

void PianoRollView::setContent (const PianoRollContent& newContent)
{
    const bool otherClip = newContent.clipId != content.clipId;
    if (otherClip)
        keyboard->stopPreview();
    content = newContent;

    if (otherClip)
    {
        selected.clear();
        viewStartBeat = std::max (0.0, content.contentStartBeat);
        int pitch = 60;
        if (! content.notes.empty())
        {
            int sum = 0;
            for (const auto& n : content.notes)
                sum += n.pitch;
            pitch = sum / (int) content.notes.size();
        }
        centreOnPitch (pitch);
    }
    else
    {
        // Keep selected notes that still exist (with their current values).
        std::vector<PianoRollNote> still;
        for (const auto& n : content.notes)
            if (containsNote (selected, n))
                still.push_back (n);
        selected = std::move (still);
    }

    titleLabel.setText (content.clipId == 0 ? juce::String ("Piano Roll") : "Piano Roll - " + content.title, juce::dontSendNotification);
    updateScrollBars();
    repaint();
}

void PianoRollView::setSelectedNotes (std::vector<PianoRollNote> notes)
{
    selected = std::move (notes);
    repaint();
}

void PianoRollView::selectAll()
{
    selected = content.notes;
    repaint();
}

void PianoRollView::setGridBeats (double beats)
{
    gridBeats = juce::jlimit (1.0 / 64.0, 4.0, beats);
    repaint();
}

double PianoRollView::snapBeat (double beat) const
{
    return std::floor (beat / gridBeats + tolerance) * gridBeats;
}

double PianoRollView::xToBeat (float x) const     { return viewStartBeat + x / pixelsPerBeat; }
float PianoRollView::beatToX (double beat) const   { return (float) ((beat - viewStartBeat) * pixelsPerBeat); }
int PianoRollView::yToPitch (float y) const       { return 127 - (int) std::floor ((y + (float) scrollY) / rowHeight); }
float PianoRollView::pitchToY (int pitch) const    { return (float) ((127 - pitch) * rowHeight - scrollY); }

juce::Component& PianoRollView::getGridComponent() noexcept      { return *grid; }
juce::Component& PianoRollView::getKeyboardComponent() noexcept   { return *keyboard; }
juce::Component& PianoRollView::getVelocityComponent() noexcept  { return *velocityLane; }

void PianoRollView::centreOnPitch (int pitch)
{
    pitchToCentre = pitch;
    centred = gridHeight() > 0;
    scrollY = juce::jlimit (0, std::max (0, numRows * rowHeight - gridHeight()),
                            (127 - pitch) * rowHeight - gridHeight() / 2);
    updateScrollBars();
    repaint();
}

int PianoRollView::gridWidth() const    { return std::max (0, getWidth() - keyboardWidth - scrollBarSize); }
int PianoRollView::gridHeight() const   { return std::max (0, getHeight() - toolbarHeight - rulerHeight - scrollBarSize - velocityHeight); }

void PianoRollView::updateScrollBars()
{
    const auto visibleBeats = gridWidth() / pixelsPerBeat;
    const auto total = std::max ({ content.contentEndBeat + 8.0, viewStartBeat + visibleBeats, 16.0 });
    hScroll.setRangeLimits (0.0, total, juce::dontSendNotification);
    hScroll.setCurrentRange (viewStartBeat, visibleBeats, juce::dontSendNotification);
    vScroll.setRangeLimits (0.0, numRows * rowHeight, juce::dontSendNotification);
    vScroll.setCurrentRange (scrollY, gridHeight(), juce::dontSendNotification);
}

void PianoRollView::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    if (bar == &hScroll)
        viewStartBeat = std::max (0.0, start);
    else
        scrollY = (int) start;
    repaint();
}

void PianoRollView::setQuantizeOptions (double strength, bool lengths)
{
    strengthBox.setSelectedId (juce::jlimit (1, 4, 1 + juce::roundToInt ((1.0 - strength) / 0.25)), juce::dontSendNotification);
    lengthsButton.setToggleState (lengths, juce::dontSendNotification);
}

void PianoRollView::resized()
{
    auto area = getLocalBounds();
    auto toolbar = area.removeFromTop (toolbarHeight).reduced (8, 4);
    zoomInButton.setBounds (toolbar.removeFromRight (28));
    toolbar.removeFromRight (4);
    zoomOutButton.setBounds (toolbar.removeFromRight (28));
    toolbar.removeFromRight (10);
    gridBox.setBounds (toolbar.removeFromRight (110));
    toolbar.removeFromRight (6);
    lengthsButton.setBounds (toolbar.removeFromRight (64));
    toolbar.removeFromRight (4);
    strengthBox.setBounds (toolbar.removeFromRight (72));
    toolbar.removeFromRight (4);
    quantizeButton.setBounds (toolbar.removeFromRight (80));
    titleLabel.setBounds (toolbar);

    hScroll.setBounds (area.removeFromBottom (scrollBarSize).withTrimmedLeft (keyboardWidth).withTrimmedRight (scrollBarSize));
    velocityLabelArea = area.removeFromBottom (velocityHeight).withWidth (keyboardWidth);
    velocityLane->setBounds (velocityLabelArea.withX (keyboardWidth).withWidth (std::max (0, getWidth() - keyboardWidth - scrollBarSize)));
    vScroll.setBounds (area.removeFromRight (scrollBarSize).withTrimmedTop (rulerHeight));
    ruler->setBounds (area.removeFromTop (rulerHeight).withTrimmedLeft (keyboardWidth));
    keyboard->setBounds (area.removeFromLeft (keyboardWidth));
    grid->setBounds (area);

    if (! centred)
        centreOnPitch (pitchToCentre);   // the first layout: until now there was no height to centre in
    scrollY = juce::jlimit (0, std::max (0, numRows * rowHeight - gridHeight()), scrollY);
    updateScrollBars();
}

void PianoRollView::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::dimText);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("Velocity", velocityLabelArea.reduced (4), juce::Justification::centred, false);
}

} // namespace aurora::desktop
