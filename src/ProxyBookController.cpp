#include "PCH.h"

#include "ProxyBookController.h"

#include "Logging.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace immersive_reading
{
    namespace
    {
        constexpr const char* kLeftHandNodeName = "NPC L Hand [LHnd]";
        constexpr const char* kRightHandNodeName = "NPC R Hand [RHnd]";
        constexpr const char* kPrimaryPageAnchorName = "Base Page1";
        RE::NiMatrix3 MakeRotationMatrix(float yawDeg, float pitchDeg, float rollDeg)
        {
            constexpr float kPi = 3.1415926535f;
            const float degToRad = kPi / 180.0f;
            const float yaw = yawDeg * degToRad;
            const float pitch = pitchDeg * degToRad;
            const float roll = rollDeg * degToRad;

            const float cy = std::cos(yaw);
            const float sy = std::sin(yaw);
            const float cp = std::cos(pitch);
            const float sp = std::sin(pitch);
            const float cr = std::cos(roll);
            const float sr = std::sin(roll);

            RE::NiMatrix3 m{};
            m.entry[0][0] = cy * cp;
            m.entry[0][1] = (cy * sp * sr) - (sy * cr);
            m.entry[0][2] = (cy * sp * cr) + (sy * sr);

            m.entry[1][0] = sy * cp;
            m.entry[1][1] = (sy * sp * sr) + (cy * cr);
            m.entry[1][2] = (sy * sp * cr) - (cy * sr);

            m.entry[2][0] = -sp;
            m.entry[2][1] = cp * sr;
            m.entry[2][2] = cp * cr;

            return m;
        }
        std::string TrimCopy(std::string_view text)
        {
            std::size_t start = 0;
            std::size_t end = text.size();
            while (start < end && std::isspace(static_cast<unsigned char>(text[start]))) {
                ++start;
            }
            while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
                --end;
            }
            return std::string(text.substr(start, end - start));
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

        std::string NormalizeModelPath(std::string_view path)
        {
            std::string normalized;
            normalized.reserve(path.size());
            for (char ch : path) {
                if (ch == '/') {
                    normalized.push_back('\\');
                } else {
                    normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                }
            }

            normalized = TrimCopy(normalized);
            if (normalized.rfind("meshes\\", 0) == 0) {
                normalized.erase(0, 7);
            }
            return normalized;
        }

        std::string GetFileNamePart(std::string_view path)
        {
            const auto pos = path.find_last_of("\\/");
            if (pos == std::string_view::npos) {
                return ToLowerCopy(path);
            }
            return ToLowerCopy(path.substr(pos + 1));
        }

        bool IsOwnedByPlugin(const RE::TESForm* form, std::string_view pluginName)
        {
            if (!form) {
                return false;
            }

            const auto* owner = form->GetDescriptionOwnerFile();
            if (!owner) {
                owner = form->GetFile(0);
            }
            if (!owner) {
                return false;
            }

            return ToLowerCopy(owner->GetFilename()) == ToLowerCopy(pluginName);
        }

        std::string ResolveWeaponEditorID(const RE::TESObjectWEAP* weapon)
        {
            if (!weapon) {
                return {};
            }

            if (const auto* direct = weapon->GetFormEditorID(); direct && direct[0] != '\0') {
                return std::string(direct);
            }

            return {};
        }

        std::string ResolveWeaponModelPath(const RE::TESObjectWEAP* weapon)
        {
            if (!weapon) {
                return {};
            }

            if (weapon->firstPersonModelObject) {
                if (auto* fpModel = weapon->firstPersonModelObject->As<RE::TESModel>()) {
                    if (const auto* modelPath = fpModel->GetModel(); modelPath && modelPath[0] != '\0') {
                        return std::string(modelPath);
                    }
                }
            }

            if (const auto* modelPath = weapon->GetModel(); modelPath && modelPath[0] != '\0') {
                return std::string(modelPath);
            }

            return {};
        }

        struct IniEntry
        {
            std::string section;
            std::string key;
            std::string value;
        };

        constexpr std::array<float, 10> kDefaultVrikFingerRange = {
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f
        };

        constexpr std::array<float, 10> kDefaultVrikOpenRange = {
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f,
            1.0f
        };

        std::vector<IniEntry> ReadIniKeyValues(const std::filesystem::path& path)
        {
            std::vector<IniEntry> entries;
            std::ifstream file(path);
            if (!file.is_open()) {
                return entries;
            }

            std::string line;
            std::string currentSection;
            bool firstLine = true;
            while (std::getline(file, line)) {
                if (firstLine) {
                    firstLine = false;
                    if (line.size() >= 3 &&
                        static_cast<unsigned char>(line[0]) == 0xEF &&
                        static_cast<unsigned char>(line[1]) == 0xBB &&
                        static_cast<unsigned char>(line[2]) == 0xBF) {
                        line.erase(0, 3);
                    }
                }

                auto trimmed = TrimCopy(line);
                if (trimmed.empty()) {
                    continue;
                }
                if (trimmed[0] == ';' || trimmed[0] == '#') {
                    continue;
                }
                if (trimmed[0] == '[' && trimmed.back() == ']') {
                    currentSection = ToLowerCopy(trimmed.substr(1, trimmed.size() - 2));
                    continue;
                }

                const auto eqPos = trimmed.find('=');
                if (eqPos == std::string::npos) {
                    continue;
                }

                std::string key = TrimCopy(trimmed.substr(0, eqPos));
                std::string value = TrimCopy(trimmed.substr(eqPos + 1));
                if (key.empty()) {
                    continue;
                }

                const auto loweredKey = ToLowerCopy(key);

                const auto commentPos = value.find_first_of(";#");
                if (commentPos != std::string::npos) {
                    value = TrimCopy(value.substr(0, commentPos));
                }

                entries.push_back({ currentSection, loweredKey, value });
            }

            return entries;
        }

        struct SectionKey
        {
            std::string section;
            std::string key;

            bool operator==(const SectionKey& other) const
            {
                return section == other.section && key == other.key;
            }
        };

        struct SectionKeyHash
        {
            std::size_t operator()(const SectionKey& value) const noexcept
            {
                return std::hash<std::string>{}(value.section) ^ (std::hash<std::string>{}(value.key) << 1);
            }
        };

        std::optional<std::uint32_t> TryParseHex(const std::string& value)
        {
            std::string s = TrimCopy(value);
            if (s.empty()) {
                return std::nullopt;
            }
            if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0) {
                s = s.substr(2);
            }
            char* end = nullptr;
            const auto parsed = std::strtoul(s.c_str(), &end, 16);
            if (end == s.c_str()) {
                return std::nullopt;
            }
            return static_cast<std::uint32_t>(parsed);
        }

        bool TryParseVec3(const std::string& value, RE::NiPoint3& out)
        {
            const auto parseFloatStrict = [](std::string_view text, float& outValue) -> bool {
                const auto trimmed = TrimCopy(text);
                if (trimmed.empty()) {
                    return false;
                }
                char* end = nullptr;
                outValue = std::strtof(trimmed.c_str(), &end);
                if (end == trimmed.c_str()) {
                    return false;
                }
                while (*end != '\0') {
                    if (!std::isspace(static_cast<unsigned char>(*end))) {
                        return false;
                    }
                    ++end;
                }
                return true;
            };

            const auto splitBy = [](std::string_view text, char delimiter, std::vector<std::string>& outParts) {
                std::size_t cursor = 0;
                while (cursor <= text.size()) {
                    const auto pos = text.find(delimiter, cursor);
                    if (pos == std::string_view::npos) {
                        outParts.emplace_back(text.substr(cursor));
                        break;
                    }
                    outParts.emplace_back(text.substr(cursor, pos - cursor));
                    cursor = pos + 1;
                }
            };

            const std::string s = TrimCopy(value);
            if (s.empty()) {
                return false;
            }

            const bool hasComma = s.find(',') != std::string::npos;
            const bool hasPipe = s.find('|') != std::string::npos;
            if (hasComma == hasPipe) {
                return false;
            }

            std::vector<std::string> parts;
            splitBy(s, hasComma ? ',' : '|', parts);
            if (parts.size() != 3) {
                return false;
            }

            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            if (!parseFloatStrict(parts[0], x) || !parseFloatStrict(parts[1], y) || !parseFloatStrict(parts[2], z)) {
                return false;
            }

            out = RE::NiPoint3{ x, y, z };
            return true;
        }

        bool TryParseRotation(const std::string& value, float& yaw, float& pitch, float& roll)
        {
            RE::NiPoint3 vec{};
            if (!TryParseVec3(value, vec)) {
                return false;
            }
            yaw = vec.x;
            pitch = vec.y;
            roll = vec.z;
            return true;
        }

        bool TryParseFingerRange(const std::string& value, std::array<float, 10>& out)
        {
            std::string s = TrimCopy(value);
            if (s.empty()) {
                return false;
            }

            const auto parseFloatStrict = [](std::string_view text, float& outValue) -> bool {
                const auto trimmed = TrimCopy(text);
                if (trimmed.empty()) {
                    return false;
                }
                char* end = nullptr;
                outValue = std::strtof(trimmed.c_str(), &end);
                if (end == trimmed.c_str()) {
                    return false;
                }
                while (*end != '\0') {
                    if (!std::isspace(static_cast<unsigned char>(*end))) {
                        return false;
                    }
                    ++end;
                }
                return true;
            };

            const auto splitBy = [](std::string_view text, char delimiter, std::vector<std::string>& outParts) {
                std::size_t cursor = 0;
                while (cursor <= text.size()) {
                    const auto pos = text.find(delimiter, cursor);
                    if (pos == std::string_view::npos) {
                        outParts.emplace_back(text.substr(cursor));
                        break;
                    }
                    outParts.emplace_back(text.substr(cursor, pos - cursor));
                    cursor = pos + 1;
                }
            };

            if (s.find('|') != std::string::npos) {
                std::array<float, 10> parsedOut{};
                std::vector<std::string> groups;
                splitBy(s, '|', groups);
                if (groups.size() != 5) {
                    return false;
                }

                for (std::size_t groupIndex = 0; groupIndex < groups.size(); ++groupIndex) {
                    const auto group = TrimCopy(groups[groupIndex]);
                    if (group.empty()) {
                        return false;
                    }

                    float first = 0.0f;
                    float second = 0.0f;
                    if (group.find(',') == std::string::npos) {
                        if (!parseFloatStrict(group, first)) {
                            return false;
                        }
                        second = first;
                    } else {
                        std::vector<std::string> pairParts;
                        splitBy(group, ',', pairParts);
                        if (pairParts.size() != 2) {
                            return false;
                        }
                        if (!parseFloatStrict(pairParts[0], first) || !parseFloatStrict(pairParts[1], second)) {
                            return false;
                        }
                    }
                    parsedOut[groupIndex * 2] = first;
                    parsedOut[groupIndex * 2 + 1] = second;
                }
                out = parsedOut;
                return true;
            }

            if (s.find(',') == std::string::npos) {
                return false;
            }

            std::vector<std::string> values;
            splitBy(s, ',', values);
            if (values.size() != out.size()) {
                return false;
            }

            for (std::size_t i = 0; i < out.size(); ++i) {
                if (!parseFloatStrict(values[i], out[i])) {
                    return false;
                }
            }
            return true;
        }

        bool IsNoteType(ModelType type)
        {
            return type == ModelType::Note;
        }

        RE::NiAVObject* FindInGraphByName(RE::NiAVObject* root, const RE::BSFixedString& name)
        {
            if (!root) {
                return nullptr;
            }

            std::vector<RE::NiAVObject*> stack;
            stack.push_back(root);
            while (!stack.empty()) {
                auto* current = stack.back();
                stack.pop_back();
                if (!current) {
                    continue;
                }
                if (current->name == name) {
                    return current;
                }
                if (auto* node = current->AsNode()) {
                    const auto& children = node->GetChildren();
                    for (auto& child : children) {
                        if (child) {
                            stack.push_back(child.get());
                        }
                    }
                }
            }
            return nullptr;
        }
    }

    void ProxyBookController::Initialize()
    {
        LoadConfig();
        proxyWeapon_ = ResolveProxyWeapon();
        available_ = proxyWeapon_ != nullptr;
        if (proxyWeapon_) {
            log::Debug("PROXY", "Proxy WNAM={} firstPersonModelObject={}",
                static_cast<const void*>(proxyWeapon_->firstPersonModelObject),
                proxyWeapon_->firstPersonModelObject ? proxyWeapon_->firstPersonModelObject->GetFormID() : 0);
        }
        CaptureOriginalFirstPersonModelPath();
        log::Debug("PROXY", "Proxy init weapon={} available={}",
            static_cast<const void*>(proxyWeapon_),
            available_);
    }

    void ProxyBookController::ReloadConfig()
    {
        LoadConfig();
    }

    void ProxyBookController::LoadConfig()
    {
        proxyPluginName_ = "ImmersiveReading.esp";
        proxyWeaponEditorID_.clear();
        proxyRootNodeName_ = "BookProxy";
        bookOffsetNodeName_ = "BookOffset";
        activationMode_ = ActivationMode::kOnTrigger;
        coverSwapEnabled_ = true;

        for (std::size_t i = 0; i < kModelTypeCount; ++i) {
            handOffsetRight_[i] = {};
            handOffsetLeft_[i] = {};
        }

        proxyModelPaths_[ToIndex(ModelType::BookStandard)] = "ImmersiveReading\\clutter\\books\\book01.nif";
        proxyModelPaths_[ToIndex(ModelType::BookTall)] = "ImmersiveReading\\clutter\\books\\book02.nif";
        proxyModelPaths_[ToIndex(ModelType::Journal)] = "ImmersiveReading\\clutter\\books\\journal01.nif";
        proxyModelPaths_[ToIndex(ModelType::Note)] = "ImmersiveReading\\clutter\\books\\note01.nif";

        for (std::size_t i = 0; i < kModelTypeCount; ++i) {
            vrikFingerCloseRangeRight_[i] = kDefaultVrikFingerRange;
            vrikFingerCloseRangeLeft_[i] = kDefaultVrikFingerRange;
            vrikFingerOpenRangeRight_[i] = kDefaultVrikOpenRange;
            vrikFingerOpenRangeLeft_[i] = kDefaultVrikOpenRange;
        }

        const auto iniPath = std::filesystem::path("Data") / "SKSE" / "Plugins" / "ImmersiveReading.ini";
        if (!std::filesystem::exists(iniPath)) {
            log::Debug("PROXY", "Config not found; using defaults: {}",
                log::RelativePathForLog(iniPath));
            return;
        }

        const auto entries = ReadIniKeyValues(iniPath);
        if (entries.empty()) {
            log::Warn("PROXY", "Config empty/unreadable; using defaults: {}",
                log::RelativePathForLog(iniPath));
            return;
        }

        std::unordered_map<SectionKey, std::string, SectionKeyHash> kv;
        for (const auto& entry : entries) {
            kv[SectionKey{ entry.section, entry.key }] = entry.value;
        }

        auto getValue = [&](std::string_view section, const char* key) -> std::optional<std::string> {
            SectionKey lookup{ ToLowerCopy(section), ToLowerCopy(key) };
            const auto it = kv.find(lookup);
            if (it == kv.end()) {
                return std::nullopt;
            }
            return it->second;
        };

        auto getProxyValue = [&](const char* key) -> std::optional<std::string> {
            return getValue("proxy", key);
        };

        auto getReadingValue = [&](const char* key) -> std::optional<std::string> {
            return getValue("reading", key);
        };

        if (auto v = getProxyValue("proxypluginname")) {
            if (!v->empty()) {
                proxyPluginName_ = *v;
            }
        }
        if (auto v = getProxyValue("proxyweaponeditorid")) {
            const auto normalized = TrimCopy(*v);
            if (!normalized.empty()) {
                proxyWeaponEditorID_ = normalized;
            }
        }
        if (auto v = getProxyValue("proxyrootnodename")) {
            if (!v->empty()) {
                proxyRootNodeName_ = *v;
            }
        }
        if (auto v = getProxyValue("bookoffsetnodename")) {
            if (!v->empty()) {
                bookOffsetNodeName_ = *v;
            }
        }
        if (auto v = getReadingValue("readingmode"); !v) {
            v = getProxyValue("readingmode");
            if (v && !v->empty()) {
                const auto mode = ToLowerCopy(*v);
                if (mode == "trigger") {
                    activationMode_ = ActivationMode::kOnTrigger;
                } else {
                    activationMode_ = ActivationMode::kOnGrip;
                }
            }
        } else if (!v->empty()) {
            const auto mode = ToLowerCopy(*v);
            if (mode == "trigger") {
                activationMode_ = ActivationMode::kOnTrigger;
            } else {
                activationMode_ = ActivationMode::kOnGrip;
            }
        }
        if (auto v = getProxyValue("coverswapenable")) {
            if (!v->empty()) {
                const auto mode = ToLowerCopy(*v);
                coverSwapEnabled_ = (mode == "1" || mode == "true" || mode == "yes");
            }
        }

        const auto loadTypeSection = [&](ModelType type, std::string_view sectionName) {
            if (auto v = getValue(sectionName, "handoffsetrighttranslate")) {
                (void)TryParseVec3(*v, handOffsetRight_[ToIndex(type)].translate);
            }
            if (auto v = getValue(sectionName, "handoffsetlefttranslate")) {
                (void)TryParseVec3(*v, handOffsetLeft_[ToIndex(type)].translate);
            }
            if (auto v = getValue(sectionName, "handoffsetrightrotate")) {
                (void)TryParseRotation(*v,
                    handOffsetRight_[ToIndex(type)].yawDeg,
                    handOffsetRight_[ToIndex(type)].pitchDeg,
                    handOffsetRight_[ToIndex(type)].rollDeg);
            }
            if (auto v = getValue(sectionName, "handoffsetleftrotate")) {
                (void)TryParseRotation(*v,
                    handOffsetLeft_[ToIndex(type)].yawDeg,
                    handOffsetLeft_[ToIndex(type)].pitchDeg,
                    handOffsetLeft_[ToIndex(type)].rollDeg);
            }
            if (auto v = getValue(sectionName, "proxyfilepath")) {
                if (!v->empty()) {
                    proxyModelPaths_[ToIndex(type)] = *v;
                }
            }
            if (auto v = getValue(sectionName, "vriksetrightfingercloserange")) {
                std::array<float, 10> parsed{};
                if (TryParseFingerRange(*v, parsed)) {
                    vrikFingerCloseRangeRight_[ToIndex(type)] = parsed;
                } else {
                    log::Warn("PROXY", "Invalid vriksetrightfingercloserange for [{}]", sectionName);
                }
            }
            if (auto v = getValue(sectionName, "vriksetleftfingercloserange")) {
                std::array<float, 10> parsed{};
                if (TryParseFingerRange(*v, parsed)) {
                    vrikFingerCloseRangeLeft_[ToIndex(type)] = parsed;
                } else {
                    log::Warn("PROXY", "Invalid vriksetleftfingercloserange for [{}]", sectionName);
                }
            }
            if (auto v = getValue(sectionName, "vriksetrightfingeropenrange")) {
                std::array<float, 10> parsed{};
                if (TryParseFingerRange(*v, parsed)) {
                    vrikFingerOpenRangeRight_[ToIndex(type)] = parsed;
                } else {
                    log::Warn("PROXY", "Invalid vriksetrightfingeropenrange for [{}]", sectionName);
                }
            }
            if (auto v = getValue(sectionName, "vriksetleftfingeropenrange")) {
                std::array<float, 10> parsed{};
                if (TryParseFingerRange(*v, parsed)) {
                    vrikFingerOpenRangeLeft_[ToIndex(type)] = parsed;
                } else {
                    log::Warn("PROXY", "Invalid vriksetleftfingeropenrange for [{}]", sectionName);
                }
            }
        };

        loadTypeSection(ModelType::BookStandard, "bookstandard");
        loadTypeSection(ModelType::BookTall, "booktall");
        loadTypeSection(ModelType::Journal, "journal");
        loadTypeSection(ModelType::Note, "note");

        log::Debug("PROXY",
            "Config loaded plugin='{}' weaponEditorID='{}' attachAnchor='{}' offset='{}' rootLegacy='{}'",
            proxyPluginName_,
            proxyWeaponEditorID_.empty() ? std::string_view("<auto>") : std::string_view(proxyWeaponEditorID_),
            kPrimaryPageAnchorName,
            bookOffsetNodeName_,
            proxyRootNodeName_);
        if (!configSummaryLogged_) {
            log::Info("PROXY",
                "Proxy models standard='{}' tall='{}' journal='{}' note='{}'",
                proxyModelPaths_[ToIndex(ModelType::BookStandard)],
                proxyModelPaths_[ToIndex(ModelType::BookTall)],
                proxyModelPaths_[ToIndex(ModelType::Journal)],
                proxyModelPaths_[ToIndex(ModelType::Note)]);
            const char* activationLabel = activationMode_ == ActivationMode::kOnTrigger ? "trigger" : "grip";
            log::Info("PROXY", "Proxy activate on={} coverSwap={}", activationLabel, coverSwapEnabled_ ? "on" : "off");
            configSummaryLogged_ = true;
        }
    }

    bool ProxyBookController::EnsureEquipped(bool leftHand)
    {
        if (!available_) {
            return false;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !proxyWeapon_) {
            return false;
        }

        auto* equipManager = RE::ActorEquipManager::GetSingleton();
        if (!equipManager) {
            return false;
        }

        auto resolveSlot = [](bool left) -> RE::BGSEquipSlot* {
            constexpr RE::FormID kRightHandSlot = 0x00013F42;
            constexpr RE::FormID kLeftHandSlot = 0x00013F43;
            const auto slotId = left ? kLeftHandSlot : kRightHandSlot;
            if (auto* slot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(slotId)) {
                return slot;
            }
            return nullptr;
        };

        const bool equippedLeft = player->GetEquippedObject(true) == proxyWeapon_;
        const bool equippedRight = player->GetEquippedObject(false) == proxyWeapon_;
        const bool wrongHand = leftHand ? equippedRight : equippedLeft;
        const bool already = leftHand ? equippedLeft : equippedRight;
        SKSE::GetTaskInterface()->AddUITask([
            this,
            player,
            equipManager,
            weapon = proxyWeapon_,
            leftHand,
            already,
            wrongHand]() {
            auto resolveSlot = [](bool left) -> RE::BGSEquipSlot* {
                constexpr RE::FormID kRightHandSlot = 0x00013F42;
                constexpr RE::FormID kLeftHandSlot = 0x00013F43;
                const auto slotId = left ? kLeftHandSlot : kRightHandSlot;
                if (auto* slot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(slotId)) {
                    return slot;
                }
                return nullptr;
            };

            if (!player || !equipManager || !weapon) {
                return;
            }

            if (!EnsureInventoryItem(player, weapon)) {
                log::Warn("PROXY", "Proxy inventory inject failed; equip aborted hand={}",
                    leftHand ? "left" : "right");
                return;
            }

            if (wrongHand) {
                equipManager->UnequipObject(player, weapon, nullptr, 1, resolveSlot(!leftHand),
                    true, false, true, true);
                log::Debug("PROXY", "Proxy equipped in wrong hand; re-equipping hand={}",
                    leftHand ? "left" : "right");
            }

            if (!already) {
                auto* slot = resolveSlot(leftHand);
                if (!slot) {
                    slot = weapon->GetEquipSlot();
                }
                equipManager->EquipObject(player, weapon, nullptr, 1, slot, true, false, true, true);
                log::Info("PROXY", "Proxy equip requested hand={}",
                    leftHand ? "left" : "right");
            }
        });

        equipped_ = true;
        proxyRefr_ = player;
        return true;
    }

    void ProxyBookController::Unequip()
    {
        ClearHandAttachment();
        RestoreOriginalFirstPersonModelPath();
        if (!equipped_) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* equipManager = RE::ActorEquipManager::GetSingleton();
        SKSE::GetTaskInterface()->AddUITask([
            this,
            player,
            equipManager,
            weapon = proxyWeapon_]() {
            if (!player || !equipManager || !weapon) {
                return;
            }

            auto* leftSlot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x00013F43);
            auto* rightSlot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x00013F42);
            if (!leftSlot && !rightSlot) {
                leftSlot = weapon->GetEquipSlot();
            }
            if (leftSlot) {
                equipManager->UnequipObject(player, weapon, nullptr, 1, leftSlot, true, false, true, true);
            }
            if (rightSlot) {
                equipManager->UnequipObject(player, weapon, nullptr, 1, rightSlot, true, false, true, true);
            }
            RemoveInventoryItemIfOwned(player, weapon);
            log::Info("PROXY", "Proxy unequip requested");
        });
        equipped_ = false;
        proxyRefr_ = nullptr;
    }

    void ProxyBookController::ForceUnequipForLoad()
    {
        ClearHandAttachment();
        RestoreOriginalFirstPersonModelPath();

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* equipManager = RE::ActorEquipManager::GetSingleton();
        auto* weapon = proxyWeapon_;

        if (player && weapon) {
            if (equipManager) {
                auto* leftSlot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x00013F43);
                auto* rightSlot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x00013F42);
                if (!leftSlot && !rightSlot) {
                    leftSlot = weapon->GetEquipSlot();
                }
                if (leftSlot) {
                    equipManager->UnequipObject(player, weapon, nullptr, 1, leftSlot, true, false, true, true);
                }
                if (rightSlot) {
                    equipManager->UnequipObject(player, weapon, nullptr, 1, rightSlot, true, false, true, true);
                }
            }
            RemoveInventoryItemIfPresent(player, weapon);
            log::Debug("PROXY", "Proxy force-unequip for game load");
        } else {
            log::Debug("PROXY", "Proxy force-unequip skipped: player/weapon missing");
        }

        equipped_ = false;
        proxyRefr_ = nullptr;
        handAttachActive_ = false;
        attach3p_ = {};
        attach1p_ = {};
    }

    bool ProxyBookController::IsProxyEquippedInHand(bool leftHand) const
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !proxyWeapon_) {
            return false;
        }
        return player->GetEquippedObject(leftHand) == proxyWeapon_;
    }

    bool ProxyBookController::AdoptEquippedProxyForLoad(bool leftHand)
    {
        if (!available_ || !proxyWeapon_) {
            return false;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }

        if (!IsProxyEquippedInHand(leftHand)) {
            log::Warn("PROXY", "Adopt post-load failed: proxy not equipped in {} hand",
                leftHand ? "left" : "right");
            return false;
        }

        equipped_ = true;
        proxyRefr_ = player;
        inventoryInjected_ = false;
        handAttachActive_ = false;
        attach3p_ = {};
        attach1p_ = {};
        log::Info("PROXY", "Proxy adopted from loaded save hand={}",
            leftHand ? "left" : "right");
        return true;
    }

    bool ProxyBookController::EnsureInventoryItem(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon)
    {
        if (!player || !weapon) {
            return false;
        }

        if (inventoryInjected_) {
            return true;
        }

        const auto countBefore = player->GetItemCount(weapon);
        if (countBefore > 0) {
            log::Info("PROXY", "Proxy item already present before inject; reusing existing inventory formID=0x{:08X} count={}",
                weapon->GetFormID(), countBefore);
            return true;
        }

        player->AddObjectToContainer(weapon, nullptr, 1, nullptr);

        const auto countAfter = player->GetItemCount(weapon);
        if (countAfter <= countBefore) {
            log::Warn("PROXY", "Proxy item inject failed formID=0x{:08X} countBefore={} countAfter={}",
                weapon->GetFormID(), countBefore, countAfter);
            return false;
        }

        inventoryInjected_ = true;
        log::Info("PROXY", "Proxy item injected silently formID=0x{:08X} countAfter={}",
            weapon->GetFormID(), countAfter);
        return true;
    }

    void ProxyBookController::RemoveInventoryItemIfOwned(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon)
    {
        if (!player || !weapon) {
            return;
        }

        if (!inventoryInjected_) {
            return;
        }

        const auto countBefore = player->GetItemCount(weapon);
        if (countBefore <= 0) {
            inventoryInjected_ = false;
            log::Warn("PROXY", "Injected proxy item missing before remove formID=0x{:08X}", weapon->GetFormID());
            return;
        }

        player->RemoveItem(weapon, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);

        const auto countAfter = player->GetItemCount(weapon);
        inventoryInjected_ = false;
        log::Info("PROXY", "Proxy item removed silently formID=0x{:08X} countBefore={} countAfter={}",
            weapon->GetFormID(), countBefore, countAfter);
    }

    void ProxyBookController::RemoveInventoryItemIfPresent(RE::PlayerCharacter* player, RE::TESObjectWEAP* weapon)
    {
        if (!player || !weapon) {
            return;
        }

        const auto countBefore = player->GetItemCount(weapon);
        if (countBefore <= 0) {
            inventoryInjected_ = false;
            return;
        }

        player->RemoveItem(weapon, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);

        const auto countAfter = player->GetItemCount(weapon);
        inventoryInjected_ = false;
        log::Info("PROXY", "Proxy item removed (load cleanup) formID=0x{:08X} countBefore={} countAfter={}",
            weapon->GetFormID(), countBefore, countAfter);
    }

    void ProxyBookController::SetVisible(bool visible)
    {
        if (!equipped_ || !proxyWeapon_) {
            return;
        }

        if (!visible) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                player->NotifyAnimationGraph(RE::BSFixedString("Unequip"));
            }
        }
    }

    ProxyBookController::HandAttachResult ProxyBookController::UpdateHandAttachment(bool needsAttach, bool leftHand)
    {
        if (!equipped_) {
            ClearHandAttachment();
            return HandAttachResult::kFailed;
        }

        if (!needsAttach) {
            ClearHandAttachment();
            return HandAttachResult::kFailed;
        }

        if (handAttachActive_) {
            return HandAttachResult::kAttached;
        }

        return ApplyHandAttachment(leftHand);
    }

    RE::TESObjectREFR* ProxyBookController::GetProxyRefr() const
    {
        return proxyRefr_;
    }

    bool ProxyBookController::IsAvailable() const
    {
        return available_;
    }

    bool ProxyBookController::IsHandAttachActive() const
    {
        return handAttachActive_;
    }

    bool ProxyBookController::SetProxyModelPath(std::string_view path)
    {
        if (!proxyWeapon_) {
            return false;
        }
        if (path.empty()) {
            return false;
        }

        const auto normalized = TrimCopy(path);
        if (normalized.empty()) {
            return false;
        }

        currentModelPath_ = normalized;
        bool applied = false;
        if (proxyWeapon_->firstPersonModelObject) {
            if (auto* fpModel = proxyWeapon_->firstPersonModelObject->As<RE::TESModel>()) {
                fpModel->SetModel(normalized.c_str());
                applied = true;
            }
        }

        if (applied) {
            log::Debug("PROXY", "Model swap applied path='{}'", log::RelativePathForLog(path));
            return true;
        }

        log::Warn("PROXY", "Model swap failed: TESModel missing for proxy weapon");
        return false;
    }

    void ProxyBookController::CaptureOriginalFirstPersonModelPath()
    {
        if (originalFirstPersonModelCaptured_) {
            return;
        }
        if (!proxyWeapon_ || !proxyWeapon_->firstPersonModelObject) {
            return;
        }
        if (auto* model = proxyWeapon_->firstPersonModelObject->As<RE::TESModel>()) {
            if (const auto* path = model->GetModel(); path && path[0] != '\0') {
                originalFirstPersonModelPath_ = path;
                originalFirstPersonModelCaptured_ = true;
                log::Debug("PROXY", "Original proxy FP model captured '{}'", originalFirstPersonModelPath_);
            }
        }
    }

    void ProxyBookController::RestoreOriginalFirstPersonModelPath()
    {
        if (!originalFirstPersonModelCaptured_) {
            return;
        }
        if (originalFirstPersonModelPath_.empty()) {
            return;
        }
        if (proxyWeapon_ && proxyWeapon_->firstPersonModelObject) {
            if (auto* model = proxyWeapon_->firstPersonModelObject->As<RE::TESModel>()) {
                model->SetModel(originalFirstPersonModelPath_.c_str());
                log::Debug("PROXY", "Model swap restore FP '{}'", originalFirstPersonModelPath_);
            }
        }
    }

    ProxyBookController::HandAttachResult ProxyBookController::ApplyHandAttachment(bool leftHand)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return HandAttachResult::kFailed;
        }
        auto* root1p = player->Get3D(true);
        auto* root3p = player->Get3D(false);

        bool anyAttached = false;
        bool anyFailed = false;
        if (root3p) {
            const auto result = AttachToRoot(root3p, leftHand, attach3p_, "3p");
            anyAttached = anyAttached || result == HandAttachResult::kAttached;
            anyFailed = anyFailed || result == HandAttachResult::kFailed;
        }
        if (root1p && root1p != root3p) {
            const auto result = AttachToRoot(root1p, leftHand, attach1p_, "1p");
            anyAttached = anyAttached || result == HandAttachResult::kAttached;
            anyFailed = anyFailed || result == HandAttachResult::kFailed;
        }
        if (anyAttached) {
            handAttachActive_ = true;
            const auto& pose = (leftHand ? handOffsetLeft_ : handOffsetRight_)[ToIndex(activeModelType_)];
            const bool has1p = attach1p_.active;
            const bool has3p = attach3p_.active;
            log::Info("PROXY", "Hand attach applied hand={} ({}{}{}) T=({}, {}, {}) R=({}, {}, {})",
                leftHand ? "left" : "right",
                has3p ? "3p" : "",
                (has3p && has1p) ? "+" : "",
                has1p ? "1p" : "",
                pose.translate.x, pose.translate.y, pose.translate.z,
                pose.yawDeg, pose.pitchDeg, pose.rollDeg);
            return HandAttachResult::kAttached;
        }
        if (anyFailed) {
            return HandAttachResult::kFailed;
        }
        return HandAttachResult::kWaitingForAnchor;
    }

    ProxyBookController::HandAttachResult ProxyBookController::AttachToRoot(RE::NiAVObject* root, bool leftHand,
        AttachState& state, std::string_view label)
    {
        if (!root) {
            return HandAttachResult::kWaitingForAnchor;
        }

        RE::NiPointer<RE::NiNode> handNode{};
        if (!ResolveHandNode(root, leftHand, handNode) || !handNode) {
            return HandAttachResult::kWaitingForAnchor;
        }

        auto* anchor = FindPageAnchorNode(root);
        if (!anchor) {
            return HandAttachResult::kWaitingForAnchor;
        }
        const auto* anchorName = anchor->name.empty() ? "<unnamed>" : anchor->name.c_str();
        log::Debug("PROXY", "Hand attach anchor ready '{}' [{}]", anchorName, label);

        auto* parent = FindParentNode(anchor);
        if (!parent) {
            log::Warn("PROXY", "Hand attach failed: anchor parent missing anchor='{}' [{}]",
                anchor->name.empty() ? "<unnamed>" : anchor->name.c_str(),
                label);
            return HandAttachResult::kFailed;
        }

        CaptureOriginalParent(parent, state);
        if (!ReparentToHand(parent, handNode.get())) {
            state = {};
            log::Warn("PROXY", "Hand attach failed: reparent failed [{}]", label);
            return HandAttachResult::kFailed;
        }

        auto* offsetTarget = FindInGraphByName(parent, RE::BSFixedString(bookOffsetNodeName_));
        if (!offsetTarget) {
            log::Warn("PROXY", "Hand attach degraded: offset node '{}' not found [{}]",
                bookOffsetNodeName_,
                label);
            return HandAttachResult::kFailed;
        }

        ApplyHandOffset(offsetTarget, leftHand);

        state.proxyNode = RE::NiPointer<RE::NiAVObject>(parent);
        state.handNode = handNode;
        state.active = true;
        return HandAttachResult::kAttached;
    }

    void ProxyBookController::ClearHandAttachment()
    {
        if (!handAttachActive_) {
            return;
        }

        auto clearState = [](AttachState& state) {
            if (state.proxyNode && state.originalParent) {
                if (auto* currentParent = state.proxyNode->parent ?
                        state.proxyNode->parent->AsNode() : nullptr) {
                    if (currentParent != state.originalParent.get()) {
                        currentParent->DetachChild(state.proxyNode.get());
                    }
                }
                state.originalParent->AttachChild(state.proxyNode.get());
            }
            state = {};
        };

        clearState(attach3p_);
        clearState(attach1p_);
        handAttachActive_ = false;
        log::Debug("PROXY", "Hand attachment cleared");
    }

    bool ProxyBookController::ResolveHandNode(RE::NiAVObject* root, bool leftHand,
        RE::NiPointer<RE::NiNode>& outHand)
    {
        if (!root) {
            return false;
        }
        const auto* name = leftHand ? kLeftHandNodeName : kRightHandNodeName;
        auto resolveNode = [&](RE::NiAVObject* obj) -> bool {
            if (auto* handNode = obj ? obj->AsNode() : nullptr) {
                outHand = RE::NiPointer<RE::NiNode>(handNode);
                return true;
            }
            return false;
        };

        if (auto* handObj = root->GetObjectByName(RE::BSFixedString(name))) {
            if (resolveNode(handObj)) {
                return true;
            }
        }

        if (auto* handObj = FindInGraphByName(root, RE::BSFixedString(name))) {
            if (resolveNode(handObj)) {
                log::Debug("PROXY", "Hand node resolved via graph search name='{}'", name);
                return true;
            }
        }

        log::Debug("PROXY", "Hand node not ready name='{}'", name);
        return false;
    }

    RE::NiAVObject* ProxyBookController::FindPageAnchorNode(RE::NiAVObject* root) const
    {
        if (!root) {
            return nullptr;
        }

        if (auto* obj = root->GetObjectByName(RE::BSFixedString(kPrimaryPageAnchorName))) {
            return obj;
        }
        if (auto* obj = FindInGraphByName(root, RE::BSFixedString(kPrimaryPageAnchorName))) {
            return obj;
        }

        return nullptr;
    }

    RE::NiNode* ProxyBookController::FindParentNode(RE::NiAVObject* obj) const
    {
        if (!obj) {
            return nullptr;
        }
        if (auto* parent = obj->parent) {
            return parent->AsNode();
        }
        return nullptr;
    }

    void ProxyBookController::CaptureOriginalParent(RE::NiAVObject* obj, AttachState& state)
    {
        state.proxyNode.reset();
        state.originalParent.reset();

        if (!obj) {
            return;
        }

        auto* parent = obj->parent ? obj->parent->AsNode() : nullptr;
        if (!parent) {
            return;
        }

        state.originalParent = RE::NiPointer<RE::NiNode>(parent);
    }

    bool ProxyBookController::ReparentToHand(RE::NiAVObject* obj, RE::NiNode* hand)
    {
        if (!obj || !hand) {
            return false;
        }

        if (auto* parent = obj->parent) {
            if (auto* parentNode = parent->AsNode()) {
                parentNode->DetachChild(obj);
            }
        }

        hand->AttachChild(obj);
        return true;
    }

    void ProxyBookController::ApplyHandOffset(RE::NiAVObject* obj, bool leftHand) const
    {
        if (!obj) {
            return;
        }

        const auto& pose = leftHand
            ? handOffsetLeft_[ToIndex(activeModelType_)]
            : handOffsetRight_[ToIndex(activeModelType_)];
        obj->local.translate = pose.translate;
        obj->local.rotate = MakeRotationMatrix(pose.yawDeg, pose.pitchDeg, pose.rollDeg);

        RE::NiUpdateData update{};
        update.time = 0.0f;
        update.flags = RE::NiUpdateData::Flag::kDirty;
        obj->Update(update);
        if (auto* parent = obj->parent) {
            parent->UpdateDownwardPass(update, 0);
            parent->UpdateWorldBound();
        } else {
            obj->UpdateWorldBound();
        }


    }

    RE::TESObjectWEAP* ProxyBookController::ResolveProxyWeapon()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            log::Warn("PROXY", "TESDataHandler missing; proxy weapon unavailable");
            return nullptr;
        }

        RE::TESObjectWEAP* singleCandidate = nullptr;
        const auto desiredEditorID = ToLowerCopy(proxyWeaponEditorID_);
        const auto desiredModelPath = NormalizeModelPath(proxyModelPaths_[ToIndex(ModelType::BookStandard)]);
        const auto desiredModelName = GetFileNamePart(desiredModelPath);

        for (auto* weapon : dh->GetFormArray<RE::TESObjectWEAP>()) {
            if (!weapon || !IsOwnedByPlugin(weapon, proxyPluginName_)) {
                continue;
            }

            if (!desiredEditorID.empty()) {
                const auto editorID = ToLowerCopy(ResolveWeaponEditorID(weapon));
                if (!editorID.empty() && editorID == desiredEditorID) {
                    log::Debug("PROXY", "Proxy weapon resolved by editorID='{}' formID=0x{:08X}", proxyWeaponEditorID_, weapon->GetFormID());
                    return weapon;
                }
            }

            const auto modelPath = NormalizeModelPath(ResolveWeaponModelPath(weapon));
            if (!modelPath.empty()) {
                if (modelPath == desiredModelPath) {
                    log::Debug("PROXY", "Proxy weapon resolved by model='{}' formID=0x{:08X}", modelPath, weapon->GetFormID());
                    return weapon;
                }

                if (!desiredModelName.empty() && GetFileNamePart(modelPath) == desiredModelName) {
                    log::Info("PROXY", "Proxy weapon resolved by model name='{}' formID=0x{:08X}", desiredModelName, weapon->GetFormID());
                    return weapon;
                }
            }

            if (!singleCandidate) {
                singleCandidate = weapon;
            } else {
                singleCandidate = reinterpret_cast<RE::TESObjectWEAP*>(static_cast<std::uintptr_t>(-1));
            }
        }

        if (singleCandidate && singleCandidate != reinterpret_cast<RE::TESObjectWEAP*>(static_cast<std::uintptr_t>(-1))) {
            log::Debug("PROXY", "Proxy weapon resolved as the only weapon in plugin formID=0x{:08X}", singleCandidate->GetFormID());
            return singleCandidate;
        }

        log::Warn("PROXY", "Proxy weapon not found in plugin='{}' editorID='{}' model='{}'",
            proxyPluginName_,
            proxyWeaponEditorID_.empty() ? std::string_view("<auto>") : std::string_view(proxyWeaponEditorID_),
            desiredModelPath.empty() ? std::string_view("<none>") : std::string_view(desiredModelPath));
        return nullptr;
    }

    bool ProxyBookController::IsNoteModelActive() const
    {
        return IsNoteType(activeModelType_);
    }

    ProxyBookController::ActivationMode ProxyBookController::GetActivationMode() const
    {
        return activationMode_;
    }

    bool ProxyBookController::IsCoverSwapEnabled() const
    {
        return coverSwapEnabled_;
    }

    const std::array<float, 10>& ProxyBookController::GetVrikFingerRange(ModelType type, bool leftHand, bool openRange) const
    {
        const auto idx = ToIndex(type);
        if (idx >= kModelTypeCount) {
            if (openRange) {
                return leftHand ? vrikFingerOpenRangeLeft_[0] : vrikFingerOpenRangeRight_[0];
            }
            return leftHand ? vrikFingerCloseRangeLeft_[0] : vrikFingerCloseRangeRight_[0];
        }
        if (openRange) {
            return leftHand ? vrikFingerOpenRangeLeft_[idx] : vrikFingerOpenRangeRight_[idx];
        }
        return leftHand ? vrikFingerCloseRangeLeft_[idx] : vrikFingerCloseRangeRight_[idx];
    }

    bool ProxyBookController::SetModelType(ModelType type)
    {
        const auto idx = ToIndex(type);
        if (idx >= proxyModelPaths_.size()) {
            return false;
        }

        const auto& path = proxyModelPaths_[idx];
        if (path.empty()) {
            log::Warn("PROXY", "Proxy model path missing for type {}", ModelTypeToString(type));
            return false;
        }

        activeModelType_ = type;
        return SetProxyModelPath(path);
    }

}
