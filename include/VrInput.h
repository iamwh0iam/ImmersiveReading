#pragma once

#include <chrono>
#include <cstdint>
#include <functional>

#if IR_ENABLE_OPENVR
#include "openvr/openvr.h"
#endif

namespace immersive_reading
{
    struct VrButtonSnapshot
    {
        bool leftTriggerDown{ false };
        bool rightTriggerDown{ false };
        bool leftGripDown{ false };
        bool rightGripDown{ false };
    };

    struct VrControllerDiag
    {
        bool valid{ false };
        uint64_t buttonsPressed{ 0 };
        uint64_t buttonsTouched{ 0 };
        float axes[5]{};
    };

    struct VrDiagSnapshot
    {
        VrButtonSnapshot buttons{};
        VrControllerDiag left{};
        VrControllerDiag right{};
    };

    class VrInput
    {
    public:
        bool Init();
        bool TryAttach();
        bool IsReady() const;

        VrButtonSnapshot Poll() const;
        VrDiagSnapshot PollDiag() const;

        void SetActive(bool active);
        void SetInputBlockActive(bool active);
        void SetTriggerPressThreshold(float threshold);
        void SetCanHandleHotkeyFn(std::function<bool()> fn);
        void SetFlipHandler(std::function<void(bool forward)> fn);
        void SetGripHandler(std::function<void(bool leftHand)> fn);
        void SetTriggerHoldHandler(std::function<void()> fn);
        void TriggerHaptic(bool leftHand, float durationSeconds, float frequency = 150.0f, float amplitude = 0.35f);

    private:
#if IR_ENABLE_OPENVR
        struct OpenVRHookManagerAPI;

        bool Attach();
        void RegisterCallback();
        void ResetEdgeState();

        static bool ControllerStateCB(
            vr::TrackedDeviceIndex_t deviceIndex,
            const vr::VRControllerState_t* original,
            uint32_t stateSize,
            vr::VRControllerState_t* output);

        void OnControllerState(
            vr::TrackedDeviceIndex_t deviceIndex,
            const vr::VRControllerState_t& state);

        OpenVRHookManagerAPI* hookApi_{ nullptr };
        vr::IVRSystem* system_{ nullptr };
        bool initialized_{ false };
        bool callbackRegistered_{ false };
        bool active_{ false };
        bool inputBlockActive_{ false };

        bool prevLeftTrigger_{ false };
        bool prevRightTrigger_{ false };
        bool prevLeftGrip_{ false };
        bool prevRightGrip_{ false };

        bool leftTrigHolding_{ false };
        bool leftTrigHoldFired_{ false };
        std::chrono::steady_clock::time_point leftTrigHoldStart_{};
        static constexpr std::chrono::milliseconds kTriggerHoldDuration{ 1000 };
        float triggerPressThreshold_{ 0.55f };

        VrButtonSnapshot latestSnap_{};
        VrDiagSnapshot latestDiag_{};

        std::function<bool()> canHandleHotkey_{};
        std::function<void(bool forward)> flipHandler_{};
        std::function<void(bool leftHand)> gripHandler_{};
        std::function<void()> triggerHoldHandler_{};
#endif
    };
}