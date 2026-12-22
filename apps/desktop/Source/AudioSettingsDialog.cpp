// SPDX-License-Identifier: AGPL-3.0-only
#include "AudioSettingsDialog.h"

#include "Theme.h"
#include "aurora/body/LatencyMeasurement.h"

#include <atomic>
#include <cmath>

namespace aurora::desktop
{
namespace
{
class AudioSettingsContent final : public juce::Component,
                                   private juce::AudioIODeviceCallback,
                                   private juce::Timer
{
public:
    explicit AudioSettingsContent (juce::AudioDeviceManager& managerIn)
        : manager (managerIn), selector (manager, 0, 2, 1, 2, false, false, true, false)
    {
        addAndMakeVisible (selector);
        addAndMakeVisible (measureButton);
        addAndMakeVisible (deviceInfo);
        addAndMakeVisible (result);
        measureButton.setButtonText (juce::String::fromUTF8 ("测量延迟"));
        result.setText (juce::String::fromUTF8 ("还没测量"), juce::dontSendNotification);
        updateDeviceInfo();
        measureButton.onClick = [this] { beginMeasurement(); };
        setSize (520, 540);
    }

    ~AudioSettingsContent() override
    {
        stopTimer();
        manager.removeAudioCallback (this);
    }

    void resized() override
    {
        selector.setBounds (0, 0, getWidth(), 460);
        deviceInfo.setBounds (12, 462, getWidth() - 24, 24);
        measureButton.setBounds (12, 490, 128, 32);
        result.setBounds (150, 490, getWidth() - 160, 36);
    }

private:
    void beginMeasurement()
    {
        if (manager.getCurrentAudioDevice() == nullptr)
        {
            result.setText (juce::String::fromUTF8 (unavailableText), juce::dontSendNotification);
            return;
        }

        measurement.arm();
        found.store (false, std::memory_order_relaxed);
        timedOut = false;
        timeoutTicks = 0;
        measureButton.setEnabled (false);
        result.setText (juce::String::fromUTF8 ("正在测量…"), juce::dontSendNotification);
        manager.addAudioCallback (this);
        startTimerHz (20);
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* device) override
    {
        sampleRate.store (device != nullptr ? device->getCurrentSampleRate() : 0.0, std::memory_order_relaxed);
        measurement.arm();
    }

    void audioDeviceStopped() override { measurement.cancel(); }

    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                           float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        for (int i = 0; i < numSamples; ++i)
        {
            float input = 0.0f;
            for (int ch = 0; ch < numInputs; ++ch)
                if (inputs[ch] != nullptr && std::abs (inputs[ch][i]) > std::abs (input))
                    input = inputs[ch][i];

            const bool pulse = measurement.process (input);
            for (int ch = 0; ch < numOutputs; ++ch)
                if (outputs[ch] != nullptr)
                    outputs[ch][i] = pulse ? 0.12f : 0.0f;   // a scratch buffer that JUCE adds to the output

            if (measurement.completed() && !found.exchange (true, std::memory_order_relaxed))
                measuredSamples.store (measurement.roundTripSamples(), std::memory_order_relaxed);
        }
    }

    void timerCallback() override
    {
        if (found.load (std::memory_order_relaxed))
        {
            const auto rate = sampleRate.load (std::memory_order_relaxed);
            const auto samples = measuredSamples.load (std::memory_order_relaxed);
            manager.removeAudioCallback (this);
            stopTimer();
            measureButton.setEnabled (true);
            if (rate > 0.0)
                result.setText (juce::String (1000.0 * static_cast<double> (samples) / rate, 2) + juce::String::fromUTF8 (" 毫秒（来回）"), juce::dontSendNotification);
            else
                result.setText (juce::String::fromUTF8 (unavailableText), juce::dontSendNotification);
            return;
        }

        if (!timedOut)
        {
            if (timeoutTicks++ >= 60)
            {
                timedOut = true;
                manager.removeAudioCallback (this);
                stopTimer();
                measureButton.setEnabled (true);
                result.setText (juce::String::fromUTF8 (unavailableText), juce::dontSendNotification);
                return;
            }
        }

        updateDeviceInfo();
    }

    void updateDeviceInfo()
    {
        if (auto* device = manager.getCurrentAudioDevice())
        {
            const auto* type = manager.getCurrentDeviceTypeObject();
            deviceInfo.setText (juce::String::fromUTF8 ("驱动：") + juce::String (type != nullptr ? type->getTypeName() : juce::String ("?"))
                                + juce::String::fromUTF8 ("　缓冲：") + juce::String (device->getCurrentBufferSizeSamples())
                                + juce::String::fromUTF8 ("　采样率：") + juce::String (device->getCurrentSampleRate(), 0) + " Hz",
                                juce::dontSendNotification);
        }
        else
            deviceInfo.setText (juce::String::fromUTF8 ("还没选声卡"), juce::dontSendNotification);
    }

    static constexpr const char* unavailableText = "量不到，请把输出接回输入，或把麦克风靠近喇叭";
    juce::AudioDeviceManager& manager;
    juce::AudioDeviceSelectorComponent selector;
    juce::TextButton measureButton;
    juce::Label deviceInfo, result;
    aurora::body::LatencyMeasurement measurement;
    std::atomic<bool> found { false };
    std::atomic<double> sampleRate { 0.0 };
    std::atomic<std::uint64_t> measuredSamples { 0 };
    int timeoutTicks = 0;
    bool timedOut = false;
};
} // namespace

void showAudioSettings (juce::AudioDeviceManager& deviceManager, juce::Component* centreAround)
{
    auto content = std::make_unique<AudioSettingsContent> (deviceManager);
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Audio Settings";
    options.dialogBackgroundColour = theme::panel;
    options.content.setOwned (content.release());
    options.componentToCentreAround = centreAround;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

} // namespace aurora::desktop
