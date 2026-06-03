#include "PCH.h"

#include "BookFlipController.h"

#include "Logging.h"

#include <chrono>
#include <optional>
#include <thread>

namespace immersive_reading
{
    namespace
    {
        constexpr std::string_view kEvtOpen = "Open"sv;
        constexpr std::string_view kEvtClose = "Close"sv;
        constexpr std::string_view kEvtFwd = "PageForward"sv;
        constexpr std::string_view kEvtBack = "PageBack"sv;
        constexpr std::string_view kSoundPlugin = "Skyrim.esm"sv;
        constexpr std::uint32_t kSndOpenLocal = 0x0007EA3A;
        constexpr std::uint32_t kSndCloseLocal = 0x0007EA3B;
        constexpr std::uint32_t kSndFwdLocal = 0x0007EA3C;
        constexpr std::uint32_t kSndBackLocal = 0x0008691D;

        std::optional<RE::FormID> ResolveFormID(std::uint32_t localID)
        {
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) {
                return std::nullopt;
            }

            const auto idxOpt = dh->GetModIndex(kSoundPlugin);
            if (!idxOpt) {
                return std::nullopt;
            }

            const std::uint32_t formID = (std::uint32_t(*idxOpt) << 24) | (localID & 0x00FFFFFF);
            return formID;
        }

