#pragma once

#include "PCH.h"

#include "BookModelType.h"

#include <optional>
#include <string>
#include <string_view>

namespace immersive_reading
{
    class ProxyBookController
    {
    public:
        enum class ActivationMode
        {
            kOnGrip = 1,
            kOnTrigger = 2
        };
        enum class HandAttachResult
        {
            kAttached,
            kWaitingForAnchor,
            kFailed
        };

        void Initialize();
        void ReloadConfig();
        bool EnsureEquipped(bool leftHand);
        void Unequip();
        void ForceUnequipForLoad();
        bool IsProxyEquippedInHand(bool leftHand) const;
        bool AdoptEquippedProxyForLoad(bool leftHand);
        void SetVisible(bool visible);
        HandAttachResult UpdateHandAttachment(bool needsAttach, bool leftHand);
        bool SetModelType(ModelType type);
        RE::TESObjectREFR* GetProxyRefr() const;
        bool IsAvailable() const;
        bool IsHandAttachActive() const;
        ActivationMode GetActivationMode() const;
        bool IsCoverSwapEnabled() const;
        bool IsNoteModelActive() const;
        const std::array<float, 10>& GetVrikFingerRange(ModelType type, bool leftHand, bool openRange) const;

    private:
        struct OffsetPose
        {
            RE::NiPoint3 translate{};
            float yawDeg{ 0.0f };
            float pitchDeg{ 0.0f };
            float rollDeg{ 0.0f };
        };

        struct AttachState
        {
            RE::NiPointer<RE::NiAVObject> proxyNode{};
            RE::NiPointer<RE::NiNode> originalParent{};
            RE::NiPointer<RE::NiNode> handNode{};
            bool active{ false };
        };

        void LoadConfig();
        RE::TESObjectWEAP* ResolveProxyWeapon();
        bool EnsureInventoryItem(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon);
        void RemoveInventoryItemIfOwned(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon);
        void RemoveInventoryItemIfPresent(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon);
        bool SetProxyModelPath(std::string_view path);
        void CaptureOriginalFirstPersonModelPath();
        void RestoreOriginalFirstPersonModelPath();
        HandAttachResult ApplyHandAttachment(bool leftHand);
        void ClearHandAttachment();
        HandAttachResult AttachToRoot(RE::NiAVObject* root, bool leftHand, AttachState& state, std::string_view label);
        bool ResolveHandNode(RE::NiAVObject* root, bool leftHand, RE::NiPointer<RE::NiNode>& outHand);
        RE::NiAVObject* FindPageAnchorNode(RE::NiAVObject* root) const;
        RE::NiNode* FindParentNode(RE::NiAVObject* obj) const;
        void CaptureOriginalParent(RE::NiAVObject* obj, AttachState& state);
        bool ReparentToHand(RE::NiAVObject* obj, RE::NiNode* hand);
        void ApplyHandOffset(RE::NiAVObject* obj, bool leftHand) const;

        RE::TESObjectWEAP* proxyWeapon_{ nullptr };
        RE::TESObjectREFR* proxyRefr_{ nullptr };
        bool available_{ false };
        bool equipped_{ false };
        bool inventoryInjected_{ false };
        bool handAttachActive_{ false };
        AttachState attach3p_{};
        AttachState attach1p_{};
        std::array<OffsetPose, kModelTypeCount> handOffsetRight_{};
        std::array<OffsetPose, kModelTypeCount> handOffsetLeft_{};
        std::string proxyPluginName_{ "ImmersiveReading.esp" };
        std::string proxyWeaponEditorID_{};
        std::string proxyRootNodeName_{ "Scene Root" };
        std::string bookOffsetNodeName_{ "BookOffset" };
        ActivationMode activationMode_{ ActivationMode::kOnTrigger };
        bool coverSwapEnabled_{ true };
        std::array<std::string, kModelTypeCount> proxyModelPaths_{};
        std::array<std::array<float, 10>, kModelTypeCount> vrikFingerCloseRangeRight_{};
        std::array<std::array<float, 10>, kModelTypeCount> vrikFingerCloseRangeLeft_{};
        std::array<std::array<float, 10>, kModelTypeCount> vrikFingerOpenRangeRight_{};
        std::array<std::array<float, 10>, kModelTypeCount> vrikFingerOpenRangeLeft_{};
        std::string originalFirstPersonModelPath_{};
        bool originalFirstPersonModelCaptured_{ false };
        std::string currentModelPath_{};
        ModelType activeModelType_{ ModelType::BookStandard };
        bool configSummaryLogged_{ false };
    };
}
