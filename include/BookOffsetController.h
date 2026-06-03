#pragma once

#include "PCH.h"

#include "BookModelType.h"

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>

namespace immersive_reading
{
    struct BookOffsetCloneHook;

    class BookOffsetController
    {
    public:
        struct OffsetPose
        {
            RE::NiPoint3 translate{};
            float yawDeg = 0.0f;
            float pitchDeg = 0.0f;
            float rollDeg = 0.0f;
        };

        void InitializeFromIni(const std::filesystem::path& iniPath);
        void InstallCloneHookOnce();
        void SetDesiredHand(bool left);
        void SetModelType(ModelType type);
        void NotifyProxyActive(bool active);
        void TickApplyRetries();
        std::optional<OffsetPose> GetCurrentEditablePose() const;
        bool AdjustCurrentPoseTranslation(std::uint32_t axis, float delta);
        bool AdjustCurrentPoseRotation(std::uint32_t axis, float delta);
        bool ResetCurrentPoseToBase();
        bool ResetCurrentPoseToZero();
        bool SaveCurrentPoseAsBase();
        bool ReloadCurrentModelFromIni();

    private:
        friend struct BookOffsetCloneHook;

        enum class Hand
        {
            None = 0,
            Left = 1,
            Right = 2
        };

        static constexpr OffsetPose kPoseDefault{};

        static const char* HandToString(Hand hand);
        static RE::NiMatrix3 MakeRotationMatrix(float yawDeg, float pitchDeg, float rollDeg);

        Hand GetDesiredHand() const;
        std::size_t GetCurrentModelIndex() const;
        ModelType GetCurrentModelType() const;
        bool ApplyHandPose(Hand hand);
        bool ApplyCurrentPose();
        bool ApplyPoseToAll(const OffsetPose& pose);
        void ApplyPoseToNode(RE::NiAVObject* node, const OffsetPose& pose) const;
        const OffsetPose& ResolvePoseForHand(Hand hand) const;
        OffsetPose& ResolveEditablePoseForHand(Hand hand);
        const OffsetPose& ResolveBasePoseForHand(Hand hand) const;

        std::string nodeName_{ "BookOffset" };
        std::filesystem::path iniPath_{};
        std::array<OffsetPose, kModelTypeCount> rightPoseBase_{};
        std::array<OffsetPose, kModelTypeCount> leftPoseBase_{};
        std::array<OffsetPose, kModelTypeCount> rightPoseEditable_{};
        std::array<OffsetPose, kModelTypeCount> leftPoseEditable_{};
        std::atomic_int modelType_{ static_cast<int>(ModelType::BookStandard) };

        std::atomic_int desiredHand_{ static_cast<int>(Hand::None) };
        std::atomic_bool active_{ false };
        std::atomic_uint32_t retriesRemaining_{ 0 };
        std::atomic_bool poseApplied_{ false };
        std::atomic_bool pendingLogged_{ false };
    };
}
