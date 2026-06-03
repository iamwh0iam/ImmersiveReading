#include "PCH.h"

#include "PageGenConfig.h"
#include "SwipeDetector.h"

#include "Logging.h"

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <array>
#include <sstream>
#include <utility>
#include <vector>

namespace
{
    using PageGenSettings = immersive_reading::PageGenSettings;

    std::wstring Utf8ToWide(std::string_view utf8)
    {
        if (utf8.empty()) {
            return {};
        }

        const int len = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
            static_cast<int>(utf8.size()), nullptr, 0);
        if (len <= 0) {
            return {};
        }

        std::wstring result(static_cast<std::size_t>(len), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
            static_cast<int>(utf8.size()), result.data(), len);
        return result;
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

    struct IniEntry
    {
        std::string section;
        std::string key;
        std::string value;
    };

    std::vector<IniEntry> ReadIniEntries(const std::filesystem::path& path)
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

    std::optional<float> TryParseFloat(const std::string& value)
    {
        char* end = nullptr;
        const float result = std::strtof(value.c_str(), &end);
        if (end == value.c_str()) {
            return std::nullopt;
        }
        return result;
    }

    std::optional<std::array<float, 4>> TryParseRgba(const std::string& value)
    {
        std::string s = TrimCopy(value);
        if (s.empty()) {
            return std::nullopt;
        }

        std::string lower = ToLowerCopy(s);
        if (lower.rfind("rgba(", 0) != 0 || lower.back() != ')') {
            return std::nullopt;
        }
        s = TrimCopy(s.substr(5, s.size() - 6));

        for (char& ch : s) {
            if (ch == ',' || ch == ';') {
                ch = ' ';
            }
        }

        std::istringstream ss(s);
        std::array<float, 4> out{};
        for (int i = 0; i < 4; ++i) {
            if (!(ss >> out[i])) {
                return std::nullopt;
            }
        }
        if (out[0] > 1.0f || out[1] > 1.0f || out[2] > 1.0f) {
            out[0] /= 255.0f;
            out[1] /= 255.0f;
            out[2] /= 255.0f;
        }
        if (out[3] > 1.0f) {
            out[3] /= 255.0f;
        }
        return out;
    }

    // Forward declaration so TryParseIntStrict can call it.
    std::optional<int> TryParseInt(const std::string& value);

    std::optional<int> TryParseIntStrict(const std::string& value)
    {
        std::string s = TrimCopy(value);
        if (s.empty()) {
            return std::nullopt;
        }
        size_t start = 0;
        if (s[0] == '+' || s[0] == '-') {
            start = 1;
        }
        if (start >= s.size()) {
            return std::nullopt;
        }
        for (size_t i = start; i < s.size(); ++i) {
            if (s[i] < '0' || s[i] > '9') {
                return std::nullopt;
            }
        }
        return TryParseInt(s);
    }

