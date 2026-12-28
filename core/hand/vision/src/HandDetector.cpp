// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/hand/HandDetector.h"

#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

#if defined(_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#else
 #include <dlfcn.h>
#endif

namespace aurora::hand
{
namespace
{
    constexpr float pi = std::numbers::pi_v<float>;
    constexpr int palmInput = 192, handInput = 224, numAnchors = 2016, palmValues = 18;
    constexpr float palmThreshold = 0.5f;
    constexpr float keepThreshold = 0.4f, newThreshold = 0.5f, secondThreshold = 0.65f;   // a hand once seen is believed sooner than a second one
    constexpr double searchEverySeconds = 0.08, searchSecondEverySeconds = 0.5;           // a palm search costs as much as two looks
    constexpr int keepLookingPictures = 12;

    /** A turned square in the picture, in pixels. */
    struct Region { float x, y, size, angle; };

    /** The library stays open until AURORA ends: its threads may outlive a session. */
    const OrtApi* openRuntime (const std::filesystem::path& file, std::string& error)
    {
        using GetApiBase = const OrtApiBase* (ORT_API_CALL*)();
        GetApiBase getBase = nullptr;
       #if defined(_WIN32)
        // The full path: Windows has an older onnxruntime.dll of its own.
        if (const auto library = LoadLibraryExW (file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS))
            getBase = reinterpret_cast<GetApiBase> (reinterpret_cast<void*> (GetProcAddress (library, "OrtGetApiBase")));
       #else
        if (auto* library = dlopen (file.c_str(), RTLD_NOW | RTLD_LOCAL))
            getBase = reinterpret_cast<GetApiBase> (dlsym (library, "OrtGetApiBase"));
       #endif
        if (getBase == nullptr)
        {
            error = "Could not open " + file.filename().string();
            return nullptr;
        }
        const auto* api = getBase()->GetApi (ORT_API_VERSION);
        if (api == nullptr)
            error = file.filename().string() + " has the wrong version";
        return api;
    }

    float wrapped (float angle) { return angle - 2.0f * pi * std::floor ((angle + pi) / (2.0f * pi)); }

    /** The turn that puts the hand upright, from the wrist to the middle finger. */
    float uprightAngle (Point wrist, Point finger)
    {
        return wrapped (pi * 0.5f - std::atan2 (wrist.y - finger.y, finger.x - wrist.x));
    }

    class Detector final : public HandDetector
    {
    public:
        Detector (std::span<const std::byte> palmModel, std::span<const std::byte> handModel)
        {
            Ort::SessionOptions options;
            options.SetIntraOpNumThreads (2);
            options.SetInterOpNumThreads (1);
            options.AddConfigEntry ("session.intra_op.allow_spinning", "0");   // leave the processor to the audio
            options.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_ALL);
            palm = Ort::Session (environment, palmModel.data(), palmModel.size(), options);
            hand = Ort::Session (environment, handModel.data(), handModel.size(), options);

            std::size_t i = 0;
            for (const auto& [cells, each] : { std::pair { 24, 2 }, std::pair { 12, 6 } })
                for (int y = 0; y < cells; ++y)
                    for (int x = 0; x < cells; ++x)
                        for (int n = 0; n < each; ++n)
                            anchors[i++] = { ((float) x + 0.5f) / (float) cells, ((float) y + 0.5f) / (float) cells };
        }

