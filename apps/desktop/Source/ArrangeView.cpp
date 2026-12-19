// SPDX-License-Identifier: AGPL-3.0-only
#include "ArrangeView.h"

#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace aurora::desktop
{

bool TimelineContent::Note::operator== (const Note& o) const
{
    return pitch == o.pitch && juce::exactlyEqual (startBeat, o.startBeat) && juce::exactlyEqual (lengthBeats, o.lengthBeats);
}

bool TimelineContent::operator== (const TimelineContent& o) const
{
    auto sameTrack = [] (const Track& a, const Track& b)
    {
        return a.trackId == b.trackId && a.name == b.name && a.muted == b.muted && a.solo == b.solo
            && a.instrument == b.instrument && a.instrumentPreset == b.instrumentPreset;
    };
    auto sameClip = [] (const Clip& a, const Clip& b)
    {
        return a.clipId == b.clipId && a.trackIndex == b.trackIndex && a.name == b.name && a.source == b.source
            && juce::exactlyEqual (a.startSeconds, b.startSeconds) && juce::exactlyEqual (a.lengthSeconds, b.lengthSeconds)
            && juce::exactlyEqual (a.offsetSeconds, b.offsetSeconds) && juce::exactlyEqual (a.sourceSeconds, b.sourceSeconds)
            && a.midi == b.midi && juce::exactlyEqual (a.contentStartBeat, b.contentStartBeat) && a.notes == b.notes;
    };

    return juce::exactlyEqual (tempoBpm, o.tempoBpm) && tempoChanges == o.tempoChanges
        && beatsPerBar == o.beatsPerBar && beatUnit == o.beatUnit
        && loopRangeBeats == o.loopRangeBeats && loopEnabled == o.loopEnabled
        && std::equal (tracks.begin(), tracks.end(), o.tracks.begin(), o.tracks.end(), sameTrack)
        && std::equal (clips.begin(), clips.end(), o.clips.begin(), o.clips.end(), sameClip);
}

//==============================================================================
WaveformCache::WaveformCache (juce::ChangeListener& l) : listener (l)
{
    formats.registerBasicFormats();   // WAV, AIFF, FLAC, Ogg: what File > Import Audio accepts
}

WaveformCache::~WaveformCache()
{
    for (auto& [path, thumb] : thumbnails)
        thumb->removeChangeListener (&listener);
}

juce::AudioThumbnail& WaveformCache::get (const juce::File& file)
{
    auto& slot = thumbnails[file.getFullPathName()];
    if (slot == nullptr)
    {
        // 512 samples per point: about 86 points per second at 44.1 kHz,
        // enough for the zoom range; reading happens on the cache's thread.
        slot = std::make_unique<juce::AudioThumbnail> (512, formats, cache);
        slot->addChangeListener (&listener);
        slot->setSource (new juce::FileInputSource (file));
    }
    return *slot;
}

void WaveformCache::keepOnly (const std::vector<juce::File>& files)
{
    for (auto it = thumbnails.begin(); it != thumbnails.end();)
    {
        const bool used = std::any_of (files.begin(), files.end(),
                                       [&it] (const juce::File& f) { return f.getFullPathName() == it->first; });
        if (used)
        {
            ++it;
        }
        else
        {
            it->second->removeChangeListener (&listener);
            it = thumbnails.erase (it);
        }
    }
}

//==============================================================================
namespace
{
    const juce::Colour clipColour   { 0xff2f6f68 };
    const juce::Colour midiClipColour { 0xff4b4f86 };
    const juce::Colour midiNoteColour { 0xffb9bdf5 };
    const juce::Colour laneColour   { 0xff181b21 };
    const juce::Colour laneAltColour { 0xff1b1e25 };
    const juce::Colour playheadColour { 0xffffd166 };

    /** The shortest beat anywhere in the tempo map (the fastest tempo), so
        bar labels and beat lines never crowd, whatever the tempo changes. */
    double shortestBeatSeconds (const TimelineContent& c)
    {
        auto fastest = c.tempoBpm;
        for (const auto& t : c.tempoChanges)
            fastest = std::max (fastest, t.bpm);
        return (60.0 / std::max (1.0, fastest)) * (4.0 / std::max (1, c.beatUnit));
    }

    int beatsPerBar (const TimelineContent& c)   { return std::max (1, c.beatsPerBar); }

    /** Bars between labels so that labels are at least minPixels apart. */
    int barLabelStep (double pixelsPerBar, double minPixels)
    {
        int step = 1;
        while (pixelsPerBar * step < minPixels && step < (1 << 20))
            step *= 2;
        return step;
    }

    void setupButton (juce::TextButton& b)
    {
        b.setWantsKeyboardFocus (false);   // Space, Ctrl+Z ... stay with the main window
    }
}

//==============================================================================
/** Name, M (mute), S (solo) and X (delete) of one track. */
class ArrangeView::TrackHeader final : public juce::Component
{
public:
    explicit TrackHeader (ArrangeView& o) : owner (o)
    {
        for (auto* b : { &muteButton, &soloButton, &automationButton, &deleteButton })
        {
            setupButton (*b);
            addAndMakeVisible (*b);
        }
        automationButton.setTooltip ("Automation: draw how volume, pan or an effect setting changes over time");
        automationButton.onClick = [this] { if (owner.onShowAutomation) owner.onShowAutomation (track.trackId); };

        muteButton.setTooltip ("Mute this track");
        soloButton.setTooltip ("Solo: play only soloed tracks");
        deleteButton.setTooltip ("Delete this track and its clips (Ctrl+Z brings it back)");
        muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9883b));
        soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc9b23c));

        muteButton.onClick = [this] { if (owner.onSetMute) owner.onSetMute (track.trackId, ! track.muted); };
        soloButton.onClick = [this] { if (owner.onSetSolo) owner.onSetSolo (track.trackId, ! track.solo); };

        instrumentBox.addItem ("Piano", 1);
        instrumentBox.addItem ("Electric Piano", 2);
        instrumentBox.addItem ("Bass", 3);
        instrumentBox.addItem ("Pad", 4);
        instrumentBox.addItem ("Lead", 5);
        instrumentBox.addItem ("Pluck", 6);
        instrumentBox.addItem ("Drum Kit", 7);
        instrumentBox.setWantsKeyboardFocus (false);
        instrumentBox.setTooltip ("Choose this MIDI track's built-in instrument");
        instrumentBox.onChange = [this]
        {
            const auto id = track.trackId;
            const auto preset = instrumentBox.getText();
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ArrangeView> (&owner), id, preset]
            {
                if (safe != nullptr && safe->onSetInstrument)
                    safe->onSetInstrument (id, preset);
            });
        };
        addAndMakeVisible (instrumentBox);
        instrumentBox.setVisible (false);
        // Deleting rebuilds the headers, which may destroy this one: do it after the click has finished.
        deleteButton.onClick = [this]
        {
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ArrangeView> (&owner), id = track.trackId]
            {
                if (safe != nullptr && safe->onDeleteTrack)
                    safe->onDeleteTrack (id);
            });
        };
    }

    void setTrack (const TimelineContent::Track& t)
    {
        track = t;
        muteButton.setToggleState (t.muted, juce::dontSendNotification);
        soloButton.setToggleState (t.solo, juce::dontSendNotification);
        instrumentBox.setVisible (t.instrument);
        int presetId = 1;
        const auto preset = t.instrumentPreset.toLowerCase();
        if (preset == "electric piano") presetId = 2;
        else if (preset == "bass") presetId = 3;
        else if (preset == "pad") presetId = 4;
        else if (preset == "lead") presetId = 5;
        else if (preset == "pluck") presetId = 6;
        else if (preset == "drum kit") presetId = 7;
        instrumentBox.setSelectedId (presetId, juce::dontSendNotification);
        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setColour (theme::outline);
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
        g.fillRect (0, 0, 3, getHeight() - 1);

        g.setColour (track.muted ? theme::dimText : theme::text);
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText (track.name, nameArea, juce::Justification::centredLeft, true);

    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 8);
        auto title = area.removeFromTop (22);
        if (track.instrument)
            instrumentBox.setBounds (title.removeFromRight (108).reduced (0, 1));
        else
            instrumentBox.setBounds (0, 0, 0, 0);
        nameArea = title;
        area.removeFromTop (6);
        auto buttons = area.removeFromTop (26);
        muteButton.setBounds (buttons.removeFromLeft (32));
        buttons.removeFromLeft (6);
        soloButton.setBounds (buttons.removeFromLeft (32));
        buttons.removeFromLeft (6);
        automationButton.setBounds (buttons.removeFromLeft (32));
        deleteButton.setBounds (buttons.removeFromRight (28));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            return;

        juce::PopupMenu menu;
        menu.addItem (1, "Delete Track");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                            [safe = juce::Component::SafePointer<TrackHeader> (this)] (int result)
        {
            if (safe != nullptr && result == 1 && safe->owner.onDeleteTrack)
                safe->owner.onDeleteTrack (safe->track.trackId);
        });
    }

    juce::ComboBox instrumentBox;
    juce::TextButton muteButton { "M" }, soloButton { "S" }, automationButton { "A" }, deleteButton { "X" };