    std::optional<int> TryParseInt(const std::string& value)
    {
        char* end = nullptr;
        const long result = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str()) {
            return std::nullopt;
        }
        return static_cast<int>(result);
    }

    std::optional<bool> TryParseBool(const std::string& value)
    {
        const auto v = ToLowerCopy(TrimCopy(value));
        if (v == "1" || v == "true" || v == "yes" || v == "on") {
            return true;
        }
        if (v == "0" || v == "false" || v == "no" || v == "off") {
            return false;
        }
        return std::nullopt;
    }

    std::optional<std::array<float, 2>> TryParseFloatPair(const std::string& value)
    {
        std::string s = TrimCopy(value);
        if (s.empty()) {
            return std::nullopt;
        }

        for (char& ch : s) {
            if (ch == ',' || ch == ';') {
                ch = ' ';
            }
        }

        std::istringstream ss(s);
        float a = 0.0f;
        float b = 0.0f;
        if (!(ss >> a)) {
            return std::nullopt;
        }
        if (!(ss >> b)) {
            return std::nullopt;
        }
        return std::array<float, 2>{ a, b };
    }

    std::optional<ir::pagegen::DdsCompression> TryParseCompression(const std::string& value)
    {
        const auto v = ToLowerCopy(TrimCopy(value));
        if (v.empty()) {
            return std::nullopt;
        }

        if (auto num = TryParseInt(v)) {
            switch (*num) {
            case 0:
                return ir::pagegen::DdsCompression::RGBA8;
            case 1:
                return ir::pagegen::DdsCompression::BC1;
            case 2:
                return ir::pagegen::DdsCompression::BC3;
            case 3:
                return ir::pagegen::DdsCompression::BC7;
            default:
                return std::nullopt;
            }
        }

        if (v == "rgba8") {
            return ir::pagegen::DdsCompression::RGBA8;
        }
        if (v == "bc1") {
            return ir::pagegen::DdsCompression::BC1;
        }
        if (v == "bc3") {
            return ir::pagegen::DdsCompression::BC3;
        }
        if (v == "bc7") {
            return ir::pagegen::DdsCompression::BC7;
        }

        return std::nullopt;
    }

    std::optional<ir::pagegen::PageAlignment> TryParseAlignment(const std::string& value)
    {
        const auto v = ToLowerCopy(TrimCopy(value));
        if (v == "center") {
            return ir::pagegen::PageAlignment::Center;
        }
        if (v == "right") {
            return ir::pagegen::PageAlignment::Right;
        }
        if (v == "left") {
            return ir::pagegen::PageAlignment::Left;
        }
        return std::nullopt;
    }

    const char* CompressionToString(ir::pagegen::DdsCompression c)
    {
        switch (c) {
        case ir::pagegen::DdsCompression::BC7:
            return "bc7";
        case ir::pagegen::DdsCompression::BC3:
            return "bc3";
        case ir::pagegen::DdsCompression::BC1:
            return "bc1";
        case ir::pagegen::DdsCompression::RGBA8:
            return "rgba8";
        default:
            return "unknown";
        }
    }

    void ApplyFontColorPreset(int preset, immersive_reading::PageGenSettings& settings)
    {
        switch (preset) {
        case 1:
            settings.textR = 0.08f;
            settings.textG = 0.08f;
            settings.textB = 0.07f;
            settings.textA = 0.94f;
            break;
        case 2:
            settings.textR = 0.17f;
            settings.textG = 0.13f;
            settings.textB = 0.10f;
            settings.textA = 0.90f;
            break;
        case 3:
            settings.textR = 0.10f;
            settings.textG = 0.13f;
            settings.textB = 0.22f;
            settings.textA = 0.90f;
            break;
        case 4:
            settings.textR = 0.10f;
            settings.textG = 0.20f;
            settings.textB = 0.14f;
            settings.textA = 0.85f;
            break;
        case 5:
            settings.textR = 0.30f;
            settings.textG = 0.08f;
            settings.textB = 0.07f;
            settings.textA = 0.90f;
            break;
        default:
            break;
        }
    }

    void ApplyFontColorPreset(int preset, immersive_reading::PageGenSettings::TitleFontSettings& settings)
    {
        switch (preset) {
        case 1:
            settings.textR = 0.08f;
            settings.textG = 0.08f;
            settings.textB = 0.07f;
            settings.textA = 0.94f;
            settings.hasFontColor = true;
            break;
        case 2:
            settings.textR = 0.17f;
            settings.textG = 0.13f;
            settings.textB = 0.10f;
            settings.textA = 0.90f;
            settings.hasFontColor = true;
            break;
        case 3:
            settings.textR = 0.10f;
            settings.textG = 0.13f;
            settings.textB = 0.22f;
            settings.textA = 0.90f;
            settings.hasFontColor = true;
            break;
        case 4:
            settings.textR = 0.10f;
            settings.textG = 0.20f;
            settings.textB = 0.14f;
            settings.textA = 0.85f;
            settings.hasFontColor = true;
            break;
        case 5:
            settings.textR = 0.30f;
            settings.textG = 0.08f;
            settings.textB = 0.07f;
            settings.textA = 0.90f;
            settings.hasFontColor = true;
            break;
        default:
            break;
        }
    }

    void ApplyFontOverrideDefaults(PageGenSettings& settings)
    {
        auto ensure = [&](std::wstring_view token, std::wstring_view filePath) {
            auto& entry = settings.fontOverrides[std::wstring(token)];
            if (entry.filePath.empty()) {
                entry.filePath = std::wstring(filePath);
            }
        };

        ensure(L"$handwrittenfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Handwritten.ttf");
        ensure(L"$handwrittenbold", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Handwritten.ttf");
        ensure(L"$skyrimbooks", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Gaelic.ttf");
        ensure(L"$daedricfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Daedric.ttf");
        ensure(L"$dwemerfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Dwemer.ttf");
        ensure(L"$dragonfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_DragonScript.ttf");
        ensure(L"$falmerfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Falmer.ttf");
        ensure(L"$skyrimbooks_unreadablefont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_Unreadable.ttf");
        ensure(L"$skyrimbooks_magescriptfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_MageScript.ttf");
        ensure(L"$magescriptfont", L"SKSE\\Plugins\\fonts\\SkyrimBooks_MageScript.ttf");
    }

    std::optional<std::pair<std::wstring, std::string_view>> ParseFontSpacingKey(std::string_view key)
    {
        constexpr std::string_view prefix = "font.";
        constexpr std::string_view lineSuffix = ".linespacingmul";
        constexpr std::string_view wordSuffix = ".wordspacing";
        constexpr std::string_view characterSuffix = ".characterspacing";

        if (key.rfind(prefix, 0) != 0) {
            return std::nullopt;
        }

        auto parseWithSuffix = [&](std::string_view suffix) -> std::optional<std::pair<std::wstring, std::string_view>> {
            if (key.size() <= prefix.size() + suffix.size()) {
                return std::nullopt;
            }
            if (key.substr(key.size() - suffix.size()) != suffix) {
                return std::nullopt;
            }
            const std::string_view token = key.substr(prefix.size(), key.size() - prefix.size() - suffix.size());
            if (token.empty()) {
                return std::nullopt;
            }
            return std::pair<std::wstring, std::string_view>{ Utf8ToWide(std::string(token)), suffix };
        };

        if (auto parsed = parseWithSuffix(lineSuffix)) {
            return parsed;
        }
        if (auto parsed = parseWithSuffix(wordSuffix)) {
            return parsed;
        }
        return parseWithSuffix(characterSuffix);
    }

    void ApplyFontSpacingKey(PageGenSettings& settings, std::string_view key, const std::string& value)
    {
        const auto parsed = ParseFontSpacingKey(key);
        if (!parsed) {
            return;
        }

        const auto number = TryParseFloat(value);
        if (!number) {
            return;
        }

        auto& entry = settings.fontOverrides[parsed->first];
        if (parsed->second == std::string_view(".linespacingmul")) {
            entry.hasLineSpacingMul = true;
            entry.lineSpacingMul = *number;
        } else if (parsed->second == std::string_view(".wordspacing")) {
            entry.hasWordSpacing = true;
            entry.wordSpacing = *number;
        } else if (parsed->second == std::string_view(".characterspacing")) {
            entry.hasCharacterSpacing = true;
            entry.characterSpacing = *number;
        }
    }

    void CopyFontSpacingDefaults(PageGenSettings::FontOverride& dst, const PageGenSettings::FontOverride& src)
    {
        if (!dst.hasLineSpacingMul && src.hasLineSpacingMul) {
            dst.hasLineSpacingMul = true;
            dst.lineSpacingMul = src.lineSpacingMul;
        }
        if (!dst.hasWordSpacing && src.hasWordSpacing) {
            dst.hasWordSpacing = true;
            dst.wordSpacing = src.wordSpacing;
        }
        if (!dst.hasCharacterSpacing && src.hasCharacterSpacing) {
            dst.hasCharacterSpacing = true;
            dst.characterSpacing = src.characterSpacing;
        }
    }

    void ApplyHandwrittenFontSpacingDefaults(PageGenSettings& settings)
    {
        auto& handwritten = settings.fontOverrides[L"$handwrittenfont"];
        if (!handwritten.hasLineSpacingMul) {
            handwritten.hasLineSpacingMul = true;
            handwritten.lineSpacingMul = 1.3f;
        }
        if (!handwritten.hasWordSpacing) {
            handwritten.hasWordSpacing = true;
            handwritten.wordSpacing = 15.0f;
        }
        if (!handwritten.hasCharacterSpacing) {
            handwritten.hasCharacterSpacing = true;
            handwritten.characterSpacing = -2.0f;
        }
    }

    void ApplyFontSpacingFromSection(PageGenSettings& settings,
        std::string_view section,
        const std::vector<IniEntry>& entries)
    {
        const std::string normalizedSection = ToLowerCopy(section);
        for (const auto& entry : entries) {
            if (entry.section != normalizedSection) {
                continue;
            }
            ApplyFontSpacingKey(settings, entry.key, entry.value);
        }
    }

    bool SectionHasKey(std::string_view section, std::string_view key, const std::vector<IniEntry>& entries)
    {
        const std::string normalizedSection = ToLowerCopy(section);
        const std::string normalizedKey = ToLowerCopy(key);
        for (const auto& entry : entries) {
            if (entry.section == normalizedSection && entry.key == normalizedKey) {
                return true;
            }
        }
        return false;
    }

    void ApplyDefaultFontToTextFaces(PageGenSettings& settings)
    {
        if (settings.defaultFontFilePath.empty()) {
            return;
        }

        auto& defaultFace = settings.fontOverrides[L"$defaultfont"];
        defaultFace.filePath = settings.defaultFontFilePath;
        defaultFace.family = settings.defaultFontFamily;
        defaultFace.usesDefaultFontFace = false;

        auto apply = [&](std::wstring_view token) {
            auto& entry = settings.fontOverrides[std::wstring(token)];
            entry.filePath = settings.defaultFontFilePath;
            entry.family = settings.defaultFontFamily;
            entry.usesDefaultFontFace = true;
        };

        apply(L"$skyrimbooks");
        apply(L"$handwrittenfont");
        apply(L"$handwrittenbold");
    }

    void ApplyDefaultFontToTextFacesFromSection(PageGenSettings& settings,
        std::string_view section,
        const std::vector<IniEntry>& entries)
    {
        if (SectionHasKey(section, "defaultfont", entries)) {
            ApplyDefaultFontToTextFaces(settings);
        }
    }

    std::wstring ResolveFontToken(std::string_view raw)
    {
        std::string token = ToLowerCopy(TrimCopy(raw));
        if (token.empty()) {
            return {};
        }
        if (token == "$magescriptfont") {
            return L"$skyrimbooks_magescriptfont";
        }
        if (token.front() == '$') {
            return Utf8ToWide(token);
        }
        if (token == "skyrimbooksfont") {
            return L"$skyrimbooks";
        }
        if (token == "handwrittenfont") {
            return L"$handwrittenfont";
        }
        if (token == "handwrittenboldfont") {
            return L"$handwrittenbold";
        }
        if (token == "defaultfont") {
            return L"$defaultfont";
        }
        if (token == "daedricfont") {
            return L"$daedricfont";
        }
        if (token == "dwemerfont") {
            return L"$dwemerfont";
        }
        if (token == "dragonfont") {
            return L"$dragonfont";
        }
        if (token == "falmerfont") {
            return L"$falmerfont";
        }
        if (token == "unreadablefont") {
            return L"$skyrimbooks_unreadablefont";
        }
        if (token == "magescriptfont") {
            return L"$skyrimbooks_magescriptfont";
        }
        return {};
    }

    void ApplyNamedFont(PageGenSettings::TitleFontSettings& settings,
        const PageGenSettings& owner,
        std::string_view rawToken)
    {
        const std::wstring token = ResolveFontToken(rawToken);
        if (token.empty()) {
            return;
        }
        const auto it = owner.fontOverrides.find(token);
        if (it == owner.fontOverrides.end()) {
            return;
        }
        settings.fontFilePath = it->second.filePath;
        settings.fontFamily = it->second.family;
        if (!settings.hasLineSpacingMul && it->second.hasLineSpacingMul) {
            settings.hasLineSpacingMul = true;
            settings.lineSpacingMul = it->second.lineSpacingMul;
        }
        if (!settings.hasWordSpacing && it->second.hasWordSpacing) {
            settings.hasWordSpacing = true;
            settings.wordSpacing = it->second.wordSpacing;
        }
        if (!settings.hasCharacterSpacing && it->second.hasCharacterSpacing) {
            settings.hasCharacterSpacing = true;
            settings.characterSpacing = it->second.characterSpacing;
        }
    }

    void ApplyBuiltInTitleFontDefaults(PageGenSettings& settings)
    {
        ApplyNamedFont(settings.titleFont, settings, "SkyrimBooksFont");
        ApplyNamedFont(settings.authorFont, settings, "SkyrimBooksFont");
        ApplyNamedFont(settings.spellTitle.font, settings, "HandwrittenFont");
        ApplyNamedFont(settings.spellIncantation.font, settings, "HandwrittenFont");
        ApplyNamedFont(settings.spellScript.font, settings, "MageScriptFont");
    }

    void ApplyBuiltInPageGenDerivedDefaults(PageGenSettings& bookSettings, PageGenSettings& noteSettings)
    {
        ApplyHandwrittenFontSpacingDefaults(bookSettings);
        ApplyHandwrittenFontSpacingDefaults(noteSettings);
        CopyFontSpacingDefaults(bookSettings.fontOverrides[L"$handwrittenbold"], bookSettings.fontOverrides[L"$handwrittenfont"]);
        CopyFontSpacingDefaults(noteSettings.fontOverrides[L"$handwrittenbold"], noteSettings.fontOverrides[L"$handwrittenfont"]);
        ApplyBuiltInTitleFontDefaults(bookSettings);
    }

    template <typename GetValueFn>
    void ApplySettingsFromSection(PageGenSettings& settings,
        std::string_view section,
        GetValueFn getValue)
    {
        if (auto v = getValue(section, "multithread")) {
            if (auto b = TryParseBool(*v)) {
                settings.enableMultithreading = *b;
            }
        }

        if (auto v = getValue(section, "compression")) {
            if (auto c = TryParseCompression(*v)) {
                settings.compression = *c;
            }
        }

        if (auto v = getValue(section, "alpha")) {
            if (auto b = TryParseBool(*v)) {
                settings.enableAlpha = *b;
            }
        }

        if (auto v = getValue(section, "mips")) {
            if (auto b = TryParseBool(*v)) {
                settings.generateMips = *b;
            }
        }

        if (auto v = getValue(section, "centercontent")) {
            if (auto b = TryParseBool(*v)) {
                settings.centerContent = *b;
            }
        }

        if (auto v = getValue(section, "pagewidth")) {
            if (auto f = TryParseFloat(*v)) {
                settings.pageWidth = *f;
            }
        }

        if (auto v = getValue(section, "pageheight")) {
            if (auto f = TryParseFloat(*v)) {
                settings.pageHeight = *f;
            }
        }

        if (auto v = getValue(section, "marginl_l")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginL_L = *f;
            }
        }

        if (auto v = getValue(section, "marginr_l")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginR_L = *f;
            }
        }

        if (auto v = getValue(section, "marginl_r")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginL_R = *f;
            }
        }

        if (auto v = getValue(section, "marginr_r")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginR_R = *f;
            }
        }

        if (auto v = getValue(section, "marginleft")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginLeft = *f;
            }
        }

        if (auto v = getValue(section, "marginright")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginRight = *f;
            }
        }

        if (auto v = getValue(section, "margintop")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginTop = *f;
            }
        }

        if (auto v = getValue(section, "marginbottom")) {
            if (auto f = TryParseFloat(*v)) {
                settings.marginBottom = *f;
            }
        }

        const auto fontFilePathValue = getValue(section, "fontfilepath");
        const auto fontFamilyValue = getValue(section, "fontfamily");
        const auto defaultFontFilePathValue = getValue(section, "defaultfont");
        const auto defaultFontFamilyValue = getValue(section, "defaultfontfamily");

        if (fontFilePathValue) {
            settings.fontFilePath = Utf8ToWide(*fontFilePathValue);
            if (!fontFamilyValue) {
                settings.fontFamily.clear();
            }
        }

        if (fontFamilyValue) {
            settings.fontFamily = Utf8ToWide(*fontFamilyValue);
        }

        if (defaultFontFilePathValue) {
            settings.defaultFontFilePath = Utf8ToWide(*defaultFontFilePathValue);
            if (!defaultFontFamilyValue) {
                settings.defaultFontFamily.clear();
            }
        }

        if (defaultFontFamilyValue) {
            settings.defaultFontFamily = Utf8ToWide(*defaultFontFamilyValue);
        }

        if (auto v = getValue(section, "fontsize")) {
            if (auto f = TryParseFloat(*v)) {
                settings.fontSize = *f;
            }
        }

        if (auto v = getValue(section, "fontsizemultiplier")) {
            if (auto f = TryParseFloat(*v)) {
                settings.fontSizeMultiplier = *f;
            }
        } else if (auto v = getValue(section, "fontsizemultipler")) {
            if (auto f = TryParseFloat(*v)) {
                settings.fontSizeMultiplier = *f;
            }
        }

        auto setFontOverride = [&](const char* fileKey, const char* familyKey, std::wstring_view token) {
            auto& entry = settings.fontOverrides[std::wstring(token)];
            const auto fileValue = getValue(section, fileKey);
            const auto familyValue = getValue(section, familyKey);
            if (fileValue) {
                entry.filePath = Utf8ToWide(*fileValue);
                entry.usesDefaultFontFace = false;
                if (!familyValue) {
                    entry.family.clear();
                }
            }
            if (familyValue) {
                entry.family = Utf8ToWide(*familyValue);
                entry.usesDefaultFontFace = false;
            }
        };

        setFontOverride("handwrittenfont", "handwrittenfontfamily", L"$handwrittenfont");
        setFontOverride("handwrittenboldfont", "handwrittenboldfontfamily", L"$handwrittenbold");
        setFontOverride("skyrimbooksfont", "skyrimbooksfontfamily", L"$skyrimbooks");
        setFontOverride("daedricfont", "daedricfontfamily", L"$daedricfont");
        setFontOverride("dwemerfont", "dwemerfontfamily", L"$dwemerfont");
        setFontOverride("dragonfont", "dragonfontfamily", L"$dragonfont");
        setFontOverride("falmerfont", "falmerfontfamily", L"$falmerfont");
        setFontOverride("unreadablefont", "unreadablefontfamily", L"$skyrimbooks_unreadablefont");
        setFontOverride("magescriptfont", "magescriptfontfamily", L"$skyrimbooks_magescriptfont");

        auto& handwritten = settings.fontOverrides[L"$handwrittenfont"];
        auto& handwrittenBold = settings.fontOverrides[L"$handwrittenbold"];
        if (handwrittenBold.filePath.empty()) {
            handwrittenBold.filePath = handwritten.filePath;
        }
        if (handwrittenBold.family.empty()) {
            handwrittenBold.family = handwritten.family;
        }
        CopyFontSpacingDefaults(handwrittenBold, handwritten);

        auto& magescript = settings.fontOverrides[L"$skyrimbooks_magescriptfont"];
        auto& magescriptAlias = settings.fontOverrides[L"$magescriptfont"];
        if (magescriptAlias.filePath.empty()) {
            magescriptAlias.filePath = magescript.filePath;
        }
        if (magescriptAlias.family.empty()) {
            magescriptAlias.family = magescript.family;
        }
        CopyFontSpacingDefaults(magescriptAlias, magescript);

        if (auto v = getValue(section, "characterspacing")) {
            if (auto f = TryParseFloat(*v)) {
                settings.characterSpacing = *f;
            }
        }

        if (auto v = getValue(section, "wordspacing")) {
            if (auto f = TryParseFloat(*v)) {
                settings.wordSpacing = *f;
            }
        }

        if (auto v = getValue(section, "linespacingmul")) {
            if (auto f = TryParseFloat(*v)) {
                settings.lineSpacingMul = *f;
            }
        }

        if (auto v = getValue(section, "baselinemul")) {
            if (auto f = TryParseFloat(*v)) {
                settings.baselineMul = *f;
            }
        }

        if (auto v = getValue(section, "fontcolor")) {
            if (auto rgba = TryParseRgba(*v)) {
                settings.textR = std::clamp((*rgba)[0], 0.0f, 1.0f);
                settings.textG = std::clamp((*rgba)[1], 0.0f, 1.0f);
                settings.textB = std::clamp((*rgba)[2], 0.0f, 1.0f);
                settings.textA = std::clamp((*rgba)[3], 0.0f, 1.0f);
            } else if (auto i = TryParseIntStrict(*v)) {
                ApplyFontColorPreset(*i, settings);
            }
        }

        if (auto v = getValue(section, "fontboldsim")) {
            if (auto f = TryParseFloat(*v)) {
                settings.fontBoldSim = *f;
            }
        }

        if (auto v = getValue(section, "textr")) {
            if (auto f = TryParseFloat(*v)) {
                settings.textR = *f;
            }
        } else if (auto vAlt = getValue(section, "textcolorr")) {
            if (auto f = TryParseFloat(*vAlt)) {
                settings.textR = *f;
            }
        }

        if (auto v = getValue(section, "textg")) {
            if (auto f = TryParseFloat(*v)) {
                settings.textG = *f;
            }
        } else if (auto vAlt = getValue(section, "textcolorg")) {
            if (auto f = TryParseFloat(*vAlt)) {
                settings.textG = *f;
            }
        }

        if (auto v = getValue(section, "textb")) {
            if (auto f = TryParseFloat(*v)) {
                settings.textB = *f;
            }
        } else if (auto vAlt = getValue(section, "textcolorb")) {
            if (auto f = TryParseFloat(*vAlt)) {
                settings.textB = *f;
            }
        }

        if (auto v = getValue(section, "texta")) {
            if (auto f = TryParseFloat(*v)) {
                settings.textA = *f;
            }
        } else if (auto vAlt = getValue(section, "textalpha")) {
            if (auto f = TryParseFloat(*vAlt)) {
                settings.textA = *f;
            }
        }

        if (auto v = getValue(section, "edgenoise")) {
            if (auto f = TryParseFloat(*v)) {
                settings.edgeNoiseMax = *f;
            }
        } else if (auto vAlt = getValue(section, "edgenoisemax")) {
            if (auto f = TryParseFloat(*vAlt)) {
                settings.edgeNoiseMax = *f;
            }
        } else if (auto vAltNoiseMax = getValue(section, "noisemax")) {
            if (auto f = TryParseFloat(*vAltNoiseMax)) {
                settings.edgeNoiseMax = *f;
            }
        }

        if (auto v = getValue(section, "edgenoisewordvar")) {
            if (auto f = TryParseFloat(*v)) {
                settings.edgeNoiseWordVar = *f;
            }
        }

        if (auto v = getValue(section, "handwriteenable")) {
            if (auto b = TryParseBool(*v)) {
                settings.handwriteEnable = *b;
            }
        }

        if (auto v = getValue(section, "handwriteintensity")) {
            if (auto f = TryParseFloat(*v)) {
                settings.handwriteIntensity = *f;
            }
        }

        if (auto v = getValue(section, "characterjittery")) {
            if (auto f = TryParseFloat(*v)) {
                settings.characterJitterY = *f;
            }
        }

        if (auto v = getValue(section, "characterjitterx")) {
            if (auto f = TryParseFloat(*v)) {
                settings.characterJitterX = *f;
            }
        }

        if (auto v = getValue(section, "debugborders")) {
            if (auto b = TryParseBool(*v)) {
                settings.debugBorders = *b;
            }
        }

        if (auto v = getValue(section, "debugbooktext")) {
            if (auto b = TryParseBool(*v)) {
                settings.debugBookText = *b;
            }
        }

        if (auto v = getValue(section, "titlepageimagey")) {
            if (auto f = TryParseFloat(*v)) {
                settings.titlePageImageY = *f;
            }
        }
        if (auto v = getValue(section, "titlepageimagescale")) {
            if (auto f = TryParseFloat(*v)) {
                settings.titlePageImageScale = *f;
            }
        }

        auto applyRange = [](float& outMin, float& outMax, const std::string& raw) {
            if (auto pair = TryParseFloatPair(raw)) {
                const float a = (*pair)[0];
                const float b = (*pair)[1];
                outMin = std::min(a, b);
                outMax = std::max(a, b);
                return true;
            }
            if (auto f = TryParseFloat(raw)) {
                const float vabs = std::abs(*f);
                outMin = -vabs;
                outMax = vabs;
                return true;
            }
            return false;
        };

        if (auto v = getValue(section, "linejittery")) {
            (void)applyRange(settings.lineJitterYMin, settings.lineJitterYMax, *v);
        } else if (auto vAlt = getValue(section, "linejitteramppx")) {
            (void)applyRange(settings.lineJitterYMin, settings.lineJitterYMax, *vAlt);
        }

        if (auto v = getValue(section, "linejitterx")) {
            (void)applyRange(settings.lineJitterXMin, settings.lineJitterXMax, *v);
        } else if (auto vAlt = getValue(section, "linejitteramppxx")) {
            (void)applyRange(settings.lineJitterXMin, settings.lineJitterXMax, *vAlt);
        }

        if (auto v = getValue(section, "handwriteseed")) {
            if (auto i = TryParseInt(*v); i && *i >= 0) {
                settings.handwriteSeed = static_cast<std::uint32_t>(*i);
            }
        }

        if (auto v = getValue(section, "outputdir")) {
            settings.outputDirRelative = Utf8ToWide(*v);
        }
        if (auto v = getValue(section, "basepagepath")) {
            settings.basePagePath = Utf8ToWide(*v);
        }
    }

    template <typename GetValueFn>
    void ApplyTitleFontSettings(PageGenSettings::TitleFontSettings& settings,
        std::string_view section,
        const PageGenSettings& owner,
        GetValueFn getValue)
    {
        if (auto v = getValue(section, "font")) {
            ApplyNamedFont(settings, owner, *v);
        }

        const auto fontFilePathValue = getValue(section, "fontfilepath");
        const auto fontFamilyValue = getValue(section, "fontfamily");
        if (fontFilePathValue) {
            settings.fontFilePath = Utf8ToWide(*fontFilePathValue);
            if (!fontFamilyValue) {
                settings.fontFamily.clear();
            }
        }
        if (fontFamilyValue) {
            settings.fontFamily = Utf8ToWide(*fontFamilyValue);
        }
        if (auto v = getValue(section, "fontsize")) {
            if (auto f = TryParseFloat(*v)) {
                settings.fontSize = *f;
            }
        }
        if (auto v = getValue(section, "linespacingmul")) {
            if (auto f = TryParseFloat(*v)) {
                settings.hasLineSpacingMul = true;
                settings.lineSpacingMul = *f;
            }
        }
        if (auto v = getValue(section, "baselinemul")) {
            if (auto f = TryParseFloat(*v)) {
                settings.hasBaselineMul = true;
                settings.baselineMul = *f;
            }
        }
        if (auto v = getValue(section, "wordspacing")) {
            if (auto f = TryParseFloat(*v)) {
                settings.hasWordSpacing = true;
                settings.wordSpacing = *f;
            }
        }
        if (auto v = getValue(section, "characterspacing")) {
            if (auto f = TryParseFloat(*v)) {
                settings.hasCharacterSpacing = true;
                settings.characterSpacing = *f;
            }
        }
        if (auto v = getValue(section, "fontcolor")) {
            if (auto rgba = TryParseRgba(*v)) {
                settings.textR = std::clamp((*rgba)[0], 0.0f, 1.0f);
                settings.textG = std::clamp((*rgba)[1], 0.0f, 1.0f);
                settings.textB = std::clamp((*rgba)[2], 0.0f, 1.0f);
                settings.textA = std::clamp((*rgba)[3], 0.0f, 1.0f);
                settings.hasFontColor = true;
            } else if (auto i = TryParseIntStrict(*v)) {
                ApplyFontColorPreset(*i, settings);
            }
        }
        if (auto v = getValue(section, "anchory")) {
            if (auto f = TryParseFloat(*v)) {
                settings.anchorY = *f;
            }
        }

        if (auto v = getValue(section, "fontboldsim")) {
            if (auto f = TryParseFloat(*v)) {
                settings.hasFontBoldSim = true;
                settings.fontBoldSim = *f;
            }
        }
    }

    template <typename GetValueFn>
    void ApplySpellTextSettings(PageGenSettings::SpellTextSettings& settings,
        std::string_view section,
        const PageGenSettings& owner,
        GetValueFn getValue)
    {
        ApplyTitleFontSettings(settings.font, section, owner, getValue);
        if (auto v = getValue(section, "align")) {
            if (auto a = TryParseAlignment(*v)) {
                settings.hasAlignment = true;
                settings.alignment = *a;
            }
        }
    }
}

