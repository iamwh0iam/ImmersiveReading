#include "PCH.h"

#include "VrInput.h"

#include "Logging.h"

#include <Windows.h>

#include <algorithm>

namespace immersive_reading
{
#if IR_ENABLE_OPENVR
    namespace
    {
        namespace vr019
        {
            constexpr int kGetTrackedDeviceIndexForControllerRole = 18;
            constexpr int kGetControllerState = 34;

            using FnGetRole = vr::TrackedDeviceIndex_t(*)(void*, vr::ETrackedControllerRole);
            using FnGetState = bool(*)(void*, vr::TrackedDeviceIndex_t, vr::VRControllerState_t*, uint32_t);

            inline void** Vtable(vr::IVRSystem* sys)
            {
                return *reinterpret_cast<void***>(sys);
            }

            vr::TrackedDeviceIndex_t GetDeviceIndexForRole(
                vr::IVRSystem* sys, vr::ETrackedControllerRole role)
            {
                auto fn = reinterpret_cast<FnGetRole>(Vtable(sys)[kGetTrackedDeviceIndexForControllerRole]);
                return fn(sys, role);
            }

            bool GetControllerState(
                vr::IVRSystem* sys, vr::TrackedDeviceIndex_t idx,
                vr::VRControllerState_t* state, uint32_t size)
            {
                auto fn = reinterpret_cast<FnGetState>(Vtable(sys)[kGetControllerState]);
                return fn(sys, idx, state, size);
            }
        }

        const uint64_t kTrigMask = vr::ButtonMaskFromId(vr::k_EButton_SteamVR_Trigger);
        const uint64_t kGripMask = vr::ButtonMaskFromId(vr::k_EButton_Grip);
        constexpr float kHapticPulseSeconds = 0.003f;

        VrInput* g_instance = nullptr;
    }

    struct VrInput::OpenVRHookManagerAPI
    {
        virtual bool IsInitialized() = 0;

        using GetControllerStateCB = bool(*)(
            vr::TrackedDeviceIndex_t,
            const vr::VRControllerState_t*,
            uint32_t,
            vr::VRControllerState_t*);
        using WaitGetPosesCB = vr::EVRCompositorError(*)(
            vr::TrackedDevicePose_t*, uint32_t,
            vr::TrackedDevicePose_t*, uint32_t);

        virtual void RegisterControllerStateCB(GetControllerStateCB) = 0;
        virtual void RegisterGetPosesCB(WaitGetPosesCB) = 0;
        virtual void UnregisterControllerStateCB(GetControllerStateCB) = 0;
        virtual void UnregisterGetPosesCB(WaitGetPosesCB) = 0;

        virtual vr::IVRSystem* GetVRSystem() const = 0;
        virtual vr::IVRCompositor* GetVRCompositor() const = 0;
    };
#endif

    bool VrInput::Init()
    {
#if IR_ENABLE_OPENVR
        if (initialized_) {
            return system_ != nullptr;
        }
        initialized_ = true;
        g_instance = this;
        return TryAttach();
#else
        return false;
#endif
    }

    bool VrInput::TryAttach()
    {
#if IR_ENABLE_OPENVR
        if (system_) {
            return true;
        }
        return Attach();
#else
        return false;
#endif
    }

#if IR_ENABLE_OPENVR
    bool VrInput::Attach()
    {
        if (!hookApi_) {
            HMODULE hookModule = ::LoadLibraryA("skyrimvrtools.dll");
            if (!hookModule) {
                log::Warn("VR", "skyrimvrtools.dll not found");
                return false;
            }

            using GetVRHookManagerFn = OpenVRHookManagerAPI*(*)();
            auto* getHookManager = reinterpret_cast<GetVRHookManagerFn>(
                ::GetProcAddress(hookModule, "GetVRHookManager"));
            if (!getHookManager) {
                log::Warn("VR", "GetVRHookManager export missing");
                return false;
            }

            hookApi_ = getHookManager();
            if (!hookApi_) {
                log::Warn("VR", "GetVRHookManager returned null");
                return false;
            }
        }

        if (!hookApi_->IsInitialized()) {
            log::Warn("VR", "SkyrimVRTools hook not initialized yet");
            return false;
        }

        system_ = hookApi_->GetVRSystem();
        if (!system_) {
            log::Warn("VR", "IVRSystem is null");
            return false;
        }

        RegisterCallback();
        log::Info("VR", "VR input enabled via SkyrimVRTools");
        return true;
    }

    void VrInput::RegisterCallback()
    {
        if (callbackRegistered_) {
            return;
        }
        hookApi_->RegisterControllerStateCB(&VrInput::ControllerStateCB);
        callbackRegistered_ = true;
        log::Debug("VR", "Controller state callback registered");
    }

