#pragma once

#include "PCH.h"

#include "pagegen_spell.h"

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace immersive_reading
{
    class SpellIncantationDb
    {
    public:
        static SpellIncantationDb& GetSingleton();

        void EnsureInitialized(const std::filesystem::path& dataDir);
        std::size_t GetLoadedFilesCount() const;
        std::size_t GetEntriesCount() const;

        std::optional<ir::pagegen::SpellText> FindByEditorId(std::string_view editorId) const;
        std::optional<ir::pagegen::SpellText> FindByFormId(RE::FormID formID) const;
        std::optional<ir::pagegen::SpellText> FindByEditorIdOrFormId(
            std::string_view editorId,
            RE::FormID formID) const;

    private:
        void LoadFromDataDir(const std::filesystem::path& dataDir);

        static std::wstring NormalizeKey(std::wstring_view key);

        mutable std::mutex mutex_;
        std::filesystem::path loadedDataDir_;
        bool initialized_{ false };
        std::size_t loadedFilesCount_{ 0 };
        std::unordered_map<std::wstring, ir::pagegen::SpellText> incantations_;
    };
}