namespace immersive_reading
{
    static void ApplyCurrentPageGenDefaults(PageGenSettings& bookSettings,
        PageGenSettings& noteSettings,
        PageGenRuntimeSettings& runtimeSettings)
    {
        bookSettings = PageGenSettings{};
        noteSettings = PageGenSettings{};
        runtimeSettings = PageGenRuntimeSettings{};

        runtimeSettings.spreadBlockSize = 3;
        runtimeSettings.cacheBooks = 4;

        auto applySharedDefaults = [](PageGenSettings& settings) {
            settings.outputDirRelative = L"textures\\ImmersiveReading\\clutter\\books";
            settings.defaultFontFilePath = L"SKSE\\Plugins\\fonts\\SkyrimBooks_Gaelic.ttf";
            settings.compression = ir::pagegen::DdsCompression::BC3;
            settings.enableAlpha = false;
            settings.generateMips = true;
            settings.enableMultithreading = true;
            settings.debugBorders = false;
            settings.debugBookText = false;
            settings.fontBoldSim = 0.0f;
        };

        applySharedDefaults(bookSettings);
        applySharedDefaults(noteSettings);

        bookSettings.basePagePath = L"textures\\ImmersiveReading\\clutter\\books\\LargeBookPaper01.dds";
        bookSettings.pageWidth = 762.0f;
        bookSettings.pageHeight = 1024.0f;
        bookSettings.centerContent = false;
        bookSettings.marginLeft = 60.0f;
        bookSettings.marginRight = 60.0f;
        bookSettings.marginTop = 70.0f;
        bookSettings.marginBottom = 50.0f;
        bookSettings.fontSize = 46.0f;
        bookSettings.fontSizeMultiplier = 1.0f;
        bookSettings.characterSpacing = 0.0f;
        bookSettings.lineSpacingMul = 1.2f;
        bookSettings.baselineMul = 0.8f;
        bookSettings.textR = 0.08f;
        bookSettings.textG = 0.08f;
        bookSettings.textB = 0.07f;
        bookSettings.textA = 0.85f;
        bookSettings.edgeNoiseMax = 0.7f;
        bookSettings.edgeNoiseWordVar = 0.35f;
        bookSettings.handwriteEnable = true;
        bookSettings.handwriteIntensity = 1.5f;
        bookSettings.lineJitterYMin = 0.0f;
        bookSettings.lineJitterYMax = 0.0f;
        bookSettings.lineJitterXMin = 1.0f;
        bookSettings.lineJitterXMax = 5.0f;
        bookSettings.characterJitterY = 0.0f;
        bookSettings.characterJitterX = 0.0f;
        bookSettings.handwriteSeed = 1337u;

        noteSettings.basePagePath = L"textures\\ImmersiveReading\\clutter\\books\\LargeNotePaper01f.dds";
        noteSettings.pageWidth = 768.0f;
        noteSettings.pageHeight = 920.0f;
        noteSettings.centerContent = true;
        noteSettings.marginLeft = 30.0f;
        noteSettings.marginRight = 30.0f;
        noteSettings.marginTop = 40.0f;
        noteSettings.marginBottom = 40.0f;
        noteSettings.fontSize = 46.0f;
        noteSettings.fontSizeMultiplier = 1.0f;
        noteSettings.characterSpacing = 0.0f;
        noteSettings.wordSpacing = 0.0f;
        noteSettings.lineSpacingMul = 1.2f;
        noteSettings.baselineMul = 0.8f;
        noteSettings.textR = 0.08f;
        noteSettings.textG = 0.08f;
        noteSettings.textB = 0.07f;
        noteSettings.textA = 0.85f;
        noteSettings.edgeNoiseMax = 0.55f;
        noteSettings.edgeNoiseWordVar = 0.35f;
        noteSettings.handwriteEnable = true;
        noteSettings.handwriteIntensity = 1.5f;
        noteSettings.lineJitterYMin = 0.0f;
        noteSettings.lineJitterYMax = 0.0f;
        noteSettings.lineJitterXMin = 0.0f;
        noteSettings.lineJitterXMax = 10.0f;
        noteSettings.characterJitterY = 1.0f;
        noteSettings.characterJitterX = 1.0f;
        noteSettings.handwriteSeed = 1337u;

        bookSettings.titleFont.fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Gaelic.ttf";
        bookSettings.titleFont.fontSize = 80.0f;
        bookSettings.titleFont.hasLineSpacingMul = true;
        bookSettings.titleFont.lineSpacingMul = 1.1f;
        bookSettings.titleFont.hasBaselineMul = true;
        bookSettings.titleFont.baselineMul = 0.8f;
        bookSettings.titleFont.hasFontColor = true;
        bookSettings.titleFont.textR = 0.08f;
        bookSettings.titleFont.textG = 0.08f;
        bookSettings.titleFont.textB = 0.07f;
        bookSettings.titleFont.textA = 0.85f;
        bookSettings.titleFont.hasFontBoldSim = true;
        bookSettings.titleFont.fontBoldSim = 0.0f;
        bookSettings.titleFont.anchorY = 0.15f;

        bookSettings.authorFont.fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Gaelic.ttf";
        bookSettings.authorFont.fontSize = 48.0f;
        bookSettings.authorFont.hasLineSpacingMul = true;
        bookSettings.authorFont.lineSpacingMul = 1.0f;
        bookSettings.authorFont.hasBaselineMul = true;
        bookSettings.authorFont.baselineMul = 0.8f;
        bookSettings.authorFont.hasFontColor = true;
        bookSettings.authorFont.textR = 0.08f;
        bookSettings.authorFont.textG = 0.08f;
        bookSettings.authorFont.textB = 0.07f;
        bookSettings.authorFont.textA = 0.85f;
        bookSettings.authorFont.hasFontBoldSim = true;
        bookSettings.authorFont.fontBoldSim = 0.0f;
        bookSettings.authorFont.anchorY = -1.0f;

        bookSettings.spellTitle.font.fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Handwritten.ttf";
        bookSettings.spellTitle.font.fontSize = 64.0f;
        bookSettings.spellTitle.font.hasBaselineMul = true;
        bookSettings.spellTitle.font.baselineMul = 0.8f;
        bookSettings.spellTitle.font.hasFontBoldSim = true;
        bookSettings.spellTitle.font.fontBoldSim = 0.0f;
        bookSettings.spellTitle.font.anchorY = -1.0f;
        bookSettings.spellTitle.hasAlignment = true;
        bookSettings.spellTitle.alignment = ir::pagegen::PageAlignment::Center;

        bookSettings.spellIncantation.font.fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_Handwritten.ttf";
        bookSettings.spellIncantation.font.fontSize = 48.0f;
        bookSettings.spellIncantation.font.hasBaselineMul = true;
        bookSettings.spellIncantation.font.baselineMul = 0.8f;
        bookSettings.spellIncantation.font.hasFontBoldSim = true;
        bookSettings.spellIncantation.font.fontBoldSim = 0.0f;
        bookSettings.spellIncantation.font.anchorY = -1.0f;
        bookSettings.spellIncantation.hasAlignment = true;
        bookSettings.spellIncantation.alignment = ir::pagegen::PageAlignment::Left;

        bookSettings.spellScript.font.fontFilePath = L"SKSE\\Plugins\\ImmersiveReading\\fonts\\SkyrimBooks_MageScript.ttf";
        bookSettings.spellScript.font.fontSize = 54.0f;
        bookSettings.spellScript.font.hasFontColor = true;
        bookSettings.spellScript.font.textR = 11.0f / 255.0f;
        bookSettings.spellScript.font.textG = 54.0f / 255.0f;
        bookSettings.spellScript.font.textB = 67.0f / 255.0f;
        bookSettings.spellScript.font.textA = 0.5f;
        bookSettings.spellScript.font.hasLineSpacingMul = true;
        bookSettings.spellScript.font.lineSpacingMul = 1.2f;
        bookSettings.spellScript.font.hasBaselineMul = true;
        bookSettings.spellScript.font.baselineMul = 0.8f;
        bookSettings.spellScript.font.hasCharacterSpacing = true;
        bookSettings.spellScript.font.characterSpacing = 14.0f;
        bookSettings.spellScript.font.hasFontBoldSim = true;
        bookSettings.spellScript.font.fontBoldSim = 1.0f;
        bookSettings.spellScript.font.anchorY = 0.25f;
        bookSettings.spellScript.hasAlignment = true;
        bookSettings.spellScript.alignment = ir::pagegen::PageAlignment::Center;

        ApplyFontOverrideDefaults(bookSettings);
        ApplyFontOverrideDefaults(noteSettings);
    }

