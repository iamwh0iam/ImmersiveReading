#include "PCH.h"

#include "BookOffsetController.h"

#include "Logging.h"

#include "RE/Offsets_VTABLE.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace immersive_reading
{
    namespace
    {
        std::atomic_bool g_cloneHookInstalled{ false };
        BookOffsetController* g_activeController = nullptr;
    }

    struct BookOffsetCloneHook
    {
        static RE::NiObject* thunk(RE::NiNode* a_this, RE::NiCloningProcess& a_cloning)
        {
            auto* result = func(a_this, a_cloning);

            if (result && g_activeController) {
                auto* clonedNode = result->AsNode();
                if (clonedNode && clonedNode->name.c_str()) {
                    if (_stricmp(clonedNode->name.c_str(), g_activeController->nodeName_.c_str()) == 0) {
                        const auto desired = g_activeController->GetDesiredHand();
                        if (desired != BookOffsetController::Hand::None) {
                            const auto& pose = g_activeController->ResolvePoseForHand(desired);
                            clonedNode->local.translate = pose.translate;
                            clonedNode->local.rotate = BookOffsetController::MakeRotationMatrix(
                                pose.yawDeg, pose.pitchDeg, pose.rollDeg);
                        }
                    }
                }
            }

            return result;
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };

    namespace
    {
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

        struct IniEntry
        {
            std::string section;
            std::string key;
            std::string value;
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

                const auto commentPos = value.find_first_of(";#");
                if (commentPos != std::string::npos) {
                    value = TrimCopy(value.substr(0, commentPos));
                }

                entries.push_back({ currentSection, ToLowerCopy(key), value });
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

        bool TryParseVec3(const std::string& value, RE::NiPoint3& out)
        {
            std::string s = TrimCopy(value);
            if (s.empty()) {
                return false;
            }
            for (char& ch : s) {
                if (ch == ',' || ch == ';' || ch == '|') {
                    ch = ' ';
                }
            }

            std::istringstream ss(s);
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            if (!(ss >> x)) {
                return false;
            }
            if (!(ss >> y)) {
                return false;
            }
            if (!(ss >> z)) {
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

        std::string PoseToIniVec3(const BookOffsetController::OffsetPose& pose, bool rotation)
        {
            std::ostringstream ss;
            ss << std::fixed << std::setprecision(2);
            if (rotation) {
                ss << pose.yawDeg << " | " << pose.pitchDeg << " | " << pose.rollDeg;
            } else {
                ss << pose.translate.x << " | " << pose.translate.y << " | " << pose.translate.z;
            }
            return ss.str();
        }

        std::string GetSectionName(ModelType type)
        {
            switch (type) {
            case ModelType::BookTall:
                return "booktall";
            case ModelType::Journal:
                return "journal";
            case ModelType::Note:
                return "note";
            case ModelType::BookStandard:
            default:
                return "bookstandard";
            }
        }
    }

    const char* BookOffsetController::HandToString(Hand hand)
    {
        switch (hand) {
        case Hand::Left:
            return "left";
        case Hand::Right:
            return "right";
        default:
            return "none";
        }
    }

    RE::NiMatrix3 BookOffsetController::MakeRotationMatrix(float yawDeg, float pitchDeg, float rollDeg)
    {
        const float degToRad = 3.1415926535f / 180.0f;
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

    void BookOffsetController::InitializeFromIni(const std::filesystem::path& iniPath)
    {
        iniPath_ = iniPath;
        nodeName_ = "BookOffset";
        for (std::size_t idx = 0; idx < kModelTypeCount; ++idx) {
            rightPoseBase_[idx] = kPoseDefault;
            leftPoseBase_[idx] = kPoseDefault;
            rightPoseEditable_[idx] = kPoseDefault;
            leftPoseEditable_[idx] = kPoseDefault;
        }

        if (!std::filesystem::exists(iniPath)) {
            log::Debug("OFFSET", "Config not found; using defaults: {}",
                log::RelativePathForLog(iniPath));
            return;
        }

        const auto entries = ReadIniKeyValues(iniPath);
        if (entries.empty()) {
            log::Warn("OFFSET", "Config empty/unreadable; using defaults: {}",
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

        if (auto v = getValue("proxy", "bookoffsetnodename")) {
            if (!v->empty()) {
                nodeName_ = *v;
            }
        }

        const auto loadTypeSection = [&](ModelType type, std::string_view sectionName) {
            if (auto v = getValue(sectionName, "handoffsetrighttranslate")) {
                (void)TryParseVec3(*v, rightPoseBase_[ToIndex(type)].translate);
            }
            if (auto v = getValue(sectionName, "handoffsetlefttranslate")) {
                (void)TryParseVec3(*v, leftPoseBase_[ToIndex(type)].translate);
            }
            if (auto v = getValue(sectionName, "handoffsetrightrotate")) {
                (void)TryParseRotation(*v,
                    rightPoseBase_[ToIndex(type)].yawDeg,
                    rightPoseBase_[ToIndex(type)].pitchDeg,
                    rightPoseBase_[ToIndex(type)].rollDeg);
            }
            if (auto v = getValue(sectionName, "handoffsetleftrotate")) {
                (void)TryParseRotation(*v,
                    leftPoseBase_[ToIndex(type)].yawDeg,
                    leftPoseBase_[ToIndex(type)].pitchDeg,
                    leftPoseBase_[ToIndex(type)].rollDeg);
            }
        };

        loadTypeSection(ModelType::BookStandard, "bookstandard");
        loadTypeSection(ModelType::BookTall, "booktall");
        loadTypeSection(ModelType::Journal, "journal");
        loadTypeSection(ModelType::Note, "note");

        rightPoseEditable_ = rightPoseBase_;
        leftPoseEditable_ = leftPoseBase_;

        log::Debug("OFFSET", "Config loaded node='{}'", nodeName_);
    }

    void BookOffsetController::InstallCloneHookOnce()
    {
        if (g_cloneHookInstalled.exchange(true)) {
            return;
        }

        g_activeController = this;
        REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_NiNode[0] };
        BookOffsetCloneHook::func = vtbl.write_vfunc(0x17, BookOffsetCloneHook::thunk);
        log::Debug("OFFSET", "[OFFSET] clone-hook installed");
    }

    void BookOffsetController::SetDesiredHand(bool left)
    {
        const Hand hand = left ? Hand::Left : Hand::Right;
        desiredHand_.store(static_cast<int>(hand));
    }

    void BookOffsetController::SetModelType(ModelType type)
    {
        modelType_.store(static_cast<int>(type));
    }

    void BookOffsetController::NotifyProxyActive(bool active)
    {
        active_.store(active);
        poseApplied_.store(false);
        pendingLogged_.store(false);
        if (active) {
            retriesRemaining_.store(12);
        } else {
            retriesRemaining_.store(0);
        }
    }

    std::optional<BookOffsetController::OffsetPose> BookOffsetController::GetCurrentEditablePose() const
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None) {
            return std::nullopt;
        }
        return ResolvePoseForHand(hand);
    }

    bool BookOffsetController::AdjustCurrentPoseTranslation(std::uint32_t axis, float delta)
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None || axis > 2) {
            return false;
        }

        auto& pose = ResolveEditablePoseForHand(hand);
        const auto original = pose;
        if (axis == 0) {
            pose.translate.x += delta;
        } else if (axis == 1) {
            pose.translate.y += delta;
        } else {
            pose.translate.z += delta;
        }

        if (ApplyCurrentPose()) {
            return true;
        }

        pose = original;
        return false;
    }

    bool BookOffsetController::AdjustCurrentPoseRotation(std::uint32_t axis, float delta)
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None || axis > 2) {
            return false;
        }

        auto& pose = ResolveEditablePoseForHand(hand);
        const auto original = pose;
        if (axis == 0) {
            pose.yawDeg += delta;
        } else if (axis == 1) {
            pose.pitchDeg += delta;
        } else {
            pose.rollDeg += delta;
        }

        if (ApplyCurrentPose()) {
            return true;
        }

        pose = original;
        return false;
    }

    bool BookOffsetController::ResetCurrentPoseToBase()
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None) {
            return false;
        }

        auto& editablePose = ResolveEditablePoseForHand(hand);
        const auto original = editablePose;
        editablePose = ResolveBasePoseForHand(hand);
        if (ApplyCurrentPose()) {
            return true;
        }

        editablePose = original;
        return false;
    }

    bool BookOffsetController::ResetCurrentPoseToZero()
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None) {
            return false;
        }

        auto& editablePose = ResolveEditablePoseForHand(hand);
        const auto original = editablePose;
        editablePose = OffsetPose{};
        if (ApplyCurrentPose()) {
            return true;
        }

        editablePose = original;
        return false;
    }

    bool BookOffsetController::SaveCurrentPoseAsBase()
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None || iniPath_.empty()) {
            return false;
        }

        const auto type = GetCurrentModelType();
        const auto sectionName = GetSectionName(type);
        const std::string translateKey = hand == Hand::Left ? "handoffsetlefttranslate" : "handoffsetrighttranslate";
        const std::string rotateKey = hand == Hand::Left ? "handoffsetleftrotate" : "handoffsetrightrotate";
        const auto currentPose = ResolveEditablePoseForHand(hand);

        std::vector<std::string> lines;
        {
            std::ifstream in(iniPath_);
            if (in.is_open()) {
                std::string line;
                while (std::getline(in, line)) {
                    lines.push_back(line);
                }
            }
        }

        bool inTargetSection = false;
        bool sectionFound = false;
        bool translateWritten = false;
        bool rotateWritten = false;
        std::size_t insertPos = lines.size();

        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto trimmed = TrimCopy(lines[i]);
            if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
                if (inTargetSection) {
                    insertPos = i;
                    break;
                }
                const auto currentSection = ToLowerCopy(trimmed.substr(1, trimmed.size() - 2));
                inTargetSection = currentSection == sectionName;
                sectionFound = sectionFound || inTargetSection;
                continue;
            }
            if (!inTargetSection) {
                continue;
            }

            const auto eqPos = trimmed.find('=');
            if (eqPos == std::string::npos) {
                continue;
            }

            const auto key = ToLowerCopy(TrimCopy(trimmed.substr(0, eqPos)));
            if (key == translateKey) {
                lines[i] = translateKey + "=" + PoseToIniVec3(currentPose, false);
                translateWritten = true;
            } else if (key == rotateKey) {
                lines[i] = rotateKey + "=" + PoseToIniVec3(currentPose, true);
                rotateWritten = true;
            }
        }

        if (!sectionFound) {
            if (!lines.empty() && !lines.back().empty()) {
                lines.push_back({});
            }
            lines.push_back("[" + sectionName + "]");
            lines.push_back(translateKey + "=" + PoseToIniVec3(currentPose, false));
            lines.push_back(rotateKey + "=" + PoseToIniVec3(currentPose, true));
        } else if (!translateWritten || !rotateWritten) {
            if (!translateWritten) {
                lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertPos++),
                    translateKey + "=" + PoseToIniVec3(currentPose, false));
            }
            if (!rotateWritten) {
                lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertPos),
                    rotateKey + "=" + PoseToIniVec3(currentPose, true));
            }
        }

        std::ofstream out(iniPath_, std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        for (std::size_t i = 0; i < lines.size(); ++i) {
            out << lines[i];
            if (i + 1 < lines.size()) {
                out << '\n';
            }
        }

        const auto idx = GetCurrentModelIndex();
        if (hand == Hand::Left) {
            leftPoseBase_[idx] = currentPose;
        } else {
            rightPoseBase_[idx] = currentPose;
        }
        return true;
    }

    bool BookOffsetController::ReloadCurrentModelFromIni()
    {
        const auto type = GetCurrentModelType();
        const auto idx = ToIndex(type);

        OffsetPose rightBase = kPoseDefault;
        OffsetPose leftBase = kPoseDefault;

        if (!iniPath_.empty() && std::filesystem::exists(iniPath_)) {
            const auto entries = ReadIniKeyValues(iniPath_);
            std::unordered_map<SectionKey, std::string, SectionKeyHash> kv;
            for (const auto& entry : entries) {
                kv[SectionKey{ entry.section, entry.key }] = entry.value;
            }

            const auto sectionName = GetSectionName(type);
            auto getValue = [&](const char* key) -> std::optional<std::string> {
                SectionKey lookup{ sectionName, ToLowerCopy(key) };
                const auto it = kv.find(lookup);
                if (it == kv.end()) {
                    return std::nullopt;
                }
                return it->second;
            };

            if (auto v = getValue("handoffsetrighttranslate")) {
                (void)TryParseVec3(*v, rightBase.translate);
            }
            if (auto v = getValue("handoffsetlefttranslate")) {
                (void)TryParseVec3(*v, leftBase.translate);
            }
            if (auto v = getValue("handoffsetrightrotate")) {
                (void)TryParseRotation(*v, rightBase.yawDeg, rightBase.pitchDeg, rightBase.rollDeg);
            }
            if (auto v = getValue("handoffsetleftrotate")) {
                (void)TryParseRotation(*v, leftBase.yawDeg, leftBase.pitchDeg, leftBase.rollDeg);
            }
        }

        rightPoseBase_[idx] = rightBase;
        leftPoseBase_[idx] = leftBase;
        rightPoseEditable_[idx] = rightBase;
        leftPoseEditable_[idx] = leftBase;
        return ApplyCurrentPose();
    }

    void BookOffsetController::TickApplyRetries()
    {
        if (!active_.load()) {
            return;
        }

        const auto desired = GetDesiredHand();
        if (desired == Hand::None) {
            return;
        }

        if (poseApplied_.load()) {
            return;
        }

        auto remaining = retriesRemaining_.load();
        if (remaining == 0) {
            return;
        }

        const bool applied = ApplyHandPose(desired);
        if (applied) {
            poseApplied_.store(true);
            log::Debug("OFFSET", "[OFFSET] pose applied hand={}", HandToString(desired));
            return;
        }

        if (remaining > 0) {
            retriesRemaining_.store(remaining - 1);
        }
        if (!pendingLogged_.exchange(true)) {
            log::Debug("OFFSET", "[OFFSET] pose pending hand={}", HandToString(desired));
        }
    }

    BookOffsetController::Hand BookOffsetController::GetDesiredHand() const
    {
        return static_cast<Hand>(desiredHand_.load());
    }

    std::size_t BookOffsetController::GetCurrentModelIndex() const
    {
        return ToIndex(GetCurrentModelType());
    }

    ModelType BookOffsetController::GetCurrentModelType() const
    {
        return static_cast<ModelType>(modelType_.load());
    }

    bool BookOffsetController::ApplyHandPose(Hand hand)
    {
        const auto& pose = ResolvePoseForHand(hand);
        if (hand != Hand::None) {
            return ApplyPoseToAll(pose);
        }
        return false;
    }

    bool BookOffsetController::ApplyCurrentPose()
    {
        const auto hand = GetDesiredHand();
        if (hand == Hand::None) {
            return false;
        }

        poseApplied_.store(false);
        pendingLogged_.store(false);
        const bool applied = ApplyHandPose(hand);
        if (applied) {
            poseApplied_.store(true);
        }
        return applied;
    }

    const BookOffsetController::OffsetPose& BookOffsetController::ResolvePoseForHand(Hand hand) const
    {
        const auto idx = GetCurrentModelIndex();
        if (hand == Hand::Left) {
            return leftPoseEditable_[idx];
        }
        if (hand == Hand::Right) {
            return rightPoseEditable_[idx];
        }
        return rightPoseEditable_[idx];
    }

    BookOffsetController::OffsetPose& BookOffsetController::ResolveEditablePoseForHand(Hand hand)
    {
        const auto idx = GetCurrentModelIndex();
        if (hand == Hand::Left) {
            return leftPoseEditable_[idx];
        }
        return rightPoseEditable_[idx];
    }

    const BookOffsetController::OffsetPose& BookOffsetController::ResolveBasePoseForHand(Hand hand) const
    {
        const auto idx = GetCurrentModelIndex();
        if (hand == Hand::Left) {
            return leftPoseBase_[idx];
        }
        return rightPoseBase_[idx];
    }

    bool BookOffsetController::ApplyPoseToAll(const OffsetPose& pose)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }

        std::vector<RE::NiAVObject*> nodes;
        const RE::BSFixedString nodeName{ nodeName_.c_str() };
        std::unordered_set<RE::NiAVObject*> unique;
        for (bool firstPerson : { true, false }) {
            if (auto* root = player->Get3D(firstPerson)) {
                if (auto* obj = root->GetObjectByName(nodeName)) {
                    if (unique.insert(obj).second) {
                        nodes.push_back(obj);
                    }
                }
            }
        }
        if (auto* obj = player->GetNodeByName(nodeName)) {
            if (unique.insert(obj).second) {
                nodes.push_back(obj);
            }
        }

        if (nodes.empty()) {
            return false;
        }

        for (auto* node : nodes) {
            ApplyPoseToNode(node, pose);
        }

        return true;
    }

    void BookOffsetController::ApplyPoseToNode(RE::NiAVObject* node, const OffsetPose& pose) const
    {
        if (!node) {
            return;
        }

        const float scale = node->local.scale;
        node->local.translate = pose.translate;
        node->local.rotate = MakeRotationMatrix(pose.yawDeg, pose.pitchDeg, pose.rollDeg);
        node->local.scale = scale;

        RE::NiUpdateData updateData{};
        updateData.time = 0.0f;
        updateData.flags = RE::NiUpdateData::Flag::kDirty;
        node->Update(updateData);
        if (auto* parent = node->parent) {
            parent->UpdateDownwardPass(updateData, 0);
            parent->UpdateWorldBound();
        } else {
            node->UpdateWorldBound();
        }
    }
}
