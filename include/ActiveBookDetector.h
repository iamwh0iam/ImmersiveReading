#pragma once

#include "PCH.h"

#include "BookModelType.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace immersive_reading
{
    enum class GrabSource
    {
        kUnknown,
        kGrip,
        kTrigger
    };

    struct ActiveBookInfo
    {
        RE::TESObjectREFR* refr = nullptr;
        RE::TESObjectBOOK* book = nullptr;
        RE::FormID formID = 0;
        std::string editorID;
        std::string spellEditorID;
        std::string name;
        bool isLeftHand = false;
        bool incantationFound = false;
        ModelType modelType = ModelType::BookStandard;
        std::string modelPath;
        GrabSource grabSource = GrabSource::kUnknown;
    };

    class ActiveBookDetector
    {
    public:
        using ActiveBookChangedCallback = std::function<void(const ActiveBookInfo* info)>;

        void SetActiveBookChangedCallback(ActiveBookChangedCallback callback);
        void OnGrabbed(bool isLeft, RE::TESObjectREFR* refr, GrabSource grabSource = GrabSource::kUnknown);
        void OnDropped(bool isLeft, RE::TESObjectREFR* refr);
        void OnStashed(bool isLeft, RE::TESForm* form);
        void ForceClear();

        static std::optional<ActiveBookInfo> CreateActiveBookInfo(
            bool isLeft,
            RE::TESObjectREFR* refr,
            RE::TESObjectBOOK* book,
            GrabSource grabSource = GrabSource::kUnknown);

        const ActiveBookInfo* GetActiveBookInfo() const;

    private:
        void SetActive(bool isLeft, RE::TESObjectREFR* refr, RE::TESForm* base, GrabSource grabSource);
        void ClearActive(bool notify = true);
        static bool IsBookForm(const RE::TESForm* form);

        RE::TESObjectREFR* active_refr_ = nullptr;
        std::uint32_t active_base_form_id_ = 0;
        std::string active_name_;
        std::string active_editor_id_;
        bool active_is_left_ = false;
        std::optional<ActiveBookInfo> active_info_;

        ActiveBookChangedCallback on_changed_{};
    };
}