    void LoadPageGenConfig(PageGenSettings& bookSettings,
        PageGenSettings& noteSettings,
        PageGenRuntimeSettings& runtimeSettings,
        const std::filesystem::path& dataDir)
    {
        ApplyCurrentPageGenDefaults(bookSettings, noteSettings, runtimeSettings);

        if (dataDir.empty()) {
            ApplyBuiltInPageGenDerivedDefaults(bookSettings, noteSettings);
            log::Warn("CONFIG", "PageGen config not loaded (Data dir missing)");
            return;
        }

        const auto iniPath = dataDir / L"SKSE\\Plugins\\ImmersiveReading.ini";
        if (!std::filesystem::exists(iniPath)) {
            ApplyBuiltInPageGenDerivedDefaults(bookSettings, noteSettings);
            log::Debug("CONFIG", "PageGen config not found: {}",
                log::RelativePathForLog(iniPath));
            return;
        }

        const auto entries = ReadIniEntries(iniPath);
        if (entries.empty()) {
            ApplyBuiltInPageGenDerivedDefaults(bookSettings, noteSettings);
            log::Warn("CONFIG", "PageGen config empty or unreadable: {}",
                log::RelativePathForLog(iniPath));
            return;
        }

        std::unordered_map<SectionKey, std::string, SectionKeyHash> kv;
        kv.reserve(entries.size());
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

        ApplySettingsFromSection(bookSettings, "pagegen", getValue);
        ApplySettingsFromSection(noteSettings, "pagegen", getValue);
        ApplySettingsFromSection(bookSettings, "pagegenbook", getValue);
        ApplySettingsFromSection(noteSettings, "pagegennote", getValue);
        ApplyFontSpacingFromSection(bookSettings, "pagegen", entries);
        ApplyFontSpacingFromSection(noteSettings, "pagegen", entries);
        ApplyFontSpacingFromSection(bookSettings, "pagegenbook", entries);
        ApplyFontSpacingFromSection(noteSettings, "pagegennote", entries);
        CopyFontSpacingDefaults(bookSettings.fontOverrides[L"$handwrittenbold"], bookSettings.fontOverrides[L"$handwrittenfont"]);
        CopyFontSpacingDefaults(noteSettings.fontOverrides[L"$handwrittenbold"], noteSettings.fontOverrides[L"$handwrittenfont"]);
        CopyFontSpacingDefaults(bookSettings.fontOverrides[L"$magescriptfont"], bookSettings.fontOverrides[L"$skyrimbooks_magescriptfont"]);
        CopyFontSpacingDefaults(noteSettings.fontOverrides[L"$magescriptfont"], noteSettings.fontOverrides[L"$skyrimbooks_magescriptfont"]);

        if (auto v = getValue("pagegen", "spreadblocksize")) {
            if (auto i = TryParseInt(*v); i && *i > 0) {
                runtimeSettings.spreadBlockSize = *i;
            }
        }
        if (auto v = getValue("pagegen", "cachebooks")) {
            if (auto i = TryParseInt(*v); i && *i > 0) {
                runtimeSettings.cacheBooks = *i;
            }
        }

        ApplyFontOverrideDefaults(bookSettings);
        ApplyFontOverrideDefaults(noteSettings);
        ApplyDefaultFontToTextFacesFromSection(bookSettings, "pagegen", entries);
        ApplyDefaultFontToTextFacesFromSection(noteSettings, "pagegen", entries);
        ApplyDefaultFontToTextFacesFromSection(bookSettings, "pagegenbook", entries);
        ApplyDefaultFontToTextFacesFromSection(noteSettings, "pagegennote", entries);
        ApplyBuiltInPageGenDerivedDefaults(bookSettings, noteSettings);

        ApplyTitleFontSettings(bookSettings.titleFont, "pagegenbooktitle", bookSettings, getValue);
        ApplyTitleFontSettings(bookSettings.authorFont, "pagegenbookauthor", bookSettings, getValue);

        ApplySpellTextSettings(bookSettings.spellTitle, "pagegenspelltitle", bookSettings, getValue);
        ApplySpellTextSettings(bookSettings.spellIncantation, "pagegenspellincantation", bookSettings, getValue);
        ApplySpellTextSettings(bookSettings.spellScript, "pagegenspellincantationscript", bookSettings, getValue);

        auto toAscii = [](const std::wstring& input) {
            std::string out;
            out.reserve(input.size());
            for (wchar_t wc : input) {
                if (wc < 128) {
                    out.push_back(static_cast<char>(wc));
                } else {
                    out.push_back('?');
                }
            }
            return out;
        };



        log::Debug("CONFIG",
            "PageGenBook config loaded (compression={}, alpha={}, mips={}, page={}x{}, font='{}', size={}, basePagePath='{}', debugBookText={}, titleFont='{}' titleSize={}, authorFont='{}' authorSize={})",
            CompressionToString(bookSettings.compression),
            bookSettings.enableAlpha,
            bookSettings.generateMips,
            bookSettings.pageWidth,
            bookSettings.pageHeight,
            toAscii(bookSettings.fontFamily),
            bookSettings.fontSize,
            toAscii(bookSettings.basePagePath),
            bookSettings.debugBookText,
            toAscii(bookSettings.titleFont.fontFamily),
            bookSettings.titleFont.fontSize,
            toAscii(bookSettings.authorFont.fontFamily),
            bookSettings.authorFont.fontSize);
        log::Debug("CONFIG",
            "PageGenNote config loaded (compression={}, alpha={}, mips={}, page={}x{}, font='{}', size={}, basePagePath='{}', debugBookText={})",
            CompressionToString(noteSettings.compression),
            noteSettings.enableAlpha,
            noteSettings.generateMips,
            noteSettings.pageWidth,
            noteSettings.pageHeight,
            toAscii(noteSettings.fontFamily),
            noteSettings.fontSize,
            toAscii(noteSettings.basePagePath),
            noteSettings.debugBookText);

        log::Debug("CONFIG",
            "PageGen runtime config loaded (spreadBlockSize={}, cacheBooks={})",
            runtimeSettings.spreadBlockSize,
            runtimeSettings.cacheBooks);
    }

