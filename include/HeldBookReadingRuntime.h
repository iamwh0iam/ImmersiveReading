#pragma once

#include "PCH.h"

#include "ActiveBookDetector.h"
#include "BookFlipController.h"
#include "BookPageGen.h"
#include "BookPageTextureManager.h"
#include "BookPagesCache.h"
#include "BookTextProvider.h"
#include "BookOffsetController.h"
#include "NiBookPageApplier.h"
#include "UiBlockDetector.h"
#include "ProxyBookController.h"
#include "SwipeDetector.h"
#include "VrInput.h"
#include "PageGenConfig.h"

#include <atomic>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace immersive_reading
{
    class HeldBookReadingRuntime
    {
    public:
        struct PersistedProxySession
        {
            RE::FormID originalBookRefrId{ 0 };
            RE::FormID originalBookBaseId{ 0 };
            bool isLeftHand{ false };
            ModelType modelType{ ModelType::BookStandard };
        };

        HeldBookReadingRuntime();

        void Initialize();
        bool HasProxyLoadCleanupState() const;
        void PrepareForGameLoad();
        void OnPostLoadGame();
        void QueuePostLoadRestore(const PersistedProxySession& state);
        std::optional<PersistedProxySession> GetPersistedProxySession() const;
        void OnRevertGame();
        void OnActiveBookChanged(const ActiveBookInfo* info);
        bool PauseProxyForInventoryOpen();
        bool ResumeProxyAfterInventoryClose();
        bool IsAutoReadDroppedBooksEnabled();
        bool TryActivateInventoryDroppedBook(RE::TESObjectREFR* refr, RE::TESObjectBOOK* book);
        VrInput* GetVrInput() { return &vrInput_; }

    private:
        void NotifyBookOpenedCompleted();
        void HandleBookGrabbed(const ActiveBookInfo& info);
        void HandleBookReleased();
        void RegisterHiggsCallbacks();
        void HandlePostVrikPostHiggs();
        RE::TESObjectREFR* ResolveGrabbedRefr() const;
        void StartPageGenWorker(const ActiveBookInfo& info, std::string bookText, const PageGenSettings& settings);
        void ApplyInitialSpread(const ActiveBookInfo& info);
        void DumpSceneGraph(const RE::NiAVObject* root, std::size_t maxNodes, int maxDepth) const;
        bool CanHandleHotkey() const;
        std::filesystem::path GetDataDirectory() const;
        bool UpdateProxyState(const ActiveBookInfo& info, bool adoptExistingEquip = false);
        bool IsPendingCoverSwapReady();
        bool TryApplyPendingCoverSwap();
        void CullOriginalBook(RE::TESObjectREFR* refr);
        void RestoreOriginalVisibility();
        void ToggleProxyRelease();
        void HandleTriggerHoldClose();
        bool GetActiveHandLeft() const;
        PageGenSettings BuildPageGenSettings(const ActiveBookInfo& info);
        void UpdateProximityMarker(RE::NiAVObject* bookNode);
        void PollPoseHotkeys();
        void RefreshPersistentProxySessionFromActiveInfo(const ActiveBookInfo& info);
        void ClearPersistedProxySession();
        void TryRestoreProxySessionPostLoad();
        void QueueInitialSpreadApply(RE::FormID formID);
        void TryApplyQueuedInitialSpread();

        BookTextProvider textProvider_{};
        BookPageGen pageGen_{};
        PageGenSettings pageGenSettingsBook_{};
        PageGenSettings pageGenSettingsNote_{};
        PageGenRuntimeSettings pageGenRuntimeSettings_{};
        BookPagesCache pagesCache_{ 8 };
        BookState bookState_{};
        BookPageTextureManager textureManager_;
        NiBookPageApplier textureApplier_;
        BookFlipController flipController_;
        VrInput vrInput_{};
        UiBlockDetector uiBlockDetector_{};
        ProxyBookController proxyController_{};
        BookOffsetController bookOffset_{};
        SwipeDetector swipeDetector_{};
        GestureSettings gestureSettings_{};
        ReadingSettings readingSettings_{};
        std::chrono::steady_clock::time_point lastPostHiggsTime_{};

        struct CoverSwapEntry
        {
            const char* sourceShapeName = nullptr;
            const char* targetShapeName = nullptr;
            std::string diffusePath{};
            std::string normalPath{};
        };

        std::vector<CoverSwapEntry> pendingCoverEntries_{};
        std::uint32_t pendingCoverTicks_{ 0 };
        std::uint32_t pendingCoverTicksMax_{ 12 };
        std::uint32_t pendingCoverRetryInterval_{ 2 };
        bool pendingCoverApply_{ false };
        bool pendingOriginalCull_{ false };
        RE::TESObjectREFR* pendingOriginalCullRefr_{ nullptr };
        bool originalHidden_{ false };
        std::atomic_bool active_{ false };
        std::atomic_bool workerRunning_{ false };
        std::atomic_int pageGenStartPage_{ 1 };
        std::atomic_int pageGenRequestedPage_{ 0 };
        std::optional<ActiveBookInfo> activeInfo_;
        std::string cachedBookText_;
        RE::FormID cachedBookTextFormID_{ 0 };
        bool hasCachedBookText_{ false };
        std::string currentPagesDir_;
        std::atomic_bool postHiggsRegistered_{ false };
        bool proxyActive_{ false };
        bool pendingProxyDrop_{ false };
        bool pendingProxyDropHandLeft_{ false };
        std::uint32_t pendingProxyDropStep_{ 0 };
        std::uint32_t pendingProxyDropTicks_{ 0 };
        std::chrono::steady_clock::time_point pendingProxyDropStart_{};
        std::uint32_t handAttachAttempts_{ 0 };
        bool handAttachWaitingLogged_{ false };
        std::uint32_t handAttachAttemptsMax_{ 12 };
        bool pendingCombatReset_{ false };
        float poseHotkeyStep_{ 1.0f };
        std::array<std::int16_t, 256> poseHotkeyPrev_{};
        std::optional<PersistedProxySession> persistedProxySession_{};
        std::optional<PersistedProxySession> pendingPostLoadRestoreState_{};
        std::optional<ActiveBookInfo> inventoryResumeInfo_{};
        bool pendingPostLoadRestore_{ false };
        std::uint32_t pendingPostLoadRestoreTicks_{ 0 };
        bool pendingPostLoadRestoreEnableRequested_{ false };
        bool pendingInitialSpreadApply_{ false };
        RE::FormID pendingInitialSpreadFormID_{ 0 };
        std::uint32_t pendingInitialSpreadTicks_{ 0 };
    };
}