    void VrInput::ResetEdgeState()
    {
        prevLeftTrigger_ = latestSnap_.leftTriggerDown;
        prevRightTrigger_ = latestSnap_.rightTriggerDown;
        prevLeftGrip_ = latestSnap_.leftGripDown;
        prevRightGrip_ = latestSnap_.rightGripDown;
        leftTrigHolding_ = false;
        leftTrigHoldFired_ = false;
    }

    bool VrInput::ControllerStateCB(
        vr::TrackedDeviceIndex_t deviceIndex,
        const vr::VRControllerState_t* original,
        uint32_t /*stateSize*/,
        vr::VRControllerState_t* output)
    {
        if (original && output) {
            *output = *original;
        }

        if (g_instance && original) {
            g_instance->OnControllerState(deviceIndex, *original);

            if (g_instance->active_ && g_instance->inputBlockActive_ && output) {
                output->ulButtonPressed &= ~kTrigMask;
                output->ulButtonTouched &= ~kTrigMask;
                output->rAxis[1].x = 0.0f;
                output->rAxis[1].y = 0.0f;
            }
        }

        return true;
    }

    void VrInput::OnControllerState(
        vr::TrackedDeviceIndex_t deviceIndex,
        const vr::VRControllerState_t& cs)
    {
        if (!system_) {
            return;
        }

        const auto leftIdx = vr019::GetDeviceIndexForRole(system_, vr::TrackedControllerRole_LeftHand);
        const auto rightIdx = vr019::GetDeviceIndexForRole(system_, vr::TrackedControllerRole_RightHand);

        const bool isLeft = (deviceIndex == leftIdx);
        const bool isRight = (deviceIndex == rightIdx);
        if (!isLeft && !isRight) {
            return;
        }

        const bool trigButton = (cs.ulButtonPressed & kTrigMask) != 0;
        const float trigAxis = cs.rAxis[1].x;
        const bool trigDown = trigButton || trigAxis >= triggerPressThreshold_;
        const bool gripDown = (cs.ulButtonPressed & kGripMask) != 0
                           || (cs.ulButtonTouched & kGripMask) != 0;

        if (isLeft) {
            latestSnap_.leftTriggerDown = trigDown;
            latestSnap_.leftGripDown = gripDown;

            latestDiag_.left.valid = true;
            latestDiag_.left.buttonsPressed = cs.ulButtonPressed;
            latestDiag_.left.buttonsTouched = cs.ulButtonTouched;
            for (int i = 0; i < 5; ++i) {
                latestDiag_.left.axes[i] = cs.rAxis[i].x;
            }
            latestDiag_.buttons.leftTriggerDown = trigDown;
            latestDiag_.buttons.leftGripDown = gripDown;
        } else {
            latestSnap_.rightTriggerDown = trigDown;
            latestSnap_.rightGripDown = gripDown;

            latestDiag_.right.valid = true;
            latestDiag_.right.buttonsPressed = cs.ulButtonPressed;
            latestDiag_.right.buttonsTouched = cs.ulButtonTouched;
            for (int i = 0; i < 5; ++i) {
                latestDiag_.right.axes[i] = cs.rAxis[i].x;
            }
            latestDiag_.buttons.rightTriggerDown = trigDown;
            latestDiag_.buttons.rightGripDown = gripDown;
        }

        if (!active_) {
            return;
        }

        const bool prevTrig = isLeft ? prevLeftTrigger_ : prevRightTrigger_;
        const bool prevGrip = isLeft ? prevLeftGrip_ : prevRightGrip_;

        if (isLeft) {
            prevLeftTrigger_ = trigDown;
            prevLeftGrip_ = gripDown;
        } else {
            prevRightTrigger_ = trigDown;
            prevRightGrip_ = gripDown;
        }

        const bool trigEdge = !prevTrig && trigDown;
        const bool gripEdge = !prevGrip && gripDown;

        if (isLeft) {
            if (trigEdge) {
                leftTrigHolding_ = true;
                leftTrigHoldFired_ = false;
                leftTrigHoldStart_ = std::chrono::steady_clock::now();
            }
            if (!trigDown) {
                leftTrigHolding_ = false;
            }
            if (leftTrigHolding_ && trigDown && !leftTrigHoldFired_) {
                const auto elapsed = std::chrono::steady_clock::now() - leftTrigHoldStart_;
                if (elapsed >= kTriggerHoldDuration) {
                    leftTrigHoldFired_ = true;
                    log::Debug("INPUT", "Trigger hold 1s detected hand=left -> BookClose");
                    SKSE::GetTaskInterface()->AddUITask([this]() {
                        if (canHandleHotkey_ && !canHandleHotkey_()) {
                            return;
                        }
                        TriggerHaptic(true, kHapticPulseSeconds);
                        if (triggerHoldHandler_) {
                            triggerHoldHandler_();
                        }
                    });
                }
            }
        }

        if (trigEdge) {
            if (isLeft && leftTrigHoldFired_) {
                log::Debug("INPUT", "Left trigger edge suppressed (hold-close fired)");
            } else {
                const bool forward = isRight;
                log::Debug("INPUT", "Trigger edge hand={} -> Page{}", isLeft ? "left" : "right", forward ? "Forward" : "Back");
                SKSE::GetTaskInterface()->AddUITask([this, forward]() {
                    if (canHandleHotkey_ && !canHandleHotkey_()) {
                        return;
                    }
                    const bool leftHand = !forward;
                    TriggerHaptic(leftHand, kHapticPulseSeconds);
                    if (flipHandler_) {
                        flipHandler_(forward);
                    }
                });
            }
        }

        if (gripEdge) {
            log::Debug("INPUT", "Grip edge hand={}", isLeft ? "left" : "right");
            SKSE::GetTaskInterface()->AddUITask([this, isLeft]() {
                if (canHandleHotkey_ && !canHandleHotkey_()) {
                    return;
                }
                if (gripHandler_) {
                    gripHandler_(isLeft);
                }
            });
        }
    }
#endif

