#pragma once

#include "PCH.h"

#include <chrono>
#include <functional>

namespace immersive_reading
{
    enum class SwipeAxis
    {
        Lateral,
        Vertical
    };

    struct GestureSettings
    {
        bool enabled{ true };
        float detectionRange{ 20.0f };
        float speedThreshold{ 40.0f };
        float swipeStrictness{ 2.0f };
        bool showDetectionRange{ false };
        bool proximityFromHand{ false };
    };

    class SwipeDetector
    {
    public:
        using FlipHandler = std::function<void(bool forward)>;
        using SwipeAllowedFn = std::function<bool()>;

        void SetFlipHandler(FlipHandler handler);
        void SetSwipeAllowedFn(SwipeAllowedFn fn);
        void SetSettings(const GestureSettings& settings);

        void Tick(const RE::NiPoint3& freeHandPos,
            const RE::NiPoint3& bookPos,
            const RE::NiMatrix3& bookRot,
            float deltaTime,
            SwipeAxis axis);

        void Reset();

    private:
        FlipHandler flipHandler_;
        SwipeAllowedFn swipeAllowed_;
        GestureSettings settings_;

        RE::NiPoint3 prevHandPos_{};
        bool hasPrevPos_{ false };
        std::chrono::steady_clock::time_point lastRejectedLogTime_{};
        std::chrono::steady_clock::time_point lastProximityLogTime_{};
    };
}
