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

    return juce::exactlyEqual (tempoBpm, o.tempoBpm) && tempoChanges == o.tempoChanges && beatsPerBar == o.beatsPerBar && beatUnit == o.beatUnit
        && std::equal (tracks.begin(), tracks.end(), o.tracks.begin(), o.tracks.end(), sameTrack)
        && std::equal (clips.begin(), clips.end(), o.clips.begin(), o.clips.end(), sameClip)
        && sounds == o.sounds;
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
/** Name, M (mute), S (solo) and X (delete) of one track; on an instrument
    track also its sound (M3d), chosen from a menu. */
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
        setupButton (soundButton);
        addChildComponent (soundButton);
        soundButton.setTooltip ("Sound of the built-in synth");
        soundButton.onClick = [this] { showSoundMenu(); };
        automationButton.setTooltip ("Automation: draw how volume, pan or an effect setting changes over time");
        automationButton.onClick = [this] { if (owner.onShowAutomation) owner.onShowAutomation (track.trackId); };

        muteButton.setTooltip ("Mute this track");
        soloButton.setTooltip ("Solo: play only soloed tracks");
        deleteButton.setTooltip ("Delete this track and its clips (Ctrl+Z brings it back)");
        muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9883b));
        soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc9b23c));

        muteButton.onClick = [this] { if (owner.onSetMute) owner.onSetMute (track.trackId, ! track.muted); };
        soloButton.onClick = [this] { if (owner.onSetSolo) owner.onSetSolo (track.trackId, ! track.solo); };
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

        juce::String soundName = "Unknown sound";   // e.g. saved by a newer AURORA
        for (const auto& sound : owner.content.sounds)
            if (sound.id == t.instrumentPreset)
                soundName = sound.name;
        soundButton.setButtonText (soundName + juce::String::fromUTF8 (" \u25be"));
        soundButton.setVisible (t.instrument);
        resized();
        repaint();
    }

    juce::TextButton soundButton;

    /** (item id, sound id) of the sound menu; tickedItemId gets the current sound's item. */
    std::vector<std::pair<int, juce::String>> getSoundMenuItems (int& tickedItemId) const
    {
        std::vector<std::pair<int, juce::String>> items;
        tickedItemId = 0;
        int itemId = 1;
        for (const auto& sound : owner.content.sounds)
        {
            if (sound.id == track.instrumentPreset)
                tickedItemId = itemId;
            items.emplace_back (itemId++, sound.id);
        }
        return items;
    }

    juce::uint64 getTrackId() const noexcept   { return track.trackId; }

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
        nameArea = area.removeFromTop (22);
        // M3d: the sound button sits at the right of the name row; the row of
        // M / S / A / X below has no room left for it.
        if (soundButton.isVisible())
        {
            soundButton.setBounds (nameArea.removeFromRight (std::min (100, nameArea.getWidth() / 2)));
            nameArea.removeFromRight (6);
        }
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

    juce::TextButton muteButton { "M" }, soloButton { "S" }, automationButton { "A" }, deleteButton { "X" };

private:
    void showSoundMenu()
    {
        int ticked = 0;
        const auto items = getSoundMenuItems (ticked);
        juce::PopupMenu menu;
        menu.addSectionHeader ("Sound");
        for (const auto& [itemId, soundId] : items)
        {
            juce::String name = soundId;
            for (const auto& sound : owner.content.sounds)
                if (sound.id == soundId)
                    name = sound.name;
            menu.addItem (itemId, name, true, itemId == ticked);
        }

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&soundButton),
                            [safe = juce::Component::SafePointer<ArrangeView> (&owner), id = track.trackId, items, ticked] (int result)
        {
            soundMenuItemChosen (safe, id, items, ticked, result);
        });
    }

public:
    /** What happens when an item of the sound menu is picked (result 0: the
        menu was dismissed). Choosing rebuilds the headers, which may destroy
        this one: so it works on ids, not on `this`. */
    static void soundMenuItemChosen (juce::Component::SafePointer<ArrangeView> safe, juce::uint64 id,
                                     const std::vector<std::pair<int, juce::String>>& items, int ticked, int result)
    {
        if (safe == nullptr || result == 0 || result == ticked || ! safe->onSetInstrumentSound)
            return;
        for (const auto& [itemId, soundId] : items)
            if (itemId == result)
                safe->onSetInstrumentSound (id, soundId);
    }

    /** Picks an item of this header's sound menu exactly as the open menu
        would report it (for the smoke test, which cannot click a popup). */
    void chooseSoundMenuItem (int itemId)
    {
        int ticked = 0;
        const auto items = getSoundMenuItems (ticked);
        soundMenuItemChosen (juce::Component::SafePointer<ArrangeView> (&owner), track.trackId, items, ticked, itemId);
    }

private:

    ArrangeView& owner;
    TimelineContent::Track track;
    juce::Rectangle<int> nameArea;
};

//==============================================================================
/** Bar numbers; click or drag to move the playback position. */
class ArrangeView::Ruler final : public juce::Component
{
public:
    explicit Ruler (ArrangeView& o) : owner (o) { setWantsKeyboardFocus (false); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panelRaised);

