// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace aurora::desktop
{

/** What the Mix workspace shows: one strip per track, plus the master. */
struct MixContent
{
    struct Strip
    {
        juce::uint64 trackId = 0;
        juce::String name;
        bool instrument = false;
        float volumeDb = 0.0f;
        float pan = 0.0f;
        bool muted = false, solo = false;
        bool bus = false;                ///< M4e: a bus (other tracks can be sent to it)
        juce::uint64 output = 0;         ///< M4e: where it goes: 0 = master, else a bus's trackId

        /** M4b: the track's insert effects, first to last. */
        struct Effect
        {
            struct Parameter
            {
                juce::String id, name, valueText;
                float value = 0.0f, minValue = 0.0f, maxValue = 1.0f, defaultValue = 0.0f;
                bool operator== (const Parameter&) const;
            };

            juce::uint64 effectId = 0;
            juce::String name;
            bool enabled = true;
            std::vector<Parameter> parameters;
            bool isPlugin = false;       ///< M4d: an external VST3 plug-in
            bool available = true;       ///< false: the plug-in is not installed here
            bool operator== (const Effect&) const;
        };
        std::vector<Effect> effects;
    };

    /** M4d: effect plug-ins found by a scan, offered in the "+ FX" menu. */
    struct Plugin
    {
        juce::String id, name, manufacturer;
        bool operator== (const Plugin&) const;
    };

    std::vector<Strip> strips;
    float masterDb = 0.0f;
    std::vector<Plugin> plugins;
    bool scanning = false;      ///< the computer's plug-ins are being looked for

    bool operator== (const MixContent&) const;
};

/** The mixer of the Mix workspace (M4a): for every track a fader, a pan knob,
    mute and solo and a level meter; the master fader and meter on the right.

    M4e: buses are strips too (marked BUS); every strip has an output menu
    at the bottom: Master or one of the buses.

    M4d: "+ FX" also lists the VST3 effect plug-ins found by a scan (and
    starts a scan); a plug-in shows its first settings as knobs and opens its
    own window from the panel or the right-click menu.

    M4b: each strip lists its effects above the fader. "+ FX" adds one (EQ,
    Compressor, Reverb, Delay); click an effect to edit its settings in the
    panel at the bottom (knobs, On/Bypass, Remove); right-click it for a menu.

    Pure view like ArrangeView: a fader or knob drag is reported as started /
    changed / ended, and AppController wraps it in one CommandBus transaction,
    so a whole drag is one undo step. Double-click a fader (0 dB) or the pan
    knob (centre) to reset it. Meters are fed by setMeterLevels(). */
class MixView final : public juce::Component
{
public:
    MixView();
    ~MixView() override;

    /** trackId 0 = the master fader. */
    std::function<void (juce::uint64 trackId, bool pan)> onDragStarted;
    std::function<void (juce::uint64 trackId, float value)> onVolumeChanged;
    std::function<void (juce::uint64 trackId, float value)> onPanChanged;
    std::function<void()> onDragEnded;
    std::function<void (juce::uint64 trackId, bool muted)> onSetMute;
    std::function<void (juce::uint64 trackId, bool solo)> onSetSolo;
    /** M4e: "+ Bus" (right of the last strip). */
    std::function<void()> onAddBus;
    /** M4e: the strip's output menu: destination 0 = master, else a bus. */
    std::function<void (juce::uint64 trackId, juce::uint64 destination)> onSetOutput;

    /** M4b. kind: 0 EQ, 1 Compressor, 2 Reverb, 3 Delay (engine::EffectKind order). */
    std::function<void (juce::uint64 trackId, int kind)> onAddEffect;
    std::function<void (juce::uint64 trackId, juce::uint64 effectId)> onRemoveEffect;
    /** M4d: "+ FX" > Plug-ins, "+ FX" > Scan for Plug-ins, and a plug-in's own window. */
    std::function<void (juce::uint64 trackId, juce::String pluginId)> onAddPlugin;
    std::function<void()> onScanPlugins;
    std::function<void (juce::uint64 trackId, juce::uint64 effectId)> onOpenPluginWindow;
    std::function<void (juce::uint64 trackId, juce::uint64 effectId, bool enabled)> onSetEffectEnabled;
    /** A knob drag: started, then changes, then onDragEnded (one undo step). */
    std::function<void (juce::uint64 trackId, juce::uint64 effectId)> onEffectDragStarted;
    std::function<void (juce::uint64 trackId, juce::uint64 effectId, juce::String parameterId, float value)> onEffectParameterChanged;

    void setContent (const MixContent&);
    const MixContent& getContent() const noexcept    { return content; }

    /** Peak levels in dB (left, right) by track id, 0 = master. */
    void setMeterLevels (const std::vector<std::tuple<juce::uint64, float, float>>&);

    /** The effect shown in the settings panel (0, 0 = none). */
    void selectEffect (juce::uint64 trackId, juce::uint64 effectId);
    std::pair<juce::uint64, juce::uint64> getSelectedEffect() const noexcept   { return { selectedTrack, selectedEffect }; }

    /** The track selected in the arrangement: its strip is lit and scrolled into view (0 = none). */
    void setHighlightedTrack (juce::uint64 trackId);
    juce::uint64 getHighlightedTrack() const noexcept   { return highlightedTrack; }

    /** The knob of a parameter of the selected effect, or nullptr (smoke test). */
    juce::Slider* getEffectKnob (const juce::String& parameterId);

    /** A strip's fader or pan knob (trackId 0 = master fader), or nullptr;
        for the smoke test, which drags them with the mouse. */
    juce::Slider* getFader (juce::uint64 trackId);
    juce::Slider* getPanKnob (juce::uint64 trackId);
    /** M4e: a strip's output menu (smoke test). */
    juce::ComboBox* getOutputBox (juce::uint64 trackId);
    juce::Button& getAddBusButton() noexcept   { return addBusButton; }

    static constexpr int stripWidth = 96;
    static constexpr int effectPanelHeight = 132;
    static constexpr int maxPluginKnobs = 12;   ///< more settings: in the plug-in's own window

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class StripComponent;
    class EffectPanel;

    const MixContent::Strip::Effect* findSelectedEffect (juce::String* trackName = nullptr) const;
    void showEffectMenu (juce::uint64 trackId, const MixContent::Strip::Effect&);

    MixContent content;
    juce::uint64 selectedTrack = 0, selectedEffect = 0, highlightedTrack = 0;
    std::unique_ptr<EffectPanel> effectPanel;
    std::vector<std::unique_ptr<StripComponent>> strips;
    std::unique_ptr<StripComponent> master;
    juce::Viewport viewport;
    juce::Component stripHolder;
    juce::TextButton addBusButton { "+ Bus" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixView)
};

} // namespace aurora::desktop