        HandPair find (const Picture& picture, double time) override
        {
            HandPair poses;
            for (auto& p : poses)
                p.time = time;
            if (picture.pixels == nullptr || picture.width < 32 || picture.height < 32)
                return poses;
            for (auto& p : poses)
                p.aspect = (float) picture.width / (float) picture.height;

            try
            {
                // Those already seen. A hand half out of the picture, or blurred by a quick
                // move, is lost for a moment now and then: look on where it was heading.
                for (std::size_t i = 0; i < tracks.size(); ++i)
                {
                    auto& t = tracks[i];
                    if (! t.region)
                        continue;
                    auto where = *t.region;
                    where.x += t.drift.x;
                    where.y += t.drift.y;
                    if (t.missed > 0)
                        where.size *= 1.2f;
                    if (look (picture, i, where, keepThreshold, poses))
                        continue;
                    if (t.missed < 2)
                    {
                        t.region->x += t.drift.x;
                        t.region->y += t.drift.y;
                    }
                    else
                        t.drift = {};
                    if (++t.missed > keepLookingPictures)
                        t = {};
                }

                const auto seen = std::count_if (poses.begin(), poses.end(), [] (const HandPose& p) { return p.visible; });
                const bool waiting = std::any_of (tracks.begin(), tracks.end(), [] (const Track& t) { return t.region && t.missed > 0; });
                const auto every = seen == 0 || waiting ? searchEverySeconds : searchSecondEverySeconds;
                if (seen < 2 && (time < lastSearch || time - lastSearch >= every))
                {
                    lastSearch = time;
                    const auto count = findPalms (picture);
                    for (std::size_t c = 0; c < count; ++c)
                        takeOver (picture, candidates[c], poses);
                }
            }
            catch (const Ort::Exception&)
            {
                tracks = {};   // this picture is lost; the next one starts afresh
            }
            return poses;
        }

    private:
        /** Cuts the region out, upright, as size x size RGB 0..1; outside the picture is black. */
        void cut (const Picture& p, const Region& r, int size)
        {
            input.resize ((std::size_t) (size * size * 3));
            const auto c = std::cos (r.angle) * r.size / (float) size, s = std::sin (r.angle) * r.size / (float) size;
            const auto half = (float) size * 0.5f;
            const auto at = [&p] (int x, int y, int channel)
            {
                return x < 0 || y < 0 || x >= p.width || y >= p.height
                         ? 0.0f : (float) p.pixels[(std::ptrdiff_t) y * p.lineStride + (std::ptrdiff_t) x * p.pixelStride + channel];
            };
            const std::array<int, 3> channels { p.red, p.green, p.blue };
            auto* out = input.data();
            for (int v = 0; v < size; ++v)
                for (int u = 0; u < size; ++u)
                {
                    const auto du = (float) u - half, dv = (float) v - half;
                    const auto x = r.x + c * du - s * dv, y = r.y + s * du + c * dv;
                    const auto fx = std::floor (x), fy = std::floor (y);
                    const auto tx = x - fx, ty = y - fy;
                    const auto ix = (int) fx, iy = (int) fy;
                    for (const auto channel : channels)
                        *out++ = ((at (ix, iy, channel) * (1.0f - tx) + at (ix + 1, iy, channel) * tx) * (1.0f - ty)
                                  + (at (ix, iy + 1, channel) * (1.0f - tx) + at (ix + 1, iy + 1, channel) * tx) * ty) / 255.0f;
                }
        }

        std::vector<Ort::Value> run (Ort::Session& session, int size, std::span<const char* const> outputs)
        {
            const std::array<std::int64_t, 4> shape { 1, size, size, 3 };
            const auto memory = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);
            auto tensor = Ort::Value::CreateTensor<float> (memory, input.data(), input.size(), shape.data(), shape.size());
            const char* name = "input_1";
            return session.Run (Ort::RunOptions { nullptr }, &name, &tensor, 1, outputs.data(), outputs.size());
        }

        struct Track
        {
            std::optional<Region> region;
            Point drift;          ///< how far it went from picture to picture
            int missed = 0;
        };

        static float distance (const Region& a, const Region& b) { return std::hypot (a.x - b.x, a.y - b.y); }