    VrButtonSnapshot VrInput::Poll() const
    {
#if IR_ENABLE_OPENVR
        return latestSnap_;
#else
        return {};
#endif
    }

    VrDiagSnapshot VrInput::PollDiag() const
    {
#if IR_ENABLE_OPENVR
        return latestDiag_;
#else
        return {};
#endif
    }

    void VrInput::SetActive(bool active)
    {
#if IR_ENABLE_OPENVR
        if (active) {
            ResetEdgeState();
        }
        active_ = active;
#endif
    }

    void VrInput::SetInputBlockActive(bool active)
    {
#if IR_ENABLE_OPENVR
        inputBlockActive_ = active;
#else
        (void)active;
#endif
    }

    void VrInput::SetTriggerPressThreshold(float threshold)
    {
#if IR_ENABLE_OPENVR
        triggerPressThreshold_ = std::clamp(threshold, 0.0f, 1.0f);
#else
        (void)threshold;
#endif
    }

    void VrInput::SetCanHandleHotkeyFn(std::function<bool()> fn)
    {
#if IR_ENABLE_OPENVR
        canHandleHotkey_ = std::move(fn);
#endif
    }

    void VrInput::SetFlipHandler(std::function<void(bool forward)> fn)
    {
#if IR_ENABLE_OPENVR
        flipHandler_ = std::move(fn);
#endif
    }

    void VrInput::SetGripHandler(std::function<void(bool leftHand)> fn)
    {
#if IR_ENABLE_OPENVR
        gripHandler_ = std::move(fn);
#endif
    }

    void VrInput::SetTriggerHoldHandler(std::function<void()> fn)
    {
#if IR_ENABLE_OPENVR
        triggerHoldHandler_ = std::move(fn);
#endif
    }

    void VrInput::TriggerHaptic(bool leftHand, float durationSeconds, float frequency, float amplitude)
    {
#if IR_ENABLE_OPENVR
        (void)frequency;
        if (durationSeconds <= 0.0f) {
            return;
        }
        if (!system_) {
            if (!TryAttach()) {
                return;
            }
        }
        const auto role = leftHand
            ? vr::TrackedControllerRole_LeftHand
            : vr::TrackedControllerRole_RightHand;
        const auto idx = vr019::GetDeviceIndexForRole(system_, role);
        if (idx == vr::k_unTrackedDeviceIndexInvalid) {
            return;
        }
        const float clampedAmplitude = std::clamp(amplitude, 0.0f, 1.0f);
        const float scaledSeconds = std::clamp(durationSeconds, 0.0f, 0.004f) * clampedAmplitude;
        const float microSecondsF = scaledSeconds * 1'000'000.0f;
        const auto microSeconds = static_cast<unsigned short>(
            std::clamp(microSecondsF, 0.0f, 3999.0f));
        if (microSeconds == 0) {
            return;
        }
        system_->TriggerHapticPulse(idx, 0, microSeconds);
#else
        (void)leftHand;
        (void)durationSeconds;
        (void)frequency;
        (void)amplitude;
#endif
    }

    bool VrInput::IsReady() const
    {
#if IR_ENABLE_OPENVR
        return system_ != nullptr;
#else
        return false;
#endif
    }
}