    void LoadGestureConfig(GestureSettings& out,
        const std::filesystem::path& dataDir)
    {
        out = GestureSettings{};

        if (dataDir.empty()) {
            log::Warn("CONFIG", "Gesture config not loaded (Data dir missing)");
            return;
        }

        const auto iniPath = dataDir / L"SKSE\\Plugins\\ImmersiveReading.ini";
        if (!std::filesystem::exists(iniPath)) {
            log::Debug("CONFIG", "Gesture config: INI not found, using defaults");
            return;
        }

        const auto entries = ReadIniEntries(iniPath);
        if (entries.empty()) {
            return;
        }

        std::unordered_map<SectionKey, std::string, SectionKeyHash> kv;
        kv.reserve(entries.size());
        for (const auto& entry : entries) {
            kv[SectionKey{ entry.section, entry.key }] = entry.value;
        }

        auto getValue = [&](const char* key) -> std::optional<std::string> {
            SectionKey lookup{ "gestures", ToLowerCopy(key) };
            const auto it = kv.find(lookup);
            if (it == kv.end()) {
                return std::nullopt;
            }
            return it->second;
        };

        if (auto v = getValue("enabled")) {
            if (auto b = TryParseBool(*v)) {
                out.enabled = *b;
            }
        }
        if (auto v = getValue("detectionrange")) {
            if (auto f = TryParseFloat(*v)) {
                out.detectionRange = *f;
            }
        }
        if (auto v = getValue("speedthreshold")) {
            if (auto f = TryParseFloat(*v)) {
                out.speedThreshold = *f;
            }
        }
        if (auto v = getValue("swipestrictness")) {
            if (auto f = TryParseFloat(*v)) {
                out.swipeStrictness = *f;
            }
        }
        if (auto v = getValue("showdetectionrange")) {
            if (auto b = TryParseBool(*v)) {
                out.showDetectionRange = *b;
            }
        }
        if (auto v = getValue("proximitysource")) {
            if (!v->empty()) {
                const auto mode = ToLowerCopy(*v);
                out.proximityFromHand = (mode == "hand");
            }
        }

        log::Debug("CONFIG",
            "Gesture config loaded (enabled={}, detectionRange={:.1f}, speedThreshold={:.1f}, "
            "swipeStrictness={:.1f}, showDetectionRange={}, proximitySource={})",
            out.enabled, out.detectionRange, out.speedThreshold,
            out.swipeStrictness, out.showDetectionRange,
            out.proximityFromHand ? "hand" : "bookoffset");
    }

