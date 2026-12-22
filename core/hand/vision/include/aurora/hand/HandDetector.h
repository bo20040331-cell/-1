// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandPose.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace aurora::hand
{
/** A picture from the camera, not copied. */
struct Picture
{
    const std::uint8_t* pixels = nullptr;
    int width = 0, height = 0;
    int lineStride = 0, pixelStride = 3;
    int red = 2, green = 1, blue = 0;     ///< byte of each colour within a pixel
};

/** Up to two hands. A hand keeps its place in the list for as long as it is seen. */
using HandPair = std::array<HandPose, 2>;

/** Finds the hands in camera pictures and follows them from picture to picture,
    with the MediaPipe hand models (Apache-2.0, from OpenCV Zoo) on this
    computer. Nothing is stored or sent. One thread at a time; takes some
    milliseconds, so never on the message or audio thread. */
class HandDetector
{
public:
    /** @param runtime full path of the ONNX Runtime library
        @return null, and why, if the library or a model does not load */
    static std::unique_ptr<HandDetector> create (const std::filesystem::path& runtime, std::span<const std::byte> palmModel,
                                                 std::span<const std::byte> handModel, std::string& error);
    virtual ~HandDetector() = default;

    /** @param time seconds, rising. The poses are mirrored, as HandPose wants them;
        a hand that is not there is not visible. */
    virtual HandPair find (const Picture&, double time) = 0;
};
} // namespace aurora::hand
