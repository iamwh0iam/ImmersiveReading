#pragma once

#include "PCH.h"

#include <chrono>
#include <filesystem>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>

namespace immersive_reading
{
    struct BookPagesEntry
    {
        std::string edidKey;
        std::size_t totalPages = 0;
        std::filesystem::path relDir;
        std::chrono::steady_clock::time_point lastUsed{};
    };

    class BookPagesCache
    {
    public:
        explicit BookPagesCache(std::size_t capacity = 8);

        void SetCapacity(std::size_t capacity);
        void SetDataDirectory(std::filesystem::path dataDir);
        void PurgeOrphanedDiskFolders();

        bool TryGet(RE::FormID formId,
            const std::filesystem::path& dataDir,
            BookPagesEntry& outEntry);
        void Put(RE::FormID formId, const BookPagesEntry& entry);
        void Clear();

    private:
        void Touch(RE::FormID formId);
        void EvictIfNeeded();
        bool IsEntryValid(const BookPagesEntry& entry, const std::filesystem::path& dataDir) const;
        void RemoveEntryFiles(const BookPagesEntry& entry);

        std::size_t capacity_ = 8;
        std::unordered_map<RE::FormID, BookPagesEntry> entries_;
        std::list<RE::FormID> lru_;
        std::unordered_map<RE::FormID, std::list<RE::FormID>::iterator> lru_pos_;
        std::mutex mutex_;
        std::filesystem::path dataDir_{};
    };
}