private:
    ArrangeView& owner;
    TimelineContent::Track track;
    juce::Rectangle<int> nameArea;
};

//==============================================================================
/** Bar numbers; click or drag to move the playback position. */
class ArrangeView::Ruler final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Ruler (ArrangeView& o) : owner (o)
    {
        setWantsKeyboardFocus (false);
        setTooltip ("Click or drag to move the playhead. Shift-drag to create, move or resize the Cycle range.");
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panelRaised);

        const auto& c = owner.content;
        const auto& map = owner.tempoMap;
        const auto bpb = beatsPerBar (c);
        const auto beatSeconds = shortestBeatSeconds (c);
        const int step = barLabelStep (beatSeconds * bpb * owner.pixelsPerSecond, 56.0);
        const bool showBeats = beatSeconds * owner.pixelsPerSecond >= 10.0;

        auto shownRange = c.loopRangeBeats;
        if (dragging)
            shownRange = previewRange;
        if (shownRange)
        {
            const auto x1 = owner.secondsToX ((float) map.quarterNotesToSeconds (shownRange->first));
            const auto x2 = owner.secondsToX ((float) map.quarterNotesToSeconds (shownRange->second));
            const auto colour = juce::Colour (0xff45c6a0).withAlpha (c.loopEnabled ? 0.24f : 0.10f);
            g.setColour (colour);
            g.fillRect (juce::Rectangle<float> (x1, 0.0f, std::max (2.0f, x2 - x1), (float) getHeight()));
            g.setColour (juce::Colour (0xff45c6a0).withAlpha (c.loopEnabled ? 0.95f : 0.5f));
            g.drawVerticalLine ((int) x1, 0.0f, (float) getHeight());
            g.drawVerticalLine ((int) x2, 0.0f, (float) getHeight());
        }

        const auto firstBar = (int) std::floor (map.secondsToBeats (std::max (0.0, owner.viewStartSeconds)) / bpb);
        const auto lastBar = (int) std::ceil (map.secondsToBeats (owner.xToSeconds ((float) getWidth())) / bpb);

        g.setFont (juce::FontOptions (12.0f));
        for (int bar = std::max (0, firstBar); bar <= lastBar; ++bar)
        {
            const auto x = owner.secondsToX (map.beatsToSeconds (bar * bpb));
            if (bar % step == 0)
            {
                g.setColour (theme::dimText);
                g.drawVerticalLine ((int) x, 12.0f, (float) getHeight());
                g.setColour (theme::text);
                g.drawText (juce::String (bar + 1), (int) x + 4, 2, 50, 14, juce::Justification::centredLeft, false);
            }
            else if (step <= 4)
            {
                g.setColour (theme::outline);
                g.drawVerticalLine ((int) x, 18.0f, (float) getHeight());
            }

            if (showBeats)
            {
                g.setColour (theme::outline);
                for (int beat = 1; beat < bpb; ++beat)
                    g.drawVerticalLine ((int) owner.secondsToX (map.beatsToSeconds (bar * bpb + beat)), 22.0f, (float) getHeight());
            }
        }

        // Tempo changes: a marker and the new tempo under the bar number.
        g.setFont (juce::FontOptions (11.0f));
        for (const auto& t : c.tempoChanges)
        {
            const auto x = owner.secondsToX (map.beatsToSeconds (t.beat));
            if (x < -60.0f || x > (float) getWidth())
                continue;
            g.setColour (theme::accent);
            g.drawVerticalLine ((int) x, 14.0f, (float) getHeight());
            g.drawText (juce::String (aurora::project::formatTempo (t.bpm)) + " BPM", (int) x + 3, 14, 60, 13,
                        juce::Justification::centredLeft, false);
        }

        g.setColour (theme::outline);
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

        const auto px = owner.secondsToX (owner.playheadSeconds);
        juce::Path marker;
        marker.addTriangle (px - 6.0f, 0.0f, px + 6.0f, 0.0f, px, 10.0f);
        g.setColour (playheadColour);
        g.fillPath (marker);
        g.drawVerticalLine ((int) px, 0.0f, (float) getHeight());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            const auto seconds = std::max (0.0, owner.xToSeconds ((float) e.x));
            juce::Component::SafePointer<ArrangeView> safe (&owner);
            owner.makeTempoMenu (seconds).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                                                                    .withMousePosition(),
                                                         [safe, seconds] (int result)
                                                         {
                                                             if (safe != nullptr)
                                                                 safe->handleTempoMenuResult (result, seconds);
                                                         });
            return;
        }

        downX = e.x;
        dragging = false;
        loopGesture = e.mods.isShiftDown();
        if (! loopGesture)
        {
            mode = Mode::create;
            previewRange = {};
            return;
        }

        if (owner.content.loopRangeBeats)
        {
            const auto startX = owner.secondsToX ((float) owner.tempoMap.quarterNotesToSeconds (owner.content.loopRangeBeats->first));
            const auto endX = owner.secondsToX ((float) owner.tempoMap.quarterNotesToSeconds (owner.content.loopRangeBeats->second));
            if (std::abs (e.x - startX) <= 7)
                mode = Mode::resizeStart;
            else if (std::abs (e.x - endX) <= 7)
                mode = Mode::resizeEnd;
            else if (e.x > startX && e.x < endX)
            {
                mode = Mode::move;
                originalRange = *owner.content.loopRangeBeats;
            }
            else
                mode = Mode::create;
        }
        else
            mode = Mode::create;

        const auto beat = std::max (0.0, owner.tempoMap.secondsToQuarterNotes (
                                          std::max (0.0, owner.xToSeconds ((float) e.x))));
        previewRange = { beat, beat };
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! loopGesture)
        {
            if (! e.mods.isPopupMenu())
                report (e);
            return;
        }

        if (std::abs (e.x - downX) >= 3)
            dragging = true;
        if (! dragging)
            return;

        const auto snap = [] (double beat) { return std::max (0.0, std::round (beat)); };
        const auto now = snap (owner.tempoMap.secondsToQuarterNotes (owner.xToSeconds ((float) e.x)));
        const auto down = snap (owner.tempoMap.secondsToQuarterNotes (owner.xToSeconds ((float) downX)));
        switch (mode)
        {
            case Mode::create: previewRange = { std::min (down, now), std::max (down, now) }; break;
            case Mode::resizeStart:
                previewRange = { std::min (now, owner.content.loopRangeBeats->second - 1.0),
                                 owner.content.loopRangeBeats->second };
                break;
            case Mode::resizeEnd:
                previewRange = { owner.content.loopRangeBeats->first,
                                 std::max (now, owner.content.loopRangeBeats->first + 1.0) };
                break;
            case Mode::move:
            {
                const auto delta = now - down;
                const auto length = originalRange.second - originalRange.first;
                const auto start = snap (originalRange.first + delta);
                previewRange = { start, start + length };
                break;
            }
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! loopGesture)
        {
            if (! e.mods.isPopupMenu())
                report (e);
            return;
        }

        if (! dragging)
        {
            report (e);
            loopGesture = false;
            return;
        }
        if (previewRange.second - previewRange.first < 1.0)
            previewRange.second = previewRange.first + 1.0;
        if (owner.onSetLoopRange)
            owner.onSetLoopRange (previewRange.first, previewRange.second);
        dragging = false;
        loopGesture = false;
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        owner.handleWheel (e, w, false);
    }

