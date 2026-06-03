#pragma once

#include <fmt/format.h>
#include <spdlog/common.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace immersive_reading::log
{
    void Initialize(const SKSE::LoadInterface* skse);
    std::string RelativePathForLog(const std::filesystem::path& path);
    std::string RelativePathForLog(const std::string& path);
    std::string RelativePathForLog(std::string_view path);

    namespace detail
    {
        std::string NormalizeTag(std::string_view tag);
        bool ShouldLog(spdlog::level::level_enum level, std::string_view tag);
        void LogMessage(spdlog::level::level_enum level, std::string_view tag, std::string_view message);
    }

    template <class... Args>
    void Log(spdlog::level::level_enum level, std::string_view tag, fmt::format_string<Args...> fmt, Args&&... args)
    {
        auto normalized = detail::NormalizeTag(tag);
        if (!detail::ShouldLog(level, normalized)) {
            return;
        }
        auto message = fmt::format(fmt, std::forward<Args>(args)...);
        detail::LogMessage(level, normalized, message);
    }

    template <class... Args>
    void Trace(std::string_view tag, fmt::format_string<Args...> fmt, Args&&... args)
    {
        Log(spdlog::level::trace, tag, fmt, std::forward<Args>(args)...);
    }

    template <class... Args>
    void Debug(std::string_view tag, fmt::format_string<Args...> fmt, Args&&... args)
    {
        Log(spdlog::level::debug, tag, fmt, std::forward<Args>(args)...);
    }

    template <class... Args>
    void Info(std::string_view tag, fmt::format_string<Args...> fmt, Args&&... args)
    {
        Log(spdlog::level::info, tag, fmt, std::forward<Args>(args)...);
    }

    template <class... Args>
    void Warn(std::string_view tag, fmt::format_string<Args...> fmt, Args&&... args)
    {
        Log(spdlog::level::warn, tag, fmt, std::forward<Args>(args)...);
    }

    template <class... Args>
    void Error(std::string_view tag, fmt::format_string<Args...> fmt, Args&&... args)
    {
        Log(spdlog::level::err, tag, fmt, std::forward<Args>(args)...);
    }
}
