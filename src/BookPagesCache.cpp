#include "PCH.h"

#include "BookPagesCache.h"

#include "Logging.h"

namespace
{
    bool IsStartupCacheDirectory(const std::filesystem::directory_entry& entry)
    {
        std::error_code ec;
        if (!entry.is_directory(ec) || ec) {
            return false;
        }

        const auto page1 = entry.path() / L"page1.dds";
        return std::filesystem::exists(page1, ec) && !ec;
    }
}

namespace immersive_reading
{
    BookPagesCache::BookPagesCache(std::size_t capacity)
        : capacity_(capacity)
    {}

    void BookPagesCache::SetCapacity(std::size_t capacity)
    {
        std::scoped_lock lock(mutex_);
        capacity_ = capacity;
        EvictIfNeeded();
    }

    void BookPagesCache::SetDataDirectory(std::filesystem::path dataDir)
    {
        std::scoped_lock lock(mutex_);
        dataDir_ = std::move(dataDir);
    }

    bool BookPagesCache::TryGet(RE::FormID formId,
        const std::filesystem::path& dataDir,
        BookPagesEntry& outEntry)
    {
        std::scoped_lock lock(mutex_);
        const auto it = entries_.find(formId);
        if (it == entries_.end()) {
            return false;
        }

        if (!IsEntryValid(it->second, dataDir)) {
            log::Debug("CACHE", "Cache invalid for form=0x{:08X}", formId);
            lru_.erase(lru_pos_[formId]);
            lru_pos_.erase(formId);
            entries_.erase(it);
            return false;
        }

        it->second.lastUsed = std::chrono::steady_clock::now();
        outEntry = it->second;
        Touch(formId);
        return true;
    }

    void BookPagesCache::Put(RE::FormID formId, const BookPagesEntry& entry)
    {
        std::scoped_lock lock(mutex_);
        entries_[formId] = entry;
        entries_[formId].lastUsed = std::chrono::steady_clock::now();
        Touch(formId);
        EvictIfNeeded();
    }

    void BookPagesCache::Clear()
    {
        std::scoped_lock lock(mutex_);
        for (const auto& entry : entries_) {
            RemoveEntryFiles(entry.second);
        }
        entries_.clear();
        lru_.clear();
        lru_pos_.clear();
    }

    void BookPagesCache::Touch(RE::FormID formId)
    {
        auto posIt = lru_pos_.find(formId);
        if (posIt != lru_pos_.end()) {
            lru_.erase(posIt->second);
        }
        lru_.push_front(formId);
        lru_pos_[formId] = lru_.begin();
    }

    void BookPagesCache::EvictIfNeeded()
    {
        while (entries_.size() > capacity_ && !lru_.empty()) {
            const auto evictId = lru_.back();
            lru_.pop_back();
            lru_pos_.erase(evictId);
            const auto it = entries_.find(evictId);
            if (it != entries_.end()) {
                RemoveEntryFiles(it->second);
                entries_.erase(it);
            }
            log::Debug("CACHE", "Cache evicted form=0x{:08X}", evictId);
        }
    }

    bool BookPagesCache::IsEntryValid(const BookPagesEntry& entry,
        const std::filesystem::path& dataDir) const
    {
        if (entry.totalPages == 0) {
            return true;
        }
        if (entry.relDir.empty()) {
            return false;
        }

        const auto full = dataDir / entry.relDir / L"page1.dds";
        std::error_code ec;
        return std::filesystem::exists(full, ec) && !ec;
    }

    void BookPagesCache::RemoveEntryFiles(const BookPagesEntry& entry)
    {
        if (dataDir_.empty()) {
            return;
        }
        if (entry.relDir.empty()) {
            return;
        }

        const auto fullDir = dataDir_ / entry.relDir;
        std::error_code ec;
        std::filesystem::remove_all(fullDir, ec);
        if (ec) {
            log::Warn("CACHE", "Failed to remove page dir '{}' err={}",
                log::RelativePathForLog(fullDir), ec.message());
        } else {
            log::Debug("CACHE", "Removed page dir '{}'", log::RelativePathForLog(fullDir));
        }
    }

    void BookPagesCache::PurgeOrphanedDiskFolders()
    {
        std::scoped_lock lock(mutex_);
        if (dataDir_.empty()) {
            return;
        }

        const auto cacheRoot = dataDir_ / L"textures" / L"ImmersiveReading" / L"clutter" / L"books";
        std::error_code ec;
        if (!std::filesystem::exists(cacheRoot, ec)) {
            return;
        }

        std::vector<std::filesystem::path> dirs;
        std::size_t skipped = 0;

        for (const auto& entry : std::filesystem::directory_iterator(cacheRoot, ec)) {
            if (ec) {
                log::Warn("CACHE", "Startup reset aborted while scanning '{}' err={}",
                    log::RelativePathForLog(cacheRoot), ec.message());
                break;
            }
            if (IsStartupCacheDirectory(entry)) {
                dirs.push_back(entry.path());
            } else {
                ++skipped;
            }
        }

        if (dirs.empty()) {
            log::Debug("CACHE", "Startup reset: no cache dirs found under '{}' (skipped={})",
                log::RelativePathForLog(cacheRoot), skipped);
            return;
        }

        std::size_t removed = 0;
        std::size_t failed = 0;
        for (const auto& dir : dirs) {
            std::error_code rmEc;
            std::filesystem::remove_all(dir, rmEc);
            if (rmEc) {
                ++failed;
                log::Warn("CACHE", "Startup reset failed '{}' err={}",
                    log::RelativePathForLog(dir), rmEc.message());
            } else {
                ++removed;
                log::Debug("CACHE", "Startup reset removed '{}'", log::RelativePathForLog(dir));
            }
        }
        log::Debug("CACHE", "Startup reset: found={}, removed={}, failed={}, skippedNonCache={} under '{}'",
            dirs.size(), removed, failed, skipped, log::RelativePathForLog(cacheRoot));
    }
}