private:
    enum class Mode { create, move, resizeStart, resizeEnd };

    void report (const juce::MouseEvent& e)
    {
        if (owner.onPositionClicked)
            owner.onPositionClicked (std::max (0.0, owner.xToSeconds ((float) e.x)));
    }

    ArrangeView& owner;
    Mode mode = Mode::create;
    bool dragging = false, loopGesture = false;
    int downX = 0;
    std::pair<double, double> previewRange { 0.0, 0.0 }, originalRange { 0.0, 0.0 };
};

//==============================================================================
/** The track lanes with clips and waveforms. */
class ArrangeView::Lanes final : public juce::Component
{
public:
    explicit Lanes (ArrangeView& o) : owner (o) { setWantsKeyboardFocus (false); }

    void paint (juce::Graphics& g) override
    {
        const auto& c = owner.content;
        g.fillAll (theme::background);

        if (c.tracks.empty())
        {
            g.setColour (theme::dimText);
            g.setFont (juce::FontOptions (15.0f));
            g.drawText ("No tracks yet. Click \"+ Audio\" or File > Import Audio (Ctrl+I) for audio (WAV, MP3, AIFF, FLAC, Ogg), or \"+ Synth\" for an instrument track (MIDI).",
                        getLocalBounds().reduced (20), juce::Justification::centred, true);
            paintPlayhead (g);
            return;
        }

        bool anySolo = false;
        for (const auto& t : c.tracks)
            anySolo = anySolo || t.solo;

        for (size_t i = 0; i < c.tracks.size(); ++i)
        {
            const auto lane = laneBounds ((int) i);
            if (! lane.intersects (g.getClipBounds()))
                continue;
            g.setColour (i % 2 == 0 ? laneColour : laneAltColour);
            g.fillRect (lane);
            g.setColour (theme::outline.withAlpha (0.6f));
            g.drawHorizontalLine (lane.getBottom() - 1, 0.0f, (float) getWidth());
        }

        paintGrid (g);

        for (const auto& original : c.clips)
        {
            auto clip = original;
            if (drag && drag->moved)
                if (const auto preview = std::find_if (drag->previews.begin(), drag->previews.end(),
                                                      [&original] (const auto& p) { return p.clipId == original.clipId; });
                    preview != drag->previews.end())
                    clip = *preview;

            if (clip.trackIndex < 0 || clip.trackIndex >= (int) c.tracks.size())
                continue;

            const auto& track = c.tracks[(size_t) clip.trackIndex];
            const bool silent = track.muted || (anySolo && ! track.solo);
            paintClip (g, clip, silent, std::find (owner.selectedClipIds.begin(), owner.selectedClipIds.end(), clip.clipId)
                                                 != owner.selectedClipIds.end());
        }

        if (marquee && marquee->moved)
        {
            const auto box = marqueeBounds().getSmallestIntegerContainer();
            g.setColour (theme::accent.withAlpha (0.14f));
            g.fillRect (box);
            g.setColour (theme::accent);
            g.drawRect (box, 1.0f);
        }

        paintDropIndicator (g);
        paintPlayhead (g);
    }

