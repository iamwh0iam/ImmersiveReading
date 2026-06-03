#include "PCH.h"

#include "SpellIncantationDb.h"

#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <fstream>
#include <optional>
#include <string>

namespace immersive_reading
{
    namespace
    {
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

        std::wstring TrimWide(std::wstring_view text)
        {
            std::size_t start = 0;
            std::size_t end = text.size();

            while (start < end && std::iswspace(text[start])) {
                ++start;
            }
            while (end > start && std::iswspace(text[end - 1])) {
                --end;
            }

            return std::wstring(text.substr(start, end - start));
        }

        std::wstring StripTagsWide(std::wstring_view text)
        {
            std::wstring out;
            out.reserve(text.size());
            bool inTag = false;
            for (wchar_t ch : text) {
                if (ch == L'<') {
                    inTag = true;
                    continue;
                }
                if (ch == L'>') {
                    inTag = false;
                    continue;
                }
                if (!inTag) {
                    out.push_back(ch);
                }
            }
            return out;
        }

        bool IsHexChar(wchar_t ch)
        {
            return (ch >= L'0' && ch <= L'9') ||
                (ch >= L'a' && ch <= L'f') ||
                (ch >= L'A' && ch <= L'F');
        }

        std::wstring NormalizeKeyInternal(std::wstring_view key)
        {
            std::wstring trimmed = TrimWide(key);
            if (trimmed.size() >= 2 && trimmed[0] == L'0' && (trimmed[1] == L'x' || trimmed[1] == L'X')) {
                trimmed = TrimWide(trimmed.substr(2));
            }

            std::wstring lower;
            lower.reserve(trimmed.size());
            for (wchar_t ch : trimmed) {
                lower.push_back(static_cast<wchar_t>(std::towlower(ch)));
            }

            const bool allHex = !lower.empty() && std::all_of(lower.begin(), lower.end(), IsHexChar);
            if (allHex && lower.size() < 8) {
                lower.insert(lower.begin(), 8 - lower.size(), L'0');
            }

            return lower;
        }

        std::optional<std::pair<std::wstring, std::wstring>> ParseIncantationLine(const std::wstring& line)
        {
            const auto trimmed = TrimWide(line);
            if (trimmed.empty()) {
                return std::nullopt;
            }
            if (trimmed[0] == L'#' || trimmed[0] == L';') {
                return std::nullopt;
            }

            const auto firstSep = trimmed.find(L'|');
            if (firstSep == std::wstring::npos) {
                return std::nullopt;
            }

            std::wstring key = TrimWide(trimmed.substr(0, firstSep));
            const auto secondSep = trimmed.find(L'|', firstSep + 1);
            const auto valueEnd = (secondSep == std::wstring::npos) ? trimmed.size() : secondSep;
            std::wstring value = TrimWide(trimmed.substr(firstSep + 1, valueEnd - firstSep - 1));

            if (key.empty() || value.empty()) {
                return std::nullopt;
            }

            return std::make_pair(std::move(key), std::move(value));
        }

        std::wstring ExtractFormIdFromComment(std::wstring_view line)
        {
            const auto pos = line.find(L"[FormID:");
            if (pos == std::wstring_view::npos) {
                return {};
            }

            auto tail = line.substr(pos + 8);
            const auto end = tail.find(L']');
            if (end == std::wstring_view::npos) {
                return {};
            }

            return NormalizeKeyInternal(tail.substr(0, end));
        }

        std::wstring ToFormIdHex(RE::FormID formID)
        {
            wchar_t buf[16]{};
            std::swprintf(buf, sizeof(buf) / sizeof(wchar_t), L"%08X", formID);
            return std::wstring(buf);
        }
    }

    SpellIncantationDb& SpellIncantationDb::GetSingleton()
    {
        static SpellIncantationDb instance;
        return instance;
    }

    void SpellIncantationDb::EnsureInitialized(const std::filesystem::path& dataDir)
    {
        std::lock_guard lock(mutex_);
        if (initialized_ && loadedDataDir_ == dataDir) {
            return;
        }
        LoadFromDataDir(dataDir);
        loadedDataDir_ = dataDir;
        initialized_ = true;
    }

    std::size_t SpellIncantationDb::GetLoadedFilesCount() const
    {
        std::lock_guard lock(mutex_);
        return loadedFilesCount_;
    }