        const auto& c = owner.content;
        const auto& map = owner.tempoMap;
        const auto bpb = beatsPerBar (c);
        const auto beatSeconds = shortestBeatSeconds (c);
        const int step = barLabelStep (beatSeconds * bpb * owner.pixelsPerSecond, 56.0);
        const bool showBeats = beatSeconds * owner.pixelsPerSecond >= 10.0;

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
        report (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            report (e);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        owner.handleWheel (e, w, false);
    }

private:
    void report (const juce::MouseEvent& e)
    {
        if (owner.onPositionClicked)
            owner.onPositionClicked (std::max (0.0, owner.xToSeconds ((float) e.x)));
    }

    ArrangeView& owner;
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
            g.drawText ("No tracks yet. Click \"+ Audio\" or File > Import Audio (Ctrl+I) for audio, or \"+ Synth\" for an instrument track (MIDI).",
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
            // A clip being dragged is drawn where it would go.
            const bool dragged = drag && drag->moved && drag->original.clipId == original.clipId;
            const auto clip = dragged ? drag->preview : original;

            if (clip.trackIndex < 0 || clip.trackIndex >= (int) c.tracks.size())
                continue;

            const auto& track = c.tracks[(size_t) clip.trackIndex];
            const bool silent = track.muted || (anySolo && ! track.solo);
            paintClip (g, clip, silent, clip.clipId == owner.selectedClipId);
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
        const auto [clip, mode] = hitTestClip (e.position);

        if (clip == nullptr || e.mods.isPopupMenu())
        {
            owner.setSelectedClipId (0);
            if (owner.onPositionClicked && ! e.mods.isPopupMenu())
                owner.onPositionClicked (std::max (0.0, owner.xToSeconds ((float) e.x)));
            return;
        }

        owner.setSelectedClipId (clip->clipId);
        drag = Drag { mode, *clip, *clip, false };
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag)
            return;

        if (! drag->moved && e.getDistanceFromDragStart() < 4)
            return;   // a click, not a drag

        drag->moved = true;
        const bool snap = ! e.mods.isAltDown();
        const auto& o = drag->original;
        auto& p = drag->preview;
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
                p.startSeconds = start;

                const auto index = owner.trackIndexAtLaneY (e.y);
                p.trackIndex = index < 0 ? (int) owner.content.tracks.size() - 1 : index;
                if (o.midi && ! owner.content.tracks[(size_t) p.trackIndex].instrument)
                    p.trackIndex = o.trackIndex;   // MIDI clips only go onto instrument tracks
                break;
            }
            case DragMode::trimStart:
            {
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
        if (! drag)
            return;

        const auto finished = *drag;
        drag.reset();
        repaint();

        if (! finished.moved)
            return;

        const auto& o = finished.original;
        const auto& p = finished.preview;

        if (finished.mode == DragMode::move)
        {
            const bool sameTrack = p.trackIndex == o.trackIndex;
            if ((! sameTrack || ! juce::approximatelyEqual (p.startSeconds, o.startSeconds)) && owner.onMoveClip
                 && p.trackIndex >= 0 && p.trackIndex < (int) owner.content.tracks.size())
                owner.onMoveClip (o.clipId, owner.content.tracks[(size_t) p.trackIndex].trackId, p.startSeconds);
        }
        else if ((! juce::approximatelyEqual (p.startSeconds, o.startSeconds)
                  || ! juce::approximatelyEqual (p.lengthSeconds, o.lengthSeconds)) && owner.onTrimClip)
        {
            owner.onTrimClip (o.clipId, p.startSeconds, p.lengthSeconds);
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
        TimelineContent::Clip original, preview;
        bool moved = false;
    };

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
        const auto clipStartBeat = map.secondsToBeats (clip.startSeconds);

        g.saveState();
        g.reduceClipRegion (area.toNearestInt());
        g.setColour (midiNoteColour.withMultipliedAlpha (alpha));
        for (const auto& n : clip.notes)
        {
            const auto beat = clipStartBeat + (n.startBeat - clip.contentStartBeat);
            const auto x1 = owner.secondsToX (map.beatsToSeconds (beat));
            const auto x2 = owner.secondsToX (map.beatsToSeconds (beat + n.lengthBeats));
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

    if (selectedClipId != 0 && std::none_of (content.clips.begin(), content.clips.end(),
                                             [this] (const TimelineContent::Clip& c) { return c.clipId == selectedClipId; }))
        selectedClipId = 0;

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

juce::Button* ArrangeView::getSoundButton (juce::uint64 trackId)
{
    for (auto& h : headers)
        if (h->getTrackId() == trackId && h->soundButton.isVisible())
            return &h->soundButton;
    return nullptr;
}

std::vector<std::pair<int, juce::String>> ArrangeView::getSoundMenuItems (juce::uint64 trackId, int& tickedItemId) const
{
    tickedItemId = 0;
    for (auto& h : headers)
        if (h->getTrackId() == trackId)
            return h->getSoundMenuItems (tickedItemId);
    return {};
}

void ArrangeView::chooseSoundMenuItem (juce::uint64 trackId, int itemId)
{
    for (auto& h : headers)
        if (h->getTrackId() == trackId)
        {
            h->chooseSoundMenuItem (itemId);
            return;
        }
}

void ArrangeView::setSelectedClipId (juce::uint64 id)
{
    if (id == selectedClipId)
        return;
    selectedClipId = id;
    lanes->repaint();
}

double ArrangeView::snapToBeat (double seconds) const
{
    const auto nearest = tempoMap.beatsToSeconds (std::max (0.0, std::round (tempoMap.secondsToBeats (std::max (0.0, seconds)))));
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
        return juce::File (path).hasFileExtension ("wav;aif;aiff;flac;ogg;mid;midi");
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
