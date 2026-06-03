#pragma once

#include "BookPageTextureManager.h"

#include <atomic>
#include <functional>
#include <string_view>

namespace immersive_reading
{
    class BookFlipController
    {
    public:
        using NotifyEventFn = std::function<void(std::string_view)>;
        using OpenCompletedFn = std::function<void()>;
        using ScheduleTaskFn = std::function<void(std::function<void()>)>;
        using SpreadChangedFn = std::function<void(std::size_t)>;

        BookFlipController(BookState& state,
            BookPageTextureManager& textures,
            NotifyEventFn notifyEvent,
            OpenCompletedFn openCompleted,
            ScheduleTaskFn scheduleTask,
            SpreadChangedFn spreadChanged);

        void HandlePageFlip(bool forward, IPageTextureApplier& applier);
        void ForceClose(IPageTextureApplier& applier);
        void ResetStateOnly();

        bool IsFlipInProgress() const { return state_.flipInProgress.load(); }

    private:
        bool ShouldLogFlipInProgressOnce();
        void StartFinalizeAfterFlip(const char* reason, bool finalPairIs34, std::size_t finalSpread, IPageTextureApplier* applier, bool resetSpreadAfterUnlock = false);
        std::size_t GetNextSpreadIndex() const;
        std::size_t GetPrevSpreadIndex() const;

        BookState& state_;
        BookPageTextureManager& textures_;
        NotifyEventFn notifyEvent_;
        OpenCompletedFn openCompleted_;
        ScheduleTaskFn scheduleTask_;
        SpreadChangedFn spreadChanged_;
        std::atomic_bool flipInProgressLogEmitted_{ false };
    };
}