#include "PCH.h"

#include "HiggsAdapter.h"

#include "ActiveBookDetector.h"
#include "Logging.h"
#include "VrInput.h"

#include "higgsinterface001.h"



namespace immersive_reading::higgs
{
    namespace
    {
        HiggsPluginAPI::IHiggsInterface001* g_higgs_interface = nullptr;
        ActiveBookDetector* g_detector = nullptr;
        higgs::PostVrikCallback g_post_vrik_post_higgs{};
        bool g_post_vrik_registered = false;
        VrInput* g_vr_input = nullptr;

        GrabSource DetectGrabSource(bool isLeft)
        {
            if (!g_vr_input) {
                log::Warn("INPUT", "DetectGrabSource: VR input is null");
                return GrabSource::kUnknown;
            }

            if (!g_vr_input->IsReady()) {
                if (!g_vr_input->TryAttach()) {
                    log::Warn("INPUT", "DetectGrabSource: VR input not ready (attach failed)");
                    return GrabSource::kUnknown;
                }
                log::Debug("INPUT", "DetectGrabSource: VR input attached on demand");
            }

            const auto diag = g_vr_input->PollDiag();
            const auto& ctrl = isLeft ? diag.left : diag.right;
            const auto& snap = diag.buttons;
            const bool trigger = isLeft ? snap.leftTriggerDown : snap.rightTriggerDown;
            const bool grip = isLeft ? snap.leftGripDown : snap.rightGripDown;

            log::Info("INPUT", "DetectGrabSource hand={} pressed=0x{:X} touched=0x{:X} "
                "axes=[{:.2f},{:.2f},{:.2f},{:.2f},{:.2f}] -> trigger={} grip={}",
                isLeft ? "left" : "right",
                ctrl.buttonsPressed, ctrl.buttonsTouched,
                ctrl.axes[0], ctrl.axes[1], ctrl.axes[2], ctrl.axes[3], ctrl.axes[4],
                trigger, grip);

            if (trigger && !grip) {
                return GrabSource::kTrigger;
            }
            if (grip && !trigger) {
                return GrabSource::kGrip;
            }
            if (grip) {
                return GrabSource::kGrip;
            }
            return GrabSource::kUnknown;
        }

        void OnGrabbed(bool isLeft, RE::TESObjectREFR* refr)
        {
            if (g_detector) {
                const auto source = DetectGrabSource(isLeft);
                const char* srcLabel = source == GrabSource::kGrip ? "grip" :
                                       source == GrabSource::kTrigger ? "trigger" : "unknown";
                log::Debug("INPUT", "OnGrabbed hand={} source={} refr={}",
                    isLeft ? "left" : "right", srcLabel, static_cast<const void*>(refr));
                g_detector->OnGrabbed(isLeft, refr, source);
            }
        }

        void OnDropped(bool isLeft, RE::TESObjectREFR* refr)
        {
            if (g_detector) {
                g_detector->OnDropped(isLeft, refr);
            }
        }

        void OnStashed(bool isLeft, RE::TESForm* form)
        {
            if (g_detector) {
                g_detector->OnStashed(isLeft, form);
            }
        }
    }

    HiggsPluginAPI::IHiggsInterface001* GetInterface()
    {
        return g_higgs_interface;
    }

    ActiveBookDetector* GetActiveBookDetector()
    {
        return g_detector;
    }

    void RegisterPostVrikPostHiggsCallback(PostVrikCallback callback)
    {
        g_post_vrik_post_higgs = std::move(callback);
        if (!g_higgs_interface) {
            log::Warn("HIGGS", "PostVrikPostHiggs callback set before interface init");
            return;
        }

        if (g_post_vrik_registered) {
            log::Debug("HIGGS", "PostVrikPostHiggs callback updated");
            return;
        }

        g_higgs_interface->AddPostVrikPostHiggsCallback([]() {
            if (g_post_vrik_post_higgs) {
                g_post_vrik_post_higgs();
            }
        });
        g_post_vrik_registered = true;
        log::Debug("HIGGS", "PostVrikPostHiggs callback registered");
    }

    bool Initialize(SKSE::PluginHandle pluginHandle,
        const SKSE::MessagingInterface* messagingInterface,
        ActiveBookDetector& detector,
        VrInput* vrInput)
    {
        if (!messagingInterface) {
            log::Warn("HIGGS", "HIGGS interface not available; ActiveBookDetector disabled");
            return false;
        }

        g_higgs_interface = HiggsPluginAPI::GetHiggsInterface001(pluginHandle, messagingInterface);
        if (!g_higgs_interface) {
            log::Warn("HIGGS", "HIGGS interface not available; ActiveBookDetector disabled");
            return false;
        }

        g_detector = &detector;
        g_vr_input = vrInput;

        if (g_vr_input) {
            // Defer VR input initialization; attach on demand when first used.
        }

        g_higgs_interface->AddGrabbedCallback(OnGrabbed);
        g_higgs_interface->AddDroppedCallback(OnDropped);
        g_higgs_interface->AddStashedCallback(OnStashed);
        if (g_post_vrik_post_higgs && !g_post_vrik_registered) {
            g_higgs_interface->AddPostVrikPostHiggsCallback([]() {
                if (g_post_vrik_post_higgs) {
                    g_post_vrik_post_higgs();
                }
            });
            g_post_vrik_registered = true;
            log::Debug("HIGGS", "PostVrikPostHiggs callback registered (late)");
        }
        log::Debug("HIGGS", "HIGGS interface acquired; callbacks registered");
        return true;
    }
}
