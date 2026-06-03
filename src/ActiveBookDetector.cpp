#include "PCH.h"

#include "ActiveBookDetector.h"

#include "Logging.h"
#include "HiggsAdapter.h"
#include "SpellIncantationDb.h"

#include "higgsinterface001.h"

#include <fmt/format.h>

#include <Windows.h>

#include <filesystem>
#include <vector>

namespace immersive_reading
{
    namespace
    {
        using GetFormEditorIdFn = const char* (*)(std::uint32_t);

        std::string ResolveEditorId(const RE::TESForm* form)
        {
            if (!form) {
                return {};
            }

            if (const auto* direct = form->GetFormEditorID(); direct && direct[0] != '\0') {
                return std::string(direct);
            }

            static auto* tweaksModule = ::GetModuleHandleA("po3_Tweaks.dll");
            static auto tweaksResolver = tweaksModule
                ? reinterpret_cast<GetFormEditorIdFn>(::GetProcAddress(tweaksModule, "GetFormEditorID"))
                : nullptr;

            if (!tweaksResolver) {
                log::Debug("ACTIVEBOOK", "ResolveEditorId fallback: po3_Tweaks resolver unavailable form=0x{:08X}",
                    form->GetFormID());
                return {};
            }

            const char* editorID = tweaksResolver(form->GetFormID());
            if (!editorID || editorID[0] == '\0') {
                log::Debug("ACTIVEBOOK", "ResolveEditorId fallback: resolver returned empty form=0x{:08X}",
                    form->GetFormID());
                return {};
            }

            return std::string(editorID);
        }

        std::string ToLowerCopy(std::string_view text)
        {
            std::string out;
            out.reserve(text.size());
            for (char ch : text) {
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
            }
            return out;
        }

        bool EndsWith(std::string_view text, std::string_view suffix)
        {
            if (suffix.size() > text.size()) {
                return false;
            }
            return text.substr(text.size() - suffix.size()) == suffix;
        }

        ModelType ResolveModelType(std::string_view modelPath)
        {
            const auto lower = ToLowerCopy(modelPath);
            if (lower.empty()) {
                log::Debug("ACTIVEBOOK", "ResolveModelType fallback: empty model path -> BookStandard");
                return ModelType::BookStandard;
            }

            constexpr std::string_view kBookStandard[] = {
                "bcssebookstandard.nif",
                "spelltomealterationlowpoly.nif",
                "spelltomeconjurationlowpoly.nif",
                "spelltomedestructionlowpoly.nif",
                "spelltomeillusionlowpoly.nif",
                "spelltomerestorationlowpoly.nif"
            };
            for (const auto& suffix : kBookStandard) {
                if (EndsWith(lower, suffix)) {
                    return ModelType::BookStandard;
                }
            }
            if (EndsWith(lower, "bcssebooktall.nif")) {
                return ModelType::BookTall;
            }
            if (EndsWith(lower, "bcssejournal.nif")) {
                return ModelType::Journal;
            }
            if (EndsWith(lower, "bcssenote.nif") || EndsWith(lower, "bcssetreasuremap.nif")) {
                return ModelType::Note;
            }

            if (lower.find("journal") != std::string::npos) {
                return ModelType::Journal;
            }
            if (lower.find("note") != std::string::npos) {
                return ModelType::Note;
            }

            log::Debug("ACTIVEBOOK", "ResolveModelType fallback: unrecognized model '{}' -> BookStandard", modelPath);
            return ModelType::BookStandard;
        }

        std::string GetFormName(const RE::TESForm* form)
        {
            if (!form) {
                return {};
            }

            if (const auto* fullName = form->As<RE::TESFullName>()) {
                const auto* fullNameValue = fullName->GetFullName();
                return fullNameValue ? std::string(fullNameValue) : std::string{};
            }

            return {};
        }

        std::string_view SkillNameFromActorValue(RE::ActorValue value)
        {
            switch (value) {
            case RE::ActorValue::kOneHanded:
                return "One Handed";
            case RE::ActorValue::kTwoHanded:
                return "Two Handed";
            case RE::ActorValue::kArchery:
                return "Archery";
            case RE::ActorValue::kBlock:
                return "Block";
            case RE::ActorValue::kSmithing:
                return "Smithing";
            case RE::ActorValue::kHeavyArmor:
                return "Heavy Armor";
            case RE::ActorValue::kLightArmor:
                return "Light Armor";
            case RE::ActorValue::kPickpocket:
                return "Pickpocket";
            case RE::ActorValue::kLockpicking:
                return "Lockpicking";
            case RE::ActorValue::kSneak:
                return "Sneak";
            case RE::ActorValue::kAlchemy:
                return "Alchemy";
            case RE::ActorValue::kSpeech:
                return "Speech";
            case RE::ActorValue::kAlteration:
                return "Alteration";
            case RE::ActorValue::kConjuration:
                return "Conjuration";
            case RE::ActorValue::kDestruction:
                return "Destruction";
            case RE::ActorValue::kIllusion:
                return "Illusion";
            case RE::ActorValue::kRestoration:
                return "Restoration";
            case RE::ActorValue::kEnchanting:
                return "Enchanting";
            default:
                return "Unknown";
            }
        }