    std::size_t SpellIncantationDb::GetEntriesCount() const
    {
        std::lock_guard lock(mutex_);
        return incantations_.size();
    }

    std::optional<ir::pagegen::SpellText> SpellIncantationDb::FindByEditorId(std::string_view editorId) const
    {
        const std::wstring key = NormalizeKey(Utf8ToWide(editorId));
        if (key.empty()) {
            return std::nullopt;
        }

        std::lock_guard lock(mutex_);
        const auto it = incantations_.find(key);
        if (it == incantations_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::optional<ir::pagegen::SpellText> SpellIncantationDb::FindByFormId(RE::FormID formID) const
    {
        if (formID == 0) {
            return std::nullopt;
        }

        const std::wstring key = NormalizeKey(ToFormIdHex(formID));
        if (key.empty()) {
            return std::nullopt;
        }

        std::lock_guard lock(mutex_);
        const auto it = incantations_.find(key);
        if (it == incantations_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::optional<ir::pagegen::SpellText> SpellIncantationDb::FindByEditorIdOrFormId(
        std::string_view editorId,
        RE::FormID formID) const
    {
        if (auto byEditor = FindByEditorId(editorId)) {
            return byEditor;
        }
        return FindByFormId(formID);
    }

    std::wstring SpellIncantationDb::NormalizeKey(std::wstring_view key)
    {
        return NormalizeKeyInternal(key);
    }

    void SpellIncantationDb::LoadFromDataDir(const std::filesystem::path& dataDir)
    {
        incantations_.clear();
        loadedFilesCount_ = 0;
        if (dataDir.empty()) {
            return;
        }

        std::error_code ec;
        if (!std::filesystem::exists(dataDir, ec)) {
            return;
        }

        for (const auto& entry : std::filesystem::directory_iterator(dataDir, ec)) {
            if (ec) {
                break;
            }
            if (!entry.is_regular_file()) {
                continue;
            }

            const auto& path = entry.path();
            auto filename = path.filename().wstring();
            if (filename.size() < 8) {
                continue;
            }

            std::wstring lower;
            lower.reserve(filename.size());
            for (wchar_t ch : filename) {
                lower.push_back(static_cast<wchar_t>(std::towlower(ch)));
            }

            if (lower.size() < 8 || lower.substr(lower.size() - 8) != L"desc.ini") {
                continue;
            }

            std::wifstream file(path);
            if (!file.is_open()) {
                continue;
            }

            ++loadedFilesCount_;

            std::wstring line;
            bool firstLine = true;
            std::wstring pendingFormId;

            while (std::getline(file, line)) {
                if (firstLine) {
                    firstLine = false;
                    if (!line.empty() && line[0] == 0xFEFF) {
                        line.erase(0, 1);
                    }
                }

                const auto trimmed = TrimWide(line);
                if (!trimmed.empty() && (trimmed[0] == L'#' || trimmed[0] == L';')) {
                    const auto formId = ExtractFormIdFromComment(trimmed);
                    if (!formId.empty()) {
                        pendingFormId = formId;
                    }
                    continue;
                }

                const auto parsed = ParseIncantationLine(line);
                if (!parsed) {
                    continue;
                }

                auto [key, value] = *parsed;
                ir::pagegen::SpellText text;

                const auto firstQuote = value.find(L'"');
                if (firstQuote != std::wstring::npos) {
                    const auto secondQuote = value.find(L'"', firstQuote + 1);
                    if (secondQuote != std::wstring::npos) {
                        const auto scriptPart = value.substr(firstQuote, secondQuote - firstQuote + 1);
                        text.incantationText = TrimWide(scriptPart);
                        text.incantationScript = TrimWide(StripTagsWide(value.substr(0, firstQuote)));
                    } else {
                        text.incantationScript = TrimWide(StripTagsWide(value));
                    }
                } else {
                    text.incantationScript = TrimWide(StripTagsWide(value));
                }

                if (text.incantationText.empty()) {
                    text.incantationText = text.incantationScript;
                }

                const auto normalizedKey = NormalizeKey(key);
                if (!normalizedKey.empty()) {
                    incantations_.insert_or_assign(normalizedKey, text);
                }
                if (!pendingFormId.empty() && pendingFormId != normalizedKey) {
                    incantations_.insert_or_assign(pendingFormId, text);
                }
                pendingFormId.clear();
            }
        }
    }
}