        /** Reads a hand inside the region and remembers where to look next. False: no hand, or the other one again. */
        bool look (const Picture& picture, std::size_t place, const Region& where, float sure, HandPair& poses)
        {
            std::array<Point, HandPose::numPoints> points;
            if (! readHand (picture, where, sure, points))
                return false;
            const auto next = around (points);
            if (! (next.size > 12.0f && next.size < 6.0f * (float) std::max (picture.width, picture.height)))
                return false;
            for (std::size_t o = 0; o < tracks.size(); ++o)
                if (o != place && poses[o].visible && distance (*tracks[o].region, next) < 0.35f * std::min (tracks[o].region->size, next.size))
                    return false;

            auto& pose = poses[place];
            const auto h = (float) picture.height;
            for (std::size_t i = 0; i < points.size(); ++i)
                pose.points[i] = { ((float) picture.width - points[i].x) / h, points[i].y / h };
            pose.visible = true;
            if (! pose.isValid())
            {
                pose.visible = false;
                return false;
            }

            auto& t = tracks[place];
            if (t.region)
            {
                const auto limit = t.region->size * 0.5f;
                t.drift = { 0.7f * std::clamp (next.x - t.region->x, -limit, limit), 0.7f * std::clamp (next.y - t.region->y, -limit, limit) };
            }
            t.region = next;
            t.missed = 0;
            return true;
        }

        /** A palm was found: the hand that was lost there comes back, else it is a new one. */
        void takeOver (const Picture& picture, const Region& palmRegion, HandPair& poses)
        {
            for (std::size_t i = 0; i < tracks.size(); ++i)
                if (poses[i].visible && distance (*tracks[i].region, palmRegion) < 0.5f * std::max (tracks[i].region->size, palmRegion.size))
                    return;   // that one is known

            std::size_t place = tracks.size();
            for (std::size_t i = 0; i < tracks.size() && place == tracks.size(); ++i)
                if (! poses[i].visible && tracks[i].region && distance (*tracks[i].region, palmRegion) < tracks[i].region->size)
                    place = i;
            for (std::size_t i = 0; i < tracks.size() && place == tracks.size(); ++i)
                if (! poses[i].visible && ! tracks[i].region)
                    place = i;
            for (std::size_t i = 0; i < tracks.size() && place == tracks.size(); ++i)
                if (! poses[i].visible)
                    place = i;
            if (place == tracks.size())
                return;

            const bool second = poses[1 - place].visible && ! tracks[place].region;
            const auto before = tracks[place];
            tracks[place] = {};
            if (! look (picture, place, palmRegion, second ? secondThreshold : newThreshold, poses))
                tracks[place] = before;
        }

        /** The best palms in the whole picture, each in a place of its own. @return how many of `candidates` are filled */
        std::size_t findPalms (const Picture& p)
        {
            const Region whole { (float) p.width * 0.5f, (float) p.height * 0.5f, (float) std::max (p.width, p.height), 0.0f };
            cut (p, whole, palmInput);
            constexpr std::array<const char*, 2> names { "Identity", "Identity_1" };
            const auto results = run (palm, palmInput, names);
            const auto* boxes = results[0].GetTensorData<float>();
            const auto* scores = results[1].GetTensorData<float>();
            if (results[0].GetTensorTypeAndShapeInfo().GetElementCount() != (std::size_t) numAnchors * palmValues
                || results[1].GetTensorTypeAndShapeInfo().GetElementCount() != (std::size_t) numAnchors)
                return 0;

            const auto scale = whole.size / (float) palmInput;
            std::size_t count = 0;
            std::array<Point, 4> centres;
            std::array<float, 4> sizes {};
            std::array<bool, numAnchors> used {};
            while (count < candidates.size())
            {
                std::size_t best = numAnchors;
                for (std::size_t i = 0; i < numAnchors; ++i)
                    if (! used[i] && (best == numAnchors || scores[i] > scores[best]))
                        best = i;
                if (best == numAnchors || ! (1.0f / (1.0f + std::exp (-scores[best])) >= palmThreshold))
                    break;
                used[best] = true;

                const auto* box = boxes + best * palmValues;
                const auto inPicture = [&] (float x, float y)
                {
                    return Point { (x + anchors[best].x * (float) palmInput) * scale + whole.x - whole.size * 0.5f,
                                   (y + anchors[best].y * (float) palmInput) * scale + whole.y - whole.size * 0.5f };
                };
                const auto centre = inPicture (box[0], box[1]);
                const auto size = std::max (box[2], box[3]) * scale;
                bool known = false;
                for (std::size_t c = 0; c < count; ++c)
                    known = known || (centres[c] - centre).length() < 0.6f * std::max (sizes[c], size);
                if (known)
                    continue;
                centres[count] = centre;
                sizes[count] = size;
                const auto angle = uprightAngle (inPicture (box[4], box[5]), inPicture (box[8], box[9]));
                // From the palm to the whole hand: up by half, and larger.
                candidates[count++] = { centre.x + 0.5f * size * std::sin (angle), centre.y - 0.5f * size * std::cos (angle), size * 2.6f, angle };
            }
            return count;
        }