        std::string JoinStrings(const std::vector<std::string>& values, std::string_view separator)
        {
            if (values.empty()) {
                return {};
            }
            std::string result;
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (i > 0) {
                    result += separator;
                }
                result += values[i];
            }
            return result;
        }

        std::string JoinStrings(const std::vector<std::string_view>& values, std::string_view separator)
        {
            if (values.empty()) {
                return {};
            }
            std::string result;
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (i > 0) {
                    result += separator;
                }
                result += values[i];
            }
            return result;
        }

        std::filesystem::path GetDataDirectory()
        {
            wchar_t buf[MAX_PATH]{};
            const auto len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
            if (len == 0 || len >= MAX_PATH) {
                return {};
            }
            std::filesystem::path p(buf);
            return p.parent_path() / L"Data";
        }

        std::pair<std::string, std::string> GetBookFlagsAndTeaches(const RE::TESObjectBOOK* book)
        {
            if (!book) {
                return { "none", {} };
            }

            std::vector<std::string_view> flags;
            std::vector<std::string> teaches;

            if (book->TeachesSpell()) {
                flags.push_back("Teaches Spell");
                auto* mutableBook = const_cast<RE::TESObjectBOOK*>(book);
                if (auto* spell = mutableBook->GetSpell()) {
                    teaches.push_back(GetFormName(spell));
                } else {
                    teaches.push_back("Unknown");
                }
            }

            if (book->TeachesSkill()) {
                flags.push_back("Teaches Skill");
                teaches.emplace_back(SkillNameFromActorValue(book->GetSkill()));
            }

            if (flags.empty()) {
                return { "none", {} };
            }

            return { JoinStrings(flags, "|"), JoinStrings(teaches, "|") };
        }
    }

    void ActiveBookDetector::SetActiveBookChangedCallback(ActiveBookChangedCallback callback)
    {
        on_changed_ = std::move(callback);
    }

    const ActiveBookInfo* ActiveBookDetector::GetActiveBookInfo() const
    {
        if (!active_info_) {
            return nullptr;
        }
        return &(*active_info_);
    }

    std::optional<ActiveBookInfo> ActiveBookDetector::CreateActiveBookInfo(
        bool isLeft,
        RE::TESObjectREFR* refr,
        RE::TESObjectBOOK* book,
        GrabSource grabSource)
    {
        if (!refr || !book) {
            return std::nullopt;
        }

        auto* base = static_cast<RE::TESForm*>(book);
        ModelType modelType = ModelType::BookStandard;
        std::string modelPath;
        if (auto* asModel = base->As<RE::TESModel>()) {
            if (const auto* path = asModel->GetModel(); path && path[0] != '\0') {
                modelPath = path;
                modelType = ResolveModelType(modelPath);
            }
        }

        std::string spellEditorId;
        auto* mutableBook = const_cast<RE::TESObjectBOOK*>(book);
        if (auto* spell = mutableBook->GetSpell()) {
            spellEditorId = ResolveEditorId(spell);
        }

        ActiveBookInfo info{
            refr,
            book,
            book->GetFormID(),
            ResolveEditorId(base),
            spellEditorId,
            GetFormName(base),
            isLeft,
            false,
            modelType,
            modelPath,
            grabSource
        };

        if (book->TeachesSpell()) {
            RE::FormID spellFormID = 0;
            if (auto* spell = mutableBook->GetSpell()) {
                spellFormID = spell->GetFormID();
            }

            const auto dataDir = GetDataDirectory();
            if (!dataDir.empty()) {
                auto& db = SpellIncantationDb::GetSingleton();
                db.EnsureInitialized(dataDir);
                info.incantationFound =
                    db.FindByEditorIdOrFormId(spellEditorId, spellFormID).has_value();
            }
        }

        return info;
    }

    void ActiveBookDetector::ForceClear()
    {
        if (!active_info_) {
            active_refr_ = nullptr;
            active_base_form_id_ = 0;
            active_name_.clear();
            active_editor_id_.clear();
            active_is_left_ = false;
            return;
        }

        log::Debug("ACTIVEBOOK", "ActiveBook: force clear for load");
        ClearActive(false);
    }

    void ActiveBookDetector::OnGrabbed(bool isLeft, RE::TESObjectREFR* refr, GrabSource grabSource)
    {
        if (!refr) {
            return;
        }

        auto* base = refr->GetBaseObject();
        if (!IsBookForm(base)) {
            log::Debug("ACTIVEBOOK", "Grab ignored: base is not book form={}", static_cast<const void*>(base));
            return;
        }

        const auto baseFormId = base ? base->GetFormID() : 0;
        if (refr == active_refr_ || (baseFormId != 0 && baseFormId == active_base_form_id_)) {
            log::Debug("ACTIVEBOOK", "Grab ignored (already active) refr={}", static_cast<const void*>(refr));
            return;
        }

        SetActive(isLeft, refr, base, grabSource);
    }

    void ActiveBookDetector::OnDropped(bool, RE::TESObjectREFR* refr)
    {
        if (!refr || refr != active_refr_) {
            return;
        }

        log::Info("ACTIVEBOOK", "Drop received refr={}", static_cast<const void*>(refr));
        log::Debug("ACTIVEBOOK", "Drop accepted refr={}", static_cast<const void*>(refr));
        ClearActive();
    }

    void ActiveBookDetector::OnStashed(bool, RE::TESForm* form)
    {
        if (!form || active_base_form_id_ == 0) {
            return;
        }

        if (form->GetFormID() != active_base_form_id_) {
            return;
        }

        log::Debug("ACTIVEBOOK", "Stashed received form=0x{:08X}", form->GetFormID());
        ClearActive();
    }

    void ActiveBookDetector::SetActive(bool isLeft, RE::TESObjectREFR* refr, RE::TESForm* base, GrabSource grabSource)
    {
        active_refr_ = refr;
        active_base_form_id_ = base ? base->GetFormID() : 0;
        active_name_ = GetFormName(base);
        active_editor_id_.clear();
        active_is_left_ = isLeft;

        ModelType modelType = ModelType::BookStandard;
        std::string modelPath;
        if (base) {
            if (auto* asModel = base->As<RE::TESModel>()) {
                if (const auto* path = asModel->GetModel(); path && path[0] != '\0') {
                    modelPath = path;
                    modelType = ResolveModelType(modelPath);
                }
            }
        }

        const auto* book = base ? base->As<RE::TESObjectBOOK>() : nullptr;
        active_editor_id_ = ResolveEditorId(base);
        std::string spellEditorId;
        if (book) {
            auto* mutableBook = const_cast<RE::TESObjectBOOK*>(book);
            if (auto* spell = mutableBook->GetSpell()) {
                spellEditorId = ResolveEditorId(spell);
                log::Debug("ACTIVEBOOK",
                    "ActiveBook spell IDs form=0x{:08X} raw=0x{:08X} local=0x{:08X}",
                    spell->GetFormID(),
                    spell->GetRawFormID(),
                    spell->GetLocalFormID());
            }
        }
        if (base) {
            log::Debug("ACTIVEBOOK",
                "ActiveBook EDID debug base='{}' raw=0x{:08X} local=0x{:08X} spell='{}'",
                active_editor_id_,
                base->GetRawFormID(),
                base->GetLocalFormID(),
                spellEditorId);
        } else {
            log::Debug("ACTIVEBOOK", "ActiveBook EDID debug base='{}' spell='{}'", active_editor_id_, spellEditorId);
        }
        active_info_ = ActiveBookInfo{
            refr,
            const_cast<RE::TESObjectBOOK*>(book),
            active_base_form_id_,
            active_editor_id_,
            spellEditorId,
            active_name_,
            active_is_left_,
            false,
            modelType,
            modelPath,
            grabSource };

        if (book && book->TeachesSpell()) {
            RE::FormID spellFormID = 0;
            auto* mutableBook = const_cast<RE::TESObjectBOOK*>(book);
            if (auto* spell = mutableBook->GetSpell()) {
                spellFormID = spell->GetFormID();
            }

            const auto dataDir = GetDataDirectory();
            if (!dataDir.empty()) {
                auto& db = SpellIncantationDb::GetSingleton();
                db.EnsureInitialized(dataDir);
                active_info_->incantationFound =
                    db.FindByEditorIdOrFormId(spellEditorId, spellFormID).has_value();
            }
        }

        if (!modelPath.empty()) {
            log::Debug("ACTIVEBOOK", "ActiveBook model path='{}'", log::RelativePathForLog(modelPath));
        }

        if (auto* iface = higgs::GetInterface()) {
            const auto grabbedNode = iface->GetGrabbedNodeName(isLeft);
            const auto* grabbedObj = iface->GetGrabbedObject(isLeft);
            const auto msg = fmt::format(
                "Grab state: hand={} grabbedObj={} (activeRef={}) grabbedNode='{}'",
                isLeft ? "left" : "right",
                static_cast<const void*>(grabbedObj),
                static_cast<const void*>(refr),
                grabbedNode.c_str());
            log::Debug("HIGGS", "{}", msg);
        } else {
            log::Warn("HIGGS", "Grab state unavailable (interface null)");
        }

        if (refr) {
            const auto msg = fmt::format("ActiveBook 3D: first={} third={}",
                static_cast<const void*>(refr->Get3D(true)),
                static_cast<const void*>(refr->Get3D(false)));
            log::Debug("ACTIVEBOOK", "{}", msg);
        }

        if (on_changed_) {
            on_changed_(&(*active_info_));
        }

        const auto [bookFlags, bookTeaches] = GetBookFlagsAndTeaches(active_info_->book);
        const bool isSpellBook = active_info_->book && active_info_->book->TeachesSpell();
        const bool hasSpellEditor = !active_info_->spellEditorID.empty();
        const char* spellEditorLabel = hasSpellEditor ? active_info_->spellEditorID.c_str() : "<none>";
        const char* bookEditorLabel = !active_editor_id_.empty() ? active_editor_id_.c_str() : "<none>";
        const bool incantationFound = active_info_->incantationFound;
        if (bookFlags == "none") {
            if (isSpellBook) {
                log::Info("ACTIVEBOOK",
                    "ActiveBook: set ref={} form=0x{:08X} editor={} name=\"{}\" ModelType={} hand={} Flags=none EditorID={} Incantation={}",
                    static_cast<const void*>(refr),
                    active_base_form_id_,
                    bookEditorLabel,
                    active_name_,
                    ModelTypeToString(modelType),
                    active_is_left_ ? "left" : "right",
                    spellEditorLabel,
                    incantationFound ? "True" : "False");
            } else {
                log::Debug("ACTIVEBOOK",
                    "ActiveBook: set ref={} form=0x{:08X} editor={} name=\"{}\" ModelType={} hand={} Flags=none",
                    static_cast<const void*>(refr),
                    active_base_form_id_,
                    bookEditorLabel,
                    active_name_,
                    ModelTypeToString(modelType),
                    active_is_left_ ? "left" : "right");
            }
        } else {
            if (isSpellBook) {
                if (bookTeaches.empty()) {
                    log::Info("ACTIVEBOOK",
                        "ActiveBook: set ref={} form=0x{:08X} editor={} name=\"{}\" ModelType={} hand={} Flags=\"{}\" EditorID={} Incantation={}",
                        static_cast<const void*>(refr),
                        active_base_form_id_,
                        bookEditorLabel,
                        active_name_,
                        ModelTypeToString(modelType),
                        active_is_left_ ? "left" : "right",
                        bookFlags,
                        spellEditorLabel,
                        incantationFound ? "True" : "False");
                } else {
                    log::Info("ACTIVEBOOK",
                        "ActiveBook: set ref={} form=0x{:08X} editor={} name=\"{}\" ModelType={} hand={} Flags=\"{}\" Teaches=\"{}\" EditorID={} Incantation={}",
                        static_cast<const void*>(refr),
                        active_base_form_id_,
                        bookEditorLabel,
                        active_name_,
                        ModelTypeToString(modelType),
                        active_is_left_ ? "left" : "right",
                        bookFlags,
                        bookTeaches,
                        spellEditorLabel,
                        incantationFound ? "True" : "False");
                }
            } else {
                if (bookTeaches.empty()) {
                    log::Info("ACTIVEBOOK",
                        "ActiveBook: set ref={} form=0x{:08X} editor={} name=\"{}\" ModelType={} hand={} Flags=\"{}\"",
                        static_cast<const void*>(refr),
                        active_base_form_id_,
                        bookEditorLabel,
                        active_name_,
                        ModelTypeToString(modelType),
                        active_is_left_ ? "left" : "right",
                        bookFlags);
                } else {
                    log::Info("ACTIVEBOOK",
                        "ActiveBook: set ref={} form=0x{:08X} editor={} name=\"{}\" ModelType={} hand={} Flags=\"{}\" Teaches=\"{}\"",
                        static_cast<const void*>(refr),
                        active_base_form_id_,
                        bookEditorLabel,
                        active_name_,
                        ModelTypeToString(modelType),
                        active_is_left_ ? "left" : "right",
                        bookFlags,
                        bookTeaches);
                }
            }
        }
    }

    void ActiveBookDetector::ClearActive(bool notify)
    {
        active_refr_ = nullptr;
        active_base_form_id_ = 0;
        active_name_.clear();
        active_editor_id_.clear();
        active_is_left_ = false;
        active_info_.reset();

        log::Info("ACTIVEBOOK", "ActiveBook: cleared");

        if (notify && on_changed_) {
            on_changed_(nullptr);
        }
    }

    bool ActiveBookDetector::IsBookForm(const RE::TESForm* form)
    {
        if (!form) {
            return false;
        }
        return form->GetFormType() == RE::FormType::Book;
    }

}