    void LoadReadingConfig(ReadingSettings& out,
        const std::filesystem::path& dataDir)
    {
        out = ReadingSettings{};

        if (dataDir.empty()) {
            return;
        }

        const auto iniPath = dataDir / L"SKSE\\Plugins\\ImmersiveReading.ini";
        if (!std::filesystem::exists(iniPath)) {
            return;
        }

        const auto entries = ReadIniEntries(iniPath);
        if (entries.empty()) {
            return;
        }

        std::unordered_map<SectionKey, std::string, SectionKeyHash> kv;
        kv.reserve(entries.size());
        for (const auto& entry : entries) {
            kv[SectionKey{ entry.section, entry.key }] = entry.value;
        }

        auto getValue = [&](const char* key) -> std::optional<std::string> {
            SectionKey lookup{ "reading", ToLowerCopy(key) };
            const auto it = kv.find(lookup);
            if (it == kv.end()) {
                return std::nullopt;
            }
            return it->second;
        };

        if (auto v = getValue("questbooks"); !v) {
            v = getValue("questevents");
            if (v) {
                if (auto b = TryParseBool(*v)) {
                    out.questEvents = *b;
                }
            }
        } else if (auto b = TryParseBool(*v)) {
            out.questEvents = *b;
        }

        if (auto v = getValue("posehotkeys")) {
            if (auto b = TryParseBool(*v)) {
                out.poseHotkeysEnabled = *b;
            }
        }

        if (auto v = getValue("autoreaddroppedbooks")) {
            if (auto b = TryParseBool(*v)) {
                out.autoReadDroppedBooks = *b;
            }
        }

        if (auto v = getValue("dropreadinghand")) {
            out.dropReadingHandLeft = ToLowerCopy(*v) == "left";
        }

        log::Debug("CONFIG",
            "Reading config loaded (questBooks={}, poseHotkeysEnabled={}, autoReadDroppedBooks={}, dropReadingHand={})",
            out.questEvents,
            out.poseHotkeysEnabled,
            out.autoReadDroppedBooks,
            out.dropReadingHandLeft ? "left" : "right");
    }
}