        bool readHand (const Picture& p, const Region& r, float sure, std::array<Point, HandPose::numPoints>& points)
        {
            cut (p, r, handInput);
            constexpr std::array<const char*, 2> names { "Identity", "Identity_1" };
            const auto results = run (hand, handInput, names);
            if (results[0].GetTensorTypeAndShapeInfo().GetElementCount() != points.size() * 3
                || ! (results[1].GetTensorData<float>()[0] >= sure))
                return false;

            const auto* values = results[0].GetTensorData<float>();
            const auto k = r.size / (float) handInput, c = std::cos (r.angle) * k, s = std::sin (r.angle) * k;
            for (std::size_t i = 0; i < points.size(); ++i)
            {
                const auto du = values[i * 3] - (float) handInput * 0.5f, dv = values[i * 3 + 1] - (float) handInput * 0.5f;
                points[i] = { r.x + c * du - s * dv, r.y + s * du + c * dv };
                if (! std::isfinite (points[i].x) || ! std::isfinite (points[i].y))
                    return false;
            }
            return true;
        }

        /** Where to look in the next picture: round the palm and finger bases seen in this one. */
        static Region around (const std::array<Point, HandPose::numPoints>& points)
        {
            const auto middle = (points[5] + points[13]) * 0.25f + points[9] * 0.5f;
            const auto angle = uprightAngle (points[0], middle);
            const auto c = std::cos (angle), s = std::sin (angle);
            auto minX = 1.0e9f, minY = 1.0e9f, maxX = -1.0e9f, maxY = -1.0e9f;
            for (const std::size_t i : { 0, 1, 2, 3, 5, 6, 9, 10, 13, 14, 17, 18 })
            {
                const auto x = c * points[i].x + s * points[i].y, y = -s * points[i].x + c * points[i].y;
                minX = std::min (minX, x);  maxX = std::max (maxX, x);
                minY = std::min (minY, y);  maxY = std::max (maxY, y);
            }
            const auto x = (minX + maxX) * 0.5f, y = (minY + maxY) * 0.5f - 0.1f * (maxY - minY);
            return { c * x - s * y, s * x + c * y, std::max (maxX - minX, maxY - minY) * 2.0f, angle };
        }

        Ort::Env environment { ORT_LOGGING_LEVEL_ERROR, "AURORA" };
        Ort::Session palm { nullptr }, hand { nullptr };
        std::array<Point, numAnchors> anchors {};
        std::vector<float> input;
        std::array<Track, 2> tracks;
        std::array<Region, 4> candidates {};
        double lastSearch = -1.0;
    };
}

std::unique_ptr<HandDetector> HandDetector::create (const std::filesystem::path& runtime, std::span<const std::byte> palmModel,
                                                    std::span<const std::byte> handModel, std::string& error)
{
    const auto* api = openRuntime (runtime, error);
    if (api == nullptr)
        return {};
    Ort::InitApi (api);
    try
    {
        return std::make_unique<Detector> (palmModel, handModel);
    }
    catch (const Ort::Exception& e)
    {
        error = e.what();
        return {};
    }
}
} // namespace aurora::hand
