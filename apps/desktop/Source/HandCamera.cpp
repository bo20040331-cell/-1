// SPDX-License-Identifier: AGPL-3.0-only
#include "HandCamera.h"

#include <BinaryData.h>

#include <atomic>

#if JUCE_WINDOWS
 #include <juce_video/juce_video.h>
#endif

namespace aurora::desktop
{
namespace
{
    double secondsNow() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    std::span<const std::byte> bytes (const char* data, int size)
    {
        return std::as_bytes (std::span<const char> (data, (size_t) size));
    }
}

HandWatcher::HandWatcher (std::unique_ptr<hand::HandDetector> d) : juce::Thread ("AURORA hand"), detector (std::move (d))
{
    startThread (juce::Thread::Priority::low);   // the music comes first
}

HandWatcher::~HandWatcher()
{
    stopThread (4000);
    cancelPendingUpdate();
}

void HandWatcher::newPicture (const juce::Image& image)
{
    {
        const juce::ScopedLock sl (lock);
        newest = image;
    }
    notify();
}

hand::HandPair HandWatcher::look (hand::HandDetector& finder, const juce::Image& image, double time)
{
    if (! image.isValid() || image.getFormat() == juce::Image::SingleChannel)
        return finder.find ({}, time);
    const juce::Image::BitmapData data (image, juce::Image::BitmapData::readOnly);
    // PixelRGB and PixelARGB lie in memory as blue, green, red on Windows and Linux.
    return finder.find ({ data.data, data.width, data.height, data.lineStride, data.pixelStride, 2, 1, 0 }, time);
}

void HandWatcher::run()
{
    while (! threadShouldExit())
    {
        juce::Image image;
        {
            const juce::ScopedLock sl (lock);
            std::swap (image, newest);
        }
        if (! image.isValid())
        {
            wait (500);
            continue;
        }
        const auto seen = look (*detector, image, secondsNow());
        {
            const juce::ScopedLock sl (lock);
            hands = seen;
        }
        triggerAsyncUpdate();
    }
}

void HandWatcher::handleAsyncUpdate()
{
    hand::HandPair latest;
    {
        const juce::ScopedLock sl (lock);
        latest = hands;
    }
    if (onHands)
        onHands (latest);
}

std::unique_ptr<hand::HandDetector> HandWatcher::createDetector (juce::String& error)
{
   #if JUCE_WINDOWS
    const auto* name = "onnxruntime.dll";
   #else
    const auto* name = "libonnxruntime.so.1.20.1";
   #endif
    const auto library = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile (name);
    if (! library.existsAsFile())
    {
        error = juce::String::fromUTF8 ("找不到 ") + name + juce::String::fromUTF8 ("，它要和 AURORA 放在同一个资料夹");
        return {};
    }
    std::string why;
   #if JUCE_WINDOWS
    const std::filesystem::path path (library.getFullPathName().toWideCharPointer());
   #else
    const std::filesystem::path path (library.getFullPathName().toStdString());
   #endif
    auto detector = hand::HandDetector::create (path, bytes (BinaryData::palm_detection_onnx, BinaryData::palm_detection_onnxSize),
                                                bytes (BinaryData::hand_pose_onnx, BinaryData::hand_pose_onnxSize), why);
    if (detector == nullptr)
        error = juce::String::fromUTF8 ("认手的模型打不开：") + juce::String (why);
    return detector;
}

//==============================================================================
#if JUCE_WINDOWS
namespace
{
    class WindowsCamera final : public HandCamera, private juce::CameraDevice::Listener
    {
    public:
        WindowsCamera (std::unique_ptr<juce::CameraDevice> d, std::unique_ptr<hand::HandDetector> finder,
                       std::function<void (const hand::HandPair&)> onHands)
            : watcher (std::move (finder)), device (std::move (d))
        {
            watcher.onHands = std::move (onHands);
            lastPicture = secondsNow();
            device->addListener (this);
        }

        ~WindowsCamera() override
        {
            device->removeListener (this);
            device.reset();   // the camera and its light go off; no picture arrives after this
        }

        double getSilence() const override { return secondsNow() - lastPicture; }

    private:
        void imageReceived (const juce::Image& image) override   // the camera's thread
        {
            lastPicture = secondsNow();
            watcher.newPicture (image);
        }

        HandWatcher watcher;
        std::unique_ptr<juce::CameraDevice> device;
        std::atomic<double> lastPicture { 0.0 };
    };
}

bool HandCamera::isSupported() { return true; }

std::unique_ptr<HandCamera> HandCamera::open (std::function<void (const hand::HandPair&)> onHands, juce::String& error)
{
    if (juce::CameraDevice::getAvailableDevices().isEmpty())
    {
        error = juce::String::fromUTF8 ("找不到相机");
        return {};
    }
    auto detector = HandWatcher::createDetector (error);
    if (detector == nullptr)
        return {};
    std::unique_ptr<juce::CameraDevice> device (juce::CameraDevice::openDevice (0, 320, 240, 1280, 720, false));
    if (device == nullptr)
    {
        error = juce::String::fromUTF8 ("相机打不开。可能有别的程式正在用，或 Windows 设定里没有允许桌面应用程式使用相机");
        return {};
    }
    return std::make_unique<WindowsCamera> (std::move (device), std::move (detector), std::move (onHands));
}
#else
bool HandCamera::isSupported() { return false; }

std::unique_ptr<HandCamera> HandCamera::open (std::function<void (const hand::HandPair&)>, juce::String& error)
{
    error = juce::String::fromUTF8 ("这个系统还不能用相机操作");
    return {};
}
#endif
} // namespace aurora::desktop