        void PlaySoundFromLocalID(std::uint32_t localID, RE::TESObjectREFR* source)
        {
            auto* audio = RE::BSAudioManager::GetSingleton();
            if (!audio) {
                log::Warn("SOUND", "BSAudioManager missing; cannot play sound");
                return;
            }

            const auto formID = ResolveFormID(localID);
            if (!formID) {
                log::Warn("SOUND", "Cannot resolve formID from {}:0x{:06X}", kSoundPlugin, localID & 0x00FFFFFF);
                return;
            }

            auto* form = RE::TESForm::LookupByID(*formID);
            auto* sound = form ? form->As<RE::BGSSoundDescriptorForm>() : nullptr;
            if (!sound) {
                log::Warn("SOUND", "FormID 0x{:08X} is not a sound descriptor", *formID);
                return;
            }

            RE::BSSoundHandle handle;
            if (!audio->BuildSoundDataFromDescriptor(handle, sound)) {
                log::Warn("SOUND", "BuildSoundDataFromDescriptor failed for 0x{:08X}", *formID);
                return;
            }

            if (source) {
                if (auto* node = source->Get3D()) {
                    handle.SetObjectToFollow(node);
                }
            }

            if (!handle.Play()) {
                log::Warn("SOUND", "Failed to play sound 0x{:08X}", *formID);
            }
        }
    }

    BookFlipController::BookFlipController(BookState& state,
        BookPageTextureManager& textures,
        NotifyEventFn notifyEvent,
        OpenCompletedFn openCompleted,
        ScheduleTaskFn scheduleTask,
        SpreadChangedFn spreadChanged)
        : state_(state)
        , textures_(textures)
        , notifyEvent_(std::move(notifyEvent))
        , openCompleted_(std::move(openCompleted))
        , scheduleTask_(std::move(scheduleTask))
        , spreadChanged_(std::move(spreadChanged))
    {}

    bool BookFlipController::ShouldLogFlipInProgressOnce()
    {
        const bool wasLogged = flipInProgressLogEmitted_.exchange(true);
        return !wasLogged;
    }

    std::size_t BookFlipController::GetNextSpreadIndex() const
    {
        const auto total = state_.totalPages.load();
        const bool noteMode = state_.noteMode.load();
        if (total == 0) {
            return state_.currentSpreadIndex.load();
        }

        if (noteMode) {
            const auto current = state_.currentSpreadIndex.load();
            if (current + 1 >= total) {
                return current;
            }
            return current + 1;
        }

        const auto spreadCount = (total + 1) / 2;
        const auto currentSpread = state_.currentSpreadIndex.load() / 2;
        if (currentSpread + 1 >= spreadCount) {
            return state_.currentSpreadIndex.load();
        }

        return (currentSpread + 1) * 2;
    }

    std::size_t BookFlipController::GetPrevSpreadIndex() const
    {
        const bool noteMode = state_.noteMode.load();
        if (noteMode) {
            const auto current = state_.currentSpreadIndex.load();
            if (current == 0) {
                return current;
            }
            return current - 1;
        }

        const auto currentSpread = state_.currentSpreadIndex.load() / 2;
        if (currentSpread == 0) {
            return state_.currentSpreadIndex.load();
        }

        return (currentSpread - 1) * 2;
    }

    void BookFlipController::ResetStateOnly()
    {
        state_.bookOpen.store(false);
        state_.pagePairsSwapped.store(false);
        state_.currentSpreadIndex.store(0);
        state_.flipInProgress.store(false);
        flipInProgressLogEmitted_.store(false);
    }

    void BookFlipController::StartFinalizeAfterFlip(const char* reason, bool finalPairIs34, std::size_t finalSpread, IPageTextureApplier* applier, bool resetSpreadAfterUnlock)
    {
        const std::string reasonCopy = reason ? reason : "flip";
        const bool finalPairIs34Copy = finalPairIs34;
        const std::size_t finalSpreadCopy = finalSpread;

        std::thread([this, applier, reasonCopy, finalPairIs34Copy, finalSpreadCopy, resetSpreadAfterUnlock]() {
            using namespace std::chrono_literals;

            constexpr auto kInitialDelay = 33ms;
            constexpr auto kOpenCloseUnlockDelay = 1050ms;
            constexpr auto kPageUnlockDelay = 1050ms;

            std::chrono::milliseconds initialDelay{ 0 };
            std::chrono::milliseconds unlockDelay{ 0 };

            if (reasonCopy == "Open" || reasonCopy == "Close") {
                initialDelay = kInitialDelay;
                unlockDelay = kOpenCloseUnlockDelay;
            } else if (reasonCopy == "PageForward" || reasonCopy == "PageBack") {
                initialDelay = kInitialDelay;
                unlockDelay = kPageUnlockDelay;
            } else {
                log::Error("ANIM", "Unsupported reason='{}' in StartFinalizeAfterFlip", reasonCopy);
                return;
            }

            log::Debug("ANIM",
                "AnimTiming reason={} | initialDelay={}ms | unlockDelay={}ms",
                reasonCopy,
                initialDelay.count(),
                unlockDelay.count());

            std::this_thread::sleep_for(initialDelay);
            if (reasonCopy != "Close") {
                scheduleTask_([this, applier, reasonCopy, finalPairIs34Copy, finalSpreadCopy]() {
                    if (applier && applier->HasReady3D()) {
                        const bool ok = textures_.ApplySpreadToPairByState(*applier, finalPairIs34Copy, finalSpreadCopy);
                        log::Debug("SWAP", "{} | finalize apply | ok={} | finalPairIs34={} | spread={}",
                            reasonCopy, ok, finalPairIs34Copy, finalSpreadCopy / 2 + 1);
                    }
                });
            }

            std::this_thread::sleep_for(unlockDelay);
            if (resetSpreadAfterUnlock) {
                scheduleTask_([this]() {
                    state_.currentSpreadIndex.store(0);
                    spreadChanged_(state_.currentSpreadIndex.load());
                    log::Debug("SWAP", "Finalize Close -> reset to spread0");
                });
            }
            state_.flipInProgress.store(false);
            flipInProgressLogEmitted_.store(false);
            if (reasonCopy == "Open" && openCompleted_) {
                openCompleted_();
            }
        }).detach();
    }

    void BookFlipController::HandlePageFlip(bool forward, IPageTextureApplier& applier)
    {
        textures_.RefreshPageCount();
        const bool noteMode = state_.noteMode.load();

        if (textures_.GetTotalPages() == 0) {
            if (forward && !state_.bookOpen.load()) {
                if (state_.flipInProgress.load()) {
                    log::Debug("SWAP", "Open ignored: flip in progress");
                    return;
                }
                state_.bookOpen.store(true);
                state_.pagePairsSwapped.store(false);
                state_.currentSpreadIndex.store(0);
                state_.flipInProgress.store(true);
                notifyEvent_(kEvtOpen);
                PlaySoundFromLocalID(kSndOpenLocal, RE::PlayerCharacter::GetSingleton());
                StartFinalizeAfterFlip("Open", false, 0, nullptr);
                spreadChanged_(state_.currentSpreadIndex.load());
                return;
            }

            if (!forward && state_.bookOpen.load()) {
                state_.flipInProgress.store(true);
                notifyEvent_(kEvtClose);
                PlaySoundFromLocalID(kSndCloseLocal, RE::PlayerCharacter::GetSingleton());
                state_.bookOpen.store(false);
                StartFinalizeAfterFlip("Close", false, 0, nullptr);
                spreadChanged_(state_.currentSpreadIndex.load());
                return;
            }

            if (forward && state_.bookOpen.load()) {
                if (state_.flipInProgress.load()) {
                    if (ShouldLogFlipInProgressOnce()) {
                        log::Debug("SWAP", "Flip ignored: animation in progress");
                    }
                    return;
                }
                state_.flipInProgress.store(true);
                flipInProgressLogEmitted_.store(false);
                if (!noteMode) {
                    notifyEvent_(kEvtFwd);
                }
                PlaySoundFromLocalID(kSndFwdLocal, RE::PlayerCharacter::GetSingleton());
                StartFinalizeAfterFlip("PageForward", state_.pagePairsSwapped.load(), state_.currentSpreadIndex.load(), nullptr);
                spreadChanged_(state_.currentSpreadIndex.load());
                return;
            }

            return;
        }

        if (forward && !state_.bookOpen.load()) {
            if (state_.flipInProgress.load()) {
                log::Debug("SWAP", "Open ignored: flip in progress");
                return;
            }
            const bool applyOk = textures_.ApplySpreadToPairByState(applier, false, 0);
            log::Debug("SWAP", "First open -> apply spread1 to pair12 | ok={}", applyOk);
            state_.bookOpen.store(true);
            state_.pagePairsSwapped.store(false);
            state_.currentSpreadIndex.store(0);
            state_.flipInProgress.store(true);
            notifyEvent_(kEvtOpen);
            PlaySoundFromLocalID(kSndOpenLocal, RE::PlayerCharacter::GetSingleton());
            StartFinalizeAfterFlip("Open", false, 0, &applier);
            spreadChanged_(state_.currentSpreadIndex.load());
            return;
        }

        if (state_.flipInProgress.load()) {
            if (ShouldLogFlipInProgressOnce()) {
                log::Debug("SWAP", "Flip ignored: animation in progress");
            }
            return;
        }

        const auto currentSpread = state_.currentSpreadIndex.load();
        const auto targetSpread = forward ? GetNextSpreadIndex() : GetPrevSpreadIndex();
        if (targetSpread == state_.currentSpreadIndex.load()) {
            if (noteMode) {
                log::Debug("SWAP", "Flip ignored: already at boundary (page={})", state_.currentSpreadIndex.load() + 1);
            } else {
                log::Debug("SWAP", "Flip ignored: already at boundary (spread={})", state_.currentSpreadIndex.load() / 2 + 1);
            }
            if (!forward && currentSpread == 0 && state_.bookOpen.load()) {
                state_.flipInProgress.store(true);
                notifyEvent_(kEvtClose);
                PlaySoundFromLocalID(kSndCloseLocal, RE::PlayerCharacter::GetSingleton());
                state_.bookOpen.store(false);
                StartFinalizeAfterFlip("Close", false, 0, &applier);
                spreadChanged_(state_.currentSpreadIndex.load());
            }
            return;
        }

        const bool immediatePairIs34 = forward ? false : true;
        const bool finalPairIs34 = forward ? true : false;

        const bool preloadOldOk = textures_.ApplySpreadToPairByState(applier, immediatePairIs34, currentSpread);
        log::Debug("SWAP", "Preload immediate pair with CURRENT spread={} | ok={} | immediatePairIs34={}",
            currentSpread / 2 + 1, preloadOldOk, immediatePairIs34);

        state_.flipInProgress.store(true);
        flipInProgressLogEmitted_.store(false);
        if (!noteMode) {
            notifyEvent_(forward ? kEvtFwd : kEvtBack);
        }
        PlaySoundFromLocalID(forward ? kSndFwdLocal : kSndBackLocal, RE::PlayerCharacter::GetSingleton());

        state_.pagePairsSwapped.store(finalPairIs34);
        state_.currentSpreadIndex.store(targetSpread);

        StartFinalizeAfterFlip(forward ? "PageForward" : "PageBack", finalPairIs34, targetSpread, &applier);
        spreadChanged_(state_.currentSpreadIndex.load());
    }

    void BookFlipController::ForceClose(IPageTextureApplier& applier)
    {
        if (!state_.bookOpen.load()) {
            log::Debug("SWAP", "ForceClose ignored: book already closed");
            return;
        }
        if (state_.flipInProgress.load()) {
            log::Debug("SWAP", "ForceClose ignored: flip in progress");
            return;
        }

        state_.flipInProgress.store(true);
        flipInProgressLogEmitted_.store(false);
        notifyEvent_(kEvtClose);
        PlaySoundFromLocalID(kSndCloseLocal, RE::PlayerCharacter::GetSingleton());
        state_.bookOpen.store(false);
        state_.pagePairsSwapped.store(false);

        StartFinalizeAfterFlip("Close", false, 0, &applier, true);
        log::Debug("SWAP", "ForceClose fired -> Close anim + reset to spread0 after unlock delay");
    }
}