    //==============================================================================
    // Mouse: click a clip to select it, drag its body to move it (also to
    // another track), drag an edge to trim it. Click empty space to move the
    // playback position. Alt while dragging: no snapping to beats.

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto hit = hitTestClip (e.position);
        setMouseCursor (hit.second == DragMode::trimStart || hit.second == DragMode::trimEnd
                            ? juce::MouseCursor::LeftRightResizeCursor
                            : (hit.first != nullptr ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag.reset();
        marquee.reset();
        const auto [clip, mode] = hitTestClip (e.position);

        if (e.mods.isPopupMenu())
            return;

        if (clip == nullptr)
        {
            const bool extend = e.mods.isShiftDown() || e.mods.isCtrlDown() || e.mods.isCommandDown();
            auto keep = extend ? owner.selectedClipIds : std::vector<juce::uint64>{};
            if (! extend)
                owner.clearSelection();
            marquee = Marquee { e.position, e.position, std::move (keep), false };
            return;
        }

        const bool extend = e.mods.isShiftDown() || e.mods.isCtrlDown() || e.mods.isCommandDown();
        if (extend)
        {
            auto selected = owner.selectedClipIds;
            const auto found = std::find (selected.begin(), selected.end(), clip->clipId);
            if (found != selected.end())
            {
                selected.erase (found);
                owner.setSelectedClipIds (std::move (selected));
                return;
            }
            selected.push_back (clip->clipId);
            owner.setSelectedClipIds (std::move (selected));
        }
        else if (std::find (owner.selectedClipIds.begin(), owner.selectedClipIds.end(), clip->clipId)
                 == owner.selectedClipIds.end())
        {
            owner.setSelectedClipId (clip->clipId);
        }

        std::vector<TimelineContent::Clip> moving;
        if (mode == DragMode::move)
        {
            for (const auto& item : owner.content.clips)
                if (std::find (owner.selectedClipIds.begin(), owner.selectedClipIds.end(), item.clipId) != owner.selectedClipIds.end())
                    moving.push_back (item);
        }
        if (moving.empty())
            moving.push_back (*clip);
        drag = Drag { mode, *clip, moving, moving, false };
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (marquee)
        {
            if (! marquee->moved && e.getDistanceFromDragStart() < 4)
                return;
            marquee->moved = true;
            marquee->current = e.position;
            const auto box = marqueeBounds();
            auto selected = marquee->keep;
            for (const auto& item : owner.content.clips)
                if (clipBox (item).intersects (box)
                    && std::find (selected.begin(), selected.end(), item.clipId) == selected.end())
                    selected.push_back (item.clipId);
            owner.setSelectedClipIds (std::move (selected));
            repaint();
            return;
        }

        if (! drag)
            return;

        if (! drag->moved && e.getDistanceFromDragStart() < 4)
            return;   // a click, not a drag

        drag->moved = true;
        const bool snap = ! e.mods.isAltDown();
        const auto& o = drag->original;
        const auto delta = owner.xToSeconds ((float) e.x) - owner.xToSeconds ((float) e.getMouseDownX());
        const auto end = o.startSeconds + o.lengthSeconds;
        const auto minLength = 0.01;

        switch (drag->mode)
        {
            case DragMode::move:
            {
                auto start = std::max (0.0, o.startSeconds + delta);
                if (snap)
                {
                    // Snap whichever edge is closer to a beat.
                    const auto snappedStart = owner.snapToBeat (start);
                    const auto snappedEnd = owner.snapToBeat (start + o.lengthSeconds) - o.lengthSeconds;
                    if (! juce::exactlyEqual (snappedStart, start))
                        start = snappedStart;
                    else if (! juce::exactlyEqual (snappedEnd + o.lengthSeconds, start + o.lengthSeconds))
                        start = std::max (0.0, snappedEnd);
                }
                const auto index = owner.trackIndexAtLaneY (e.y);
                const auto target = index < 0 ? (int) owner.content.tracks.size() - 1 : index;
                const auto trackDelta = target - o.trackIndex;
                const auto minDelta = std::min_element (drag->originals.begin(), drag->originals.end(),
                                                        [] (const auto& a, const auto& b) { return a.startSeconds < b.startSeconds; });
                auto timeDelta = start - o.startSeconds;
                if (minDelta != drag->originals.end())
                    timeDelta = std::max (timeDelta, -minDelta->startSeconds);

                const bool tracksFit = std::all_of (drag->originals.begin(), drag->originals.end(), [&] (const auto& item)
                {
                    const auto newIndex = item.trackIndex + trackDelta;
                    return newIndex >= 0 && newIndex < (int) owner.content.tracks.size()
                        && owner.content.tracks[(size_t) newIndex].instrument == item.midi;
                });

                drag->previews = drag->originals;
                for (size_t i = 0; i < drag->previews.size(); ++i)
                {
                    auto& preview = drag->previews[i];
                    preview.startSeconds = drag->originals[i].startSeconds + timeDelta;
                    if (tracksFit)
                        preview.trackIndex += trackDelta;
                }
                break;
            }
            case DragMode::trimStart:
            {
                auto& p = drag->previews.front();
                auto start = o.startSeconds + delta;
                if (snap)
                    start = owner.snapToBeat (start);
                start = juce::jlimit (std::max (0.0, o.startSeconds - o.offsetSeconds), end - minLength, start);
                p.startSeconds = start;
                p.lengthSeconds = end - start;
                p.offsetSeconds = o.offsetSeconds + (start - o.startSeconds);
                break;
            }
            case DragMode::trimEnd:
            {
                auto& p = drag->previews.front();
                auto newEnd = end + delta;
                if (snap)
                    newEnd = owner.snapToBeat (newEnd);
                const auto maxEnd = o.sourceSeconds > 0.0 ? o.startSeconds + (o.sourceSeconds - o.offsetSeconds) : newEnd;
                newEnd = juce::jlimit (o.startSeconds + minLength, std::max (o.startSeconds + minLength, maxEnd), newEnd);
                p.lengthSeconds = newEnd - o.startSeconds;
                break;
            }
        }

        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (marquee)
        {
            const auto finished = *marquee;
            marquee.reset();
            repaint();
            if (! finished.moved && owner.onPositionClicked)
                owner.onPositionClicked (std::max (0.0, owner.xToSeconds (finished.start.x)));
            return;
        }

        if (! drag)
            return;

        const auto finished = *drag;
        drag.reset();
        repaint();

        if (! finished.moved)
            return;

        if (finished.mode == DragMode::move)
        {
            std::vector<ClipMoveRequest> moves;
            for (size_t i = 0; i < finished.originals.size(); ++i)
            {
                const auto& o = finished.originals[i];
                const auto& p = finished.previews[i];
                if ((p.trackIndex != o.trackIndex || ! juce::approximatelyEqual (p.startSeconds, o.startSeconds))
                    && p.trackIndex >= 0 && p.trackIndex < (int) owner.content.tracks.size())
                    moves.push_back ({ o.clipId, owner.content.tracks[(size_t) p.trackIndex].trackId, p.startSeconds });
            }
            if (moves.size() > 1 && owner.onMoveClips)
                owner.onMoveClips (std::move (moves));
            else if (moves.size() == 1 && owner.onMoveClip)
                owner.onMoveClip (moves.front().clipId, moves.front().trackId, moves.front().startSeconds);
        }
        else if ((! juce::approximatelyEqual (finished.previews.front().startSeconds, finished.original.startSeconds)
                  || ! juce::approximatelyEqual (finished.previews.front().lengthSeconds, finished.original.lengthSeconds)) && owner.onTrimClip)
        {
            const auto& p = finished.previews.front();
            owner.onTrimClip (finished.original.clipId, p.startSeconds, p.lengthSeconds);
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (const auto [clip, mode] = hitTestClip (e.position); clip != nullptr)
        {
            if (clip->midi && owner.onOpenMidiClip)
                owner.onOpenMidiClip (clip->clipId);
            return;
        }

        const auto index = owner.trackIndexAtLaneY (e.y);
        if (index < 0 || ! owner.content.tracks[(size_t) index].instrument || ! owner.onCreateMidiClip)
            return;

        // A one-bar clip starting at the bar under the mouse.
        const auto bpb = beatsPerBar (owner.content);
        const auto bar = std::floor (owner.tempoMap.secondsToBeats (std::max (0.0, owner.xToSeconds ((float) e.x))) / bpb);
        owner.onCreateMidiClip (owner.content.tracks[(size_t) index].trackId, owner.tempoMap.beatsToSeconds (bar * bpb));
    }

    bool isDragging() const noexcept   { return drag.has_value() && drag->moved; }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        owner.handleWheel (e, w, true);
    }

    juce::Rectangle<int> laneBounds (int trackIndex) const
    {
        return { 0, trackIndex * trackHeight - owner.scrollY, getWidth(), trackHeight };
    }

private:
    enum class DragMode { move, trimStart, trimEnd };

    struct Drag
    {
        DragMode mode;
        TimelineContent::Clip original;
        std::vector<TimelineContent::Clip> originals, previews;
        bool moved = false;
    };

    struct Marquee
    {
        juce::Point<float> start, current;
        std::vector<juce::uint64> keep;
        bool moved = false;
    };

    juce::Rectangle<float> marqueeBounds() const
    {
        if (! marquee)
            return {};
        const auto x1 = std::min (marquee->start.x, marquee->current.x);
        const auto x2 = std::max (marquee->start.x, marquee->current.x);
        const auto y1 = std::min (marquee->start.y, marquee->current.y);
        const auto y2 = std::max (marquee->start.y, marquee->current.y);
        return { x1, y1, x2 - x1, y2 - y1 };
    }

    juce::Rectangle<float> clipBox (const TimelineContent::Clip& clip) const
    {
        const auto lane = laneBounds (clip.trackIndex);
        const auto x1 = owner.secondsToX (clip.startSeconds);
        const auto x2 = owner.secondsToX (clip.startSeconds + clip.lengthSeconds);
        return { x1, (float) lane.getY() + 3.0f, std::max (2.0f, x2 - x1), (float) trackHeight - 7.0f };
    }

    /** The topmost clip under a point, and what dragging there does. */
    std::pair<const TimelineContent::Clip*, DragMode> hitTestClip (juce::Point<float> p) const
    {
        const auto& clips = owner.content.clips;
        for (auto it = clips.rbegin(); it != clips.rend(); ++it)
        {
            const auto box = clipBox (*it);
            if (! box.contains (p))
                continue;

            const auto edge = std::min (6.0f, box.getWidth() / 4.0f);
            if (p.x < box.getX() + edge)       return { &*it, DragMode::trimStart };
            if (p.x > box.getRight() - edge)   return { &*it, DragMode::trimEnd };
            return { &*it, DragMode::move };
        }
        return { nullptr, DragMode::move };
    }

    void paintDropIndicator (juce::Graphics& g)
    {
        if (! owner.dropPoint)
            return;

        const auto index = owner.trackIndexAtLaneY (owner.dropPoint->y);
        const auto area = index >= 0 ? laneBounds (index)
                                     : juce::Rectangle<int> (0, (int) owner.content.tracks.size() * trackHeight - owner.scrollY,
                                                             getWidth(), trackHeight);
        g.setColour (theme::accent.withAlpha (0.15f));
        g.fillRect (area);
        g.setColour (theme::accent);
        g.drawVerticalLine (owner.dropPoint->x, (float) area.getY(), (float) area.getBottom());
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (index >= 0 ? "Drop onto " + owner.content.tracks[(size_t) index].name : juce::String ("Drop to add new tracks"),
                    area.withLeft (owner.dropPoint->x + 6).reduced (0, 4), juce::Justification::topLeft, true);
    }

    std::optional<Drag> drag;
    std::optional<Marquee> marquee;

    void paintGrid (juce::Graphics& g)
    {
        const auto& c = owner.content;
        const auto& map = owner.tempoMap;
        const auto bpb = beatsPerBar (c);
        const int step = barLabelStep (shortestBeatSeconds (c) * bpb * owner.pixelsPerSecond, 56.0);
        const auto bottom = (float) std::min (getHeight(), (int) c.tracks.size() * trackHeight - owner.scrollY);

        const auto firstBar = std::max (0, (int) std::floor (map.secondsToBeats (std::max (0.0, owner.viewStartSeconds)) / bpb));
        const auto lastBar = (int) std::ceil (map.secondsToBeats (owner.xToSeconds ((float) getWidth())) / bpb);

        for (int bar = firstBar; bar <= lastBar; ++bar)
        {
            if (bar % step != 0 && step > 4)
                continue;
            g.setColour (bar % step == 0 ? theme::outline : theme::outline.withAlpha (0.35f));
            g.drawVerticalLine ((int) owner.secondsToX (map.beatsToSeconds (bar * bpb)), 0.0f, bottom);
        }
    }

    void paintClip (juce::Graphics& g, const TimelineContent::Clip& clip, bool silent, bool selected)
    {
        const auto box = clipBox (clip);
        if (box.getRight() < 0.0f || box.getX() > (float) getWidth() || ! box.toNearestInt().intersects (g.getClipBounds()))
            return;

        const auto alpha = silent ? 0.4f : 1.0f;

        g.setColour ((clip.midi ? midiClipColour : clipColour).withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (box, 4.0f);

        if (clip.midi)
            paintMidiNotes (g, clip, box.withTrimmedTop (16.0f).reduced (0.0f, 3.0f), alpha);

        // Waveform of the part of the source file the clip plays, only where visible.
        const auto body = box.withTrimmedTop (16.0f).reduced (0.0f, 2.0f);
        const auto visible = body.getIntersection (getLocalBounds().toFloat());
        if (! visible.isEmpty() && clip.source != juce::File())
        {
            auto& thumb = owner.waveforms.get (clip.source);
            if (thumb.getTotalLength() > 0.0)
            {
                const auto from = clip.offsetSeconds + owner.xToSeconds (visible.getX()) - clip.startSeconds;
                const auto to = clip.offsetSeconds + owner.xToSeconds (visible.getRight()) - clip.startSeconds;
                g.setColour (theme::accent.withMultipliedAlpha (alpha));
                thumb.drawChannels (g, visible.toNearestInt(), from, to, 1.0f);
            }
        }

        if (selected)
        {
            g.setColour (theme::text);
            g.drawRoundedRectangle (box.reduced (1.0f), 4.0f, 2.0f);
        }
        else
        {
            g.setColour (theme::accent.withMultipliedAlpha (0.8f * alpha));
            g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);
        }

        g.setColour (theme::text.withMultipliedAlpha (alpha));
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        const auto textX = std::max (box.getX(), 0.0f) + 6.0f;
        g.drawText (clip.name, juce::Rectangle<float> (textX, box.getY() + 1.0f, std::max (0.0f, box.getRight() - textX - 4.0f), 15.0f),
                    juce::Justification::centredLeft, true);
    }

    /** Small bars for the notes the clip plays, scaled to the clip's pitch range. */
    void paintMidiNotes (juce::Graphics& g, const TimelineContent::Clip& clip, juce::Rectangle<float> area, float alpha)
    {
        if (clip.notes.empty() || area.getHeight() < 4.0f)
            return;

        int low = 127, high = 0;
        for (const auto& n : clip.notes)
        {
            low = std::min (low, n.pitch);
            high = std::max (high, n.pitch);
        }
        low = std::max (0, low - 2);
        high = std::min (127, high + 2);
        const auto rowH = area.getHeight() / (float) (high - low + 1);
        const auto& map = owner.tempoMap;
        const auto clipStartBeat = map.secondsToQuarterNotes (clip.startSeconds);

        g.saveState();
        g.reduceClipRegion (area.toNearestInt());
        g.setColour (midiNoteColour.withMultipliedAlpha (alpha));
        for (const auto& n : clip.notes)
        {
            const auto beat = clipStartBeat + (n.startBeat - clip.contentStartBeat);
            const auto x1 = owner.secondsToX (map.quarterNotesToSeconds (beat));
            const auto x2 = owner.secondsToX (map.quarterNotesToSeconds (beat + n.lengthBeats));
            const auto y = area.getBottom() - (float) (n.pitch - low + 1) * rowH;
            g.fillRect (x1, y, std::max (1.5f, x2 - x1 - 1.0f), std::max (1.5f, rowH - 0.5f));
        }
        g.restoreState();
    }

    void paintPlayhead (juce::Graphics& g)
    {
        g.setColour (playheadColour);
        g.drawVerticalLine ((int) owner.secondsToX (owner.playheadSeconds), 0.0f, (float) getHeight());
    }

    ArrangeView& owner;
};

//==============================================================================
ArrangeView::ArrangeView()
    : ruler (std::make_unique<Ruler> (*this)), lanes (std::make_unique<Lanes> (*this))
{
    for (auto* b : { &addTrackButton, &addInstrumentButton, &zoomOutButton, &zoomInButton })
    {
        setupButton (*b);
        addAndMakeVisible (*b);
    }

    addTrackButton.setTooltip ("Add an empty audio track (Ctrl+T)");
    addInstrumentButton.setTooltip ("Add an instrument track with the built-in synth, for MIDI (Ctrl+Shift+T)");
    addInstrumentButton.onClick = [this] { if (onAddInstrumentTrack) onAddInstrumentTrack(); };
    zoomOutButton.setTooltip ("Zoom out (Ctrl+-)");
    zoomInButton.setTooltip ("Zoom in (Ctrl+=)");
    addTrackButton.onClick = [this] { if (onAddTrack) onAddTrack(); };
    zoomOutButton.onClick = [this] { zoomOut(); };
    zoomInButton.onClick = [this] { zoomIn(); };

    headerArea.setInterceptsMouseClicks (false, true);
    addAndMakeVisible (headerArea);
    addAndMakeVisible (*ruler);
    addAndMakeVisible (*lanes);

    for (auto* s : { &hScroll, &vScroll })
    {
        s->setAutoHide (false);
        s->addListener (this);
        addAndMakeVisible (*s);
    }

    automationLane = std::make_unique<AutomationLane> ([this] (double t) { return secondsToX (t); },
                                                       [this] (float x) { return xToSeconds (x); });
    addChildComponent (*automationLane);
}

void ArrangeView::setAutomationContent (const AutomationContent& c)
{
    const bool wasVisible = automationLane->isVisible();
    automationLane->setContent (c);
    automationLane->setVisible (c.trackId != 0);
    if (wasVisible != automationLane->isVisible())
        resized();
}

ArrangeView::~ArrangeView()
{
    hScroll.removeListener (this);
    vScroll.removeListener (this);
}

void ArrangeView::setContent (const TimelineContent& newContent)
{
    if (newContent == content)
        return;

    content = newContent;
    tempoMap = aurora::project::TempoMap (content.tempoBpm, content.tempoChanges, content.beatUnit);

    selectedClipIds.erase (std::remove_if (selectedClipIds.begin(), selectedClipIds.end(), [this] (auto id)
    {
        return std::none_of (content.clips.begin(), content.clips.end(), [id] (const auto& c) { return c.clipId == id; });
    }), selectedClipIds.end());
    selectedClipId = selectedClipIds.empty() ? 0 : selectedClipIds.front();

    std::vector<juce::File> sources;
    for (const auto& c : content.clips)
        sources.push_back (c.source);
    waveforms.keepOnly (sources);

    while (headers.size() > content.tracks.size())
        headers.pop_back();
    while (headers.size() < content.tracks.size())
    {
        headers.push_back (std::make_unique<TrackHeader> (*this));
        headerArea.addAndMakeVisible (*headers.back());
    }
    for (size_t i = 0; i < headers.size(); ++i)
        headers[i]->setTrack (content.tracks[i]);

    scrollY = juce::jlimit (0, std::max (0, getContentHeight() - lanes->getHeight()), scrollY);
    layoutHeaders();
    updateScrollBars();
    repaint();
}

void ArrangeView::setPlayheadSeconds (double seconds, bool playing)
{
    if (juce::exactlyEqual (seconds, playheadSeconds))
        return;

    const auto oldX = secondsToX (playheadSeconds);
    playheadSeconds = seconds;

    // While playing, page along so the playback line stays in view.
    const auto visible = getVisibleSeconds();
    if (playing && visible > 0.0 && (seconds > viewStartSeconds + visible || seconds < viewStartSeconds))
    {
        setViewStart (seconds - visible * 0.05);
        return;   // repainted everything
    }

    const auto newX = secondsToX (playheadSeconds);
    for (auto* c : { static_cast<juce::Component*> (lanes.get()), static_cast<juce::Component*> (ruler.get()) })
    {
        c->repaint ((int) oldX - 7, 0, 14, c->getHeight());
        c->repaint ((int) newX - 7, 0, 14, c->getHeight());
    }
}

void ArrangeView::setSelectedClipId (juce::uint64 id)
{
    setSelectedClipIds (id == 0 ? std::vector<juce::uint64>{} : std::vector<juce::uint64>{ id });
}

void ArrangeView::setSelectedClipIds (std::vector<juce::uint64> ids)
{
    std::vector<juce::uint64> valid;
    for (const auto id : ids)
        if (id != 0 && std::find (valid.begin(), valid.end(), id) == valid.end()
            && std::any_of (content.clips.begin(), content.clips.end(), [id] (const auto& c) { return c.clipId == id; }))
            valid.push_back (id);

    if (valid == selectedClipIds)
        return;
    selectedClipIds = std::move (valid);
    selectedClipId = selectedClipIds.empty() ? 0 : selectedClipIds.front();
    lanes->repaint();
}

void ArrangeView::selectAllClips()
{
    std::vector<juce::uint64> all;
    all.reserve (content.clips.size());
    for (const auto& clip : content.clips)
        all.push_back (clip.clipId);
    setSelectedClipIds (std::move (all));
}

double ArrangeView::snapToBeat (double seconds) const
{
    const auto nearest = tempoMap.quarterNotesToSeconds (
        std::max (0.0, std::round (tempoMap.secondsToQuarterNotes (std::max (0.0, seconds)))));
    return std::abs (nearest - seconds) * pixelsPerSecond <= snapPixels ? nearest : seconds;
}

juce::PopupMenu ArrangeView::makeTempoMenu (double seconds) const
{
    const auto bpb = beatsPerBar (content);
    const auto bar = std::max (0.0, std::floor (tempoMap.secondsToBeats (std::max (0.0, seconds)) / bpb));
    const auto beat = bar * bpb;
    const auto barText = " at Bar " + juce::String ((int) bar + 1);

    // A marker within a few pixels of the click.
    int near = -1;
    for (size_t i = 0; i < content.tempoChanges.size(); ++i)
        if (std::abs (tempoMap.beatsToSeconds (content.tempoChanges[i].beat) - seconds) * pixelsPerSecond <= 6.0)
            near = (int) i;

    const bool taken = std::any_of (content.tempoChanges.begin(), content.tempoChanges.end(),
                                    [beat] (const aurora::project::TempoChange& t) { return std::abs (t.beat - beat) < 1.0e-9; });

    juce::PopupMenu menu;
    menu.addItem (tempoMenuAdd, bar < 1.0 ? juce::String ("Add Tempo Change (bar 1 uses the BPM in the transport bar)")
                                          : "Add Tempo Change" + barText + "...",
                  bar >= 1.0 && ! taken && onAddTempoChange != nullptr);
    if (near >= 0)
    {
        const auto nearBar = " at Bar " + juce::String ((int) std::floor (content.tempoChanges[(size_t) near].beat / bpb) + 1);
        menu.addItem (tempoMenuEdit, "Change Tempo" + nearBar + "...", onEditTempoChange != nullptr);
        menu.addItem (tempoMenuDelete, "Delete Tempo Change" + nearBar, onDeleteTempoChange != nullptr);
    }
    return menu;
}

void ArrangeView::handleTempoMenuResult (int itemId, double seconds)
{
    const auto bpb = beatsPerBar (content);
    if (itemId == tempoMenuAdd)
    {
        const auto bar = std::floor (tempoMap.secondsToBeats (std::max (0.0, seconds)) / bpb);
        if (bar >= 1.0 && onAddTempoChange)
            onAddTempoChange (bar * bpb);
        return;
    }

    int near = -1;
    for (size_t i = 0; i < content.tempoChanges.size(); ++i)
        if (std::abs (tempoMap.beatsToSeconds (content.tempoChanges[i].beat) - seconds) * pixelsPerSecond <= 6.0)
            near = (int) i;
    if (near < 0)
        return;

    if (itemId == tempoMenuEdit && onEditTempoChange)
        onEditTempoChange (near);
    else if (itemId == tempoMenuDelete && onDeleteTempoChange)
        onDeleteTempoChange (near);
}

int ArrangeView::trackIndexAtLaneY (int y) const
{
    const auto index = (y + scrollY) / trackHeight;
    return y + scrollY >= 0 && index < (int) content.tracks.size() ? index : -1;
}

//==============================================================================
// Dropping audio files from the file manager

namespace
{
    bool isAudioFileName (const juce::String& path)
    {
        return juce::File (path).hasFileExtension ("wav;mp3;aif;aiff;flac;ogg;mid;midi");
    }
}

bool ArrangeView::isInterestedInFileDrag (const juce::StringArray& files)
{
    return std::any_of (files.begin(), files.end(), isAudioFileName);
}

void ArrangeView::fileDragEnter (const juce::StringArray& files, int x, int y)
{
    fileDragMove (files, x, y);
}

void ArrangeView::fileDragMove (const juce::StringArray&, int x, int y)
{
    const auto p = lanes->getLocalPoint (this, juce::Point<int> (x, y));
    dropPoint = juce::Point<int> (std::max (0, p.x), p.y);
    lanes->repaint();
}

void ArrangeView::fileDragExit (const juce::StringArray&)
{
    dropPoint.reset();
    lanes->repaint();
}

void ArrangeView::filesDropped (const juce::StringArray& files, int x, int y)
{
    dropPoint.reset();
    lanes->repaint();

    juce::StringArray audio;
    for (const auto& f : files)
        if (isAudioFileName (f))
            audio.add (f);

    const auto p = lanes->getLocalPoint (this, juce::Point<int> (x, y));
    const auto index = trackIndexAtLaneY (p.y);
    const auto trackId = index >= 0 ? content.tracks[(size_t) index].trackId : 0;
    const auto seconds = snapToBeat (std::max (0.0, xToSeconds ((float) std::max (0, p.x))));

    if (! audio.isEmpty() && onFilesDropped)
        onFilesDropped (audio, trackId, seconds);
}

//==============================================================================
double ArrangeView::xToSeconds (float x) const       { return viewStartSeconds + x / pixelsPerSecond; }
float ArrangeView::secondsToX (double seconds) const { return (float) ((seconds - viewStartSeconds) * pixelsPerSecond); }

juce::Component& ArrangeView::getLaneComponentForTesting() noexcept  { return *lanes; }
juce::Component& ArrangeView::getRulerComponentForTesting() noexcept { return *ruler; }
int ArrangeView::getLaneWidth() const        { return lanes->getWidth(); }
int ArrangeView::getContentHeight() const    { return (int) content.tracks.size() * trackHeight; }
double ArrangeView::getVisibleSeconds() const { return getLaneWidth() / pixelsPerSecond; }

double ArrangeView::getTotalSeconds() const
{
    double end = 0.0;
    for (const auto& c : content.clips)
        end = std::max (end, c.startSeconds + c.lengthSeconds);

    // Room to the right of the last clip, and never less than what is visible.
    return std::max ({ end + 30.0, viewStartSeconds + getVisibleSeconds(), 60.0 });
}

void ArrangeView::setViewStart (double seconds)
{
    viewStartSeconds = std::max (0.0, seconds);
    updateScrollBars();
    ruler->repaint();
    lanes->repaint();
    if (automationLane != nullptr)
        automationLane->getCurveComponent().repaint();
}

void ArrangeView::zoomBy (double factor, int anchorX)
{
    const auto x = anchorX < 0 ? getLaneWidth() / 2 : anchorX;
    const auto anchorSeconds = xToSeconds ((float) x);
    pixelsPerSecond = juce::jlimit (minPixelsPerSecond, maxPixelsPerSecond, pixelsPerSecond * factor);
    setViewStart (anchorSeconds - x / pixelsPerSecond);
}

void ArrangeView::zoomToFit()
{
    double end = 0.0;
    for (const auto& c : content.clips)
        end = std::max (end, c.startSeconds + c.lengthSeconds);

    if (end <= 0.0 || getLaneWidth() <= 0)
        end = 30.0;

    pixelsPerSecond = juce::jlimit (minPixelsPerSecond, maxPixelsPerSecond, getLaneWidth() * 0.95 / end);
    setViewStart (0.0);
}

void ArrangeView::handleWheel (const juce::MouseEvent& e, const juce::MouseWheelDetails& w, bool overLanes)
{
    if (e.mods.isCommandDown())
    {
        const auto delta = w.deltaY != 0.0f ? w.deltaY : w.deltaX;
        zoomBy (std::pow (1.5, delta * 4.0), e.getEventRelativeTo (lanes.get()).x);
        return;
    }

    const bool horizontal = e.mods.isShiftDown() || ! overLanes || std::abs (w.deltaX) > std::abs (w.deltaY);
    if (horizontal)
    {
        const auto delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        setViewStart (viewStartSeconds - delta * getVisibleSeconds() * 0.5);
    }
    else
    {
        const auto maxY = std::max (0, getContentHeight() - lanes->getHeight());
        scrollY = juce::jlimit (0, maxY, scrollY - (int) std::lround (w.deltaY * trackHeight * 3.0f));
        layoutHeaders();
        updateScrollBars();
        lanes->repaint();
    }
}

void ArrangeView::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    if (bar == &hScroll)
    {
        if (! juce::approximatelyEqual (start, viewStartSeconds))
            setViewStart (start);
    }
    else
    {
        scrollY = (int) std::lround (start);
        layoutHeaders();
        lanes->repaint();
    }
}

