#include "PCH.h"

#include "SwipeDetector.h"

#include "Logging.h"

#include <cmath>

namespace immersive_reading
{
    namespace
    {
        float Dot(const RE::NiPoint3& a, const RE::NiPoint3& b)
        {
            return a.x * b.x + a.y * b.y + a.z * b.z;
        }

        float Length(const RE::NiPoint3& v)
        {
            return std::sqrt(Dot(v, v));
        }

        RE::NiPoint3 GetColumn(const RE::NiMatrix3& mat, int col)
        {
            return RE::NiPoint3{
                mat.entry[0][col],
                mat.entry[1][col],
                mat.entry[2][col]
            };
        }
    }

    void SwipeDetector::SetFlipHandler(FlipHandler handler)
    {
        flipHandler_ = std::move(handler);
    }

    void SwipeDetector::SetSwipeAllowedFn(SwipeAllowedFn fn)
    {
        swipeAllowed_ = std::move(fn);
    }

    void SwipeDetector::SetSettings(const GestureSettings& settings)
    {
        settings_ = settings;
    }

    void SwipeDetector::Tick(const RE::NiPoint3& freeHandPos,
        const RE::NiPoint3& bookPos,
        const RE::NiMatrix3& bookRot,
        float deltaTime,
        SwipeAxis axis)
    {
        if (!settings_.enabled || !flipHandler_ || deltaTime <= 0.0f) {
            return;
        }

        const RE::NiPoint3 toHand{
            freeHandPos.x - bookPos.x,
            freeHandPos.y - bookPos.y,
            freeHandPos.z - bookPos.z
        };
        const float distance = Length(toHand);

        if (settings_.showDetectionRange) {
            log::Debug("SWIPE", "[PROXIMITY] dist={:.2f} radius={:.2f} inRange={}",
                distance, settings_.detectionRange, distance <= settings_.detectionRange);
        }

        if (distance > settings_.detectionRange) {
            hasPrevPos_ = false;
            log::Trace("SWIPE", "Hand outside proximity dist={:.1f} radius={:.1f}",
                distance, settings_.detectionRange);
            return;
        }

        if (!hasPrevPos_) {
            prevHandPos_ = freeHandPos;
            hasPrevPos_ = true;
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastProximityLogTime_).count() >= 1000) {
                log::Debug("SWIPE", "Hand entered proximity dist={:.1f}", distance);
                lastProximityLogTime_ = now;
            }
            return;
        }

        const RE::NiPoint3 delta{
            freeHandPos.x - prevHandPos_.x,
            freeHandPos.y - prevHandPos_.y,
            freeHandPos.z - prevHandPos_.z
        };
        prevHandPos_ = freeHandPos;

        const RE::NiPoint3 velocity{
            delta.x / deltaTime,
            delta.y / deltaTime,
            delta.z / deltaTime
        };

        const RE::NiPoint3 bookRight = GetColumn(bookRot, 0);
        const RE::NiPoint3 bookForward = GetColumn(bookRot, 1);
        const RE::NiPoint3 bookUp = GetColumn(bookRot, 2);

        const float lateralSpeed = Dot(velocity, bookRight);
        const float forwardSpeed = Dot(velocity, bookForward);
        const float verticalSpeed = Dot(velocity, bookUp);

        const float absLateral = std::abs(lateralSpeed);
        const float absForward = std::abs(forwardSpeed);
        const float absVertical = std::abs(verticalSpeed);

        const float axisSpeed = axis == SwipeAxis::Vertical ? verticalSpeed : lateralSpeed;
        const float absAxis = axis == SwipeAxis::Vertical ? absVertical : absLateral;
        const float maxOther = axis == SwipeAxis::Vertical
            ? std::max(absLateral, absForward)
            : std::max(absForward, absVertical);
        const char* axisLabel = axis == SwipeAxis::Vertical ? "vertical" : "lateral";

        log::Trace("SWIPE", "vel lateral={:.1f} fwd={:.1f} vert={:.1f} axis={} dist={:.1f} thr={:.1f} strict={:.2f}",
            lateralSpeed, forwardSpeed, verticalSpeed, axisLabel, distance, settings_.speedThreshold, settings_.swipeStrictness);

        if (absAxis < settings_.speedThreshold) {
            return;
        }

        if (maxOther > 0.01f && absAxis < settings_.swipeStrictness * maxOther) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastRejectedLogTime_).count() >= 1000) {
                log::Debug("SWIPE", "Rejected: not dominant axis axis={} speed={:.1f} max_other={:.1f} ratio={:.2f}",
                    axisLabel, absAxis, maxOther, absAxis / maxOther);
                lastRejectedLogTime_ = now;
            }
            return;
        }

        const bool forward = axisSpeed < 0.0f;

        if (swipeAllowed_ && !swipeAllowed_()) {
            return;
        }

        log::Info("SWIPE", "Swipe detected axis={} dir={} speed={:.1f} dist={:.1f}",
            axisLabel, forward ? "forward" : "back", axisSpeed, distance);

        flipHandler_(forward);
    }

    void SwipeDetector::Reset()
    {
        hasPrevPos_ = false;
        prevHandPos_ = {};
        log::Debug("SWIPE", "SwipeDetector reset");
    }

}
