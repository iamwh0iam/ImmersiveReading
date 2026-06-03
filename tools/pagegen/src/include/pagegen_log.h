#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace ir::pagegen::log {

enum class Level
{
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
    Off = 5,
};

using LogCallback = std::function<void(Level level, std::string_view tag, std::string_view message)>;

void SetLevel(Level level);
void SetLogFile(const std::wstring& path);
void ClearLogFile();
void SetCallback(LogCallback callback);

void Log(Level level, std::string_view tag, std::string_view message);
void LogW(Level level, std::string_view tag, std::wstring_view message);

inline void Trace(std::string_view tag, std::string_view message)
{
    Log(Level::Trace, tag, message);
}

inline void Debug(std::string_view tag, std::string_view message)
{
    Log(Level::Debug, tag, message);
}

inline void Info(std::string_view tag, std::string_view message)
{
    Log(Level::Info, tag, message);
}

inline void Warn(std::string_view tag, std::string_view message)
{
    Log(Level::Warn, tag, message);
}

inline void Error(std::string_view tag, std::string_view message)
{
    Log(Level::Error, tag, message);
}

inline void TraceW(std::string_view tag, std::wstring_view message)
{
    LogW(Level::Trace, tag, message);
}

inline void DebugW(std::string_view tag, std::wstring_view message)
{
    LogW(Level::Debug, tag, message);
}

inline void InfoW(std::string_view tag, std::wstring_view message)
{
    LogW(Level::Info, tag, message);
}

inline void WarnW(std::string_view tag, std::wstring_view message)
{
    LogW(Level::Warn, tag, message);
}

inline void ErrorW(std::string_view tag, std::wstring_view message)
{
    LogW(Level::Error, tag, message);
}

}