void ArrangeView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    lanes->repaint();   // a waveform has loaded further
}

void ArrangeView::updateScrollBars()
{
    hScroll.setRangeLimits (0.0, getTotalSeconds(), juce::dontSendNotification);
    hScroll.setCurrentRange (viewStartSeconds, getVisibleSeconds(), juce::dontSendNotification);

    vScroll.setRangeLimits (0.0, (double) std::max (getContentHeight(), lanes->getHeight()), juce::dontSendNotification);
    vScroll.setCurrentRange ((double) scrollY, (double) lanes->getHeight(), juce::dontSendNotification);
}

void ArrangeView::layoutHeaders()
{
    for (size_t i = 0; i < headers.size(); ++i)
        headers[i]->setBounds (0, (int) i * trackHeight - scrollY, headerWidth, trackHeight);
}

void ArrangeView::resized()
{
    auto area = getLocalBounds();
    if (automationLane != nullptr && automationLane->isVisible())
        automationLane->setBounds (area.removeFromBottom (AutomationLane::preferredHeight));
    auto top = area.removeFromTop (rulerHeight);
    auto corner = top.removeFromLeft (headerWidth).reduced (6, 3);
    addTrackButton.setBounds (corner.removeFromLeft (58));
    corner.removeFromLeft (4);
    addInstrumentButton.setBounds (corner.removeFromLeft (62));
    zoomInButton.setBounds (corner.removeFromRight (26));
    corner.removeFromRight (4);
    zoomOutButton.setBounds (corner.removeFromRight (26));
    ruler->setBounds (top.withTrimmedRight (scrollBarSize));

    hScroll.setBounds (area.removeFromBottom (scrollBarSize).withTrimmedLeft (headerWidth).withTrimmedRight (scrollBarSize));
    vScroll.setBounds (area.removeFromRight (scrollBarSize));
    headerArea.setBounds (area.removeFromLeft (headerWidth));
    lanes->setBounds (area);

    scrollY = juce::jlimit (0, std::max (0, getContentHeight() - lanes->getHeight()), scrollY);
    layoutHeaders();
    updateScrollBars();
}

void ArrangeView::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::outline);
    g.drawVerticalLine (headerWidth - 1, 0.0f, (float) getHeight());
}

} // namespace aurora::desktop
