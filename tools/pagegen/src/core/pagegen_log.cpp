#include "pagegen_log.h"

#include <Windows.h>

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>

namespace ir::pagegen::log {

namespace {
    std::mutex g_mutex;
    Level g_level = Level::Info;
    std::ofstream g_file;
    LogCallback g_callback;

    int LevelRank(Level level)
    {
        return static_cast<int>(level);
    }

    const char* LevelName(Level level)
    {
        switch (level) {
        case Level::Trace:
            return "TRACE";
        case Level::Debug:
            return "DEBUG";
        case Level::Info:
            return "INFO";
        case Level::Warn:
            return "WARN";
        case Level::Error:
            return "ERROR";
        case Level::Off:
        default:
            return "OFF";
        }
    }

    std::string TimestampNow()
    {
        using clock = std::chrono::system_clock;
        const auto now = clock::now();
        std::time_t t = clock::to_time_t(now);
        std::tm tm{};
        localtime_s(&tm, &t);

        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
            tm.tm_hour, tm.tm_min, tm.tm_sec);
        return std::string(buf);
    }

    std::string WideToUtf8(std::wstring_view w)
    {
        if (w.empty()) {
            return {};
        }
        const int len = ::WideCharToMultiByte(CP_UTF8, 0, w.data(),
            static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (len <= 0) {
            return {};
        }
        std::string out(static_cast<size_t>(len), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
            out.data(), len, nullptr, nullptr);
        return out;
    }

    void WriteLine(Level level, std::string_view tag, std::string_view message)
    {
        if (g_callback) {
            g_callback(level, tag, message);
            return;
        }

        std::ostringstream line;
        line << TimestampNow() << " [" << LevelName(level) << "]";
        if (!tag.empty()) {
            line << "[" << tag << "]";
        }
        line << " " << message;

        const std::string text = line.str();
        if (level >= Level::Warn) {
            std::cerr << text << "\n";
        } else {
            std::cout << text << "\n";
        }

        if (g_file.is_open()) {
            g_file << text << "\n";
            g_file.flush();
        }
    }
}

void SetLevel(Level level)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_level = level;
}

void SetLogFile(const std::wstring& path)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file.is_open()) {
        g_file.close();
    }
    if (!path.empty()) {
        g_file.open(std::filesystem::path(path), std::ios::out | std::ios::app);
    }
}

void ClearLogFile()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file.is_open()) {
        g_file.close();
    }
}

void SetCallback(LogCallback callback)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_callback = std::move(callback);
}

void Log(Level level, std::string_view tag, std::string_view message)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_level == Level::Off) {
        return;
    }
    if (LevelRank(level) < LevelRank(g_level)) {
        return;
    }
    WriteLine(level, tag, message);
}

void LogW(Level level, std::string_view tag, std::wstring_view message)
{
    Log(level, tag, WideToUtf8(message));
}

}
