#include "PCH.h"

#include "Logging.h"

#include <ShlObj.h>
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

namespace immersive_reading::log
{
    namespace
    {
        struct LogConfig
        {
            enum class Verbosity
            {
                Warning,
                Info,
                Debug
            };

            Verbosity verbosity{Verbosity::Warning};
            std::unordered_set<std::string> include_tags;
            std::unordered_set<std::string> exclude_tags;
        };

        struct ConfigIssue
        {
            std::size_t line = 0;
            std::string message;
        };

        struct ConfigLoadResult
        {
            LogConfig config;
            std::vector<ConfigIssue> issues;
            bool found = false;
        };

        LogConfig g_config{};

        std::string Trim(std::string_view input)
        {
            auto start = input.find_first_not_of(" \t\r\n");
            if (start == std::string_view::npos) {
                return {};
            }
            auto end = input.find_last_not_of(" \t\r\n");
            return std::string(input.substr(start, end - start + 1));
        }

        std::string ToUpper(std::string_view input)
        {
            std::string result(input);
            std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) {
                return static_cast<char>(std::toupper(ch));
            });
            return result;
        }

        std::string ToLower(std::string_view input)
        {
            std::string result(input);
            std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            return result;
        }

        std::string NormalizePathForLog(std::string path)
        {
            if (path.empty()) {
                return path;
            }

            std::replace(path.begin(), path.end(), '\\', '/');

            std::string lower = ToLower(path);
            std::size_t cut = std::string::npos;

            if (lower.rfind("data/", 0) == 0) {
                cut = 5;
            } else if (lower.rfind("/data/", 0) == 0) {
                cut = 6;
            } else if (const auto pos = lower.find("/data/"); pos != std::string::npos) {
                cut = pos + 6;
            }

            if (cut == std::string::npos) {
                constexpr std::string_view roots[] = {
                    "textures/",
                    "meshes/",
                    "interface/",
                    "scripts/",
                    "sound/",
                    "skse/",
                };

                std::size_t best = std::string::npos;
                for (auto root : roots) {
                    if (const auto pos = lower.find(std::string(root)); pos != std::string::npos) {
                        if (best == std::string::npos || pos < best) {
                            best = pos;
                        }
                    }
                }
                cut = best;
            }

            if (cut != std::string::npos && cut < path.size()) {
                path.erase(0, cut);
            }

            while (!path.empty() && (path.front() == '/' || path.front() == '\\')) {
                path.erase(path.begin());
            }

            return path;
        }

        std::vector<std::string> SplitList(std::string_view input)
        {
            std::vector<std::string> result;
            std::size_t start = 0;
            while (start < input.size()) {
                auto end = input.find(',', start);
                if (end == std::string_view::npos) {
                    end = input.size();
                }
                auto token = Trim(input.substr(start, end - start));
                if (!token.empty()) {
                    result.push_back(token);
                }
                if (end == input.size()) {
                    break;
                }
                start = end + 1;
            }
            return result;
        }

        std::optional<LogConfig::Verbosity> ParseLevel(std::string_view value)
        {
            auto normalized = ToUpper(Trim(value));
            if (normalized == "TRACE") {
                return LogConfig::Verbosity::Debug;
            }
            if (normalized == "DEBUG") {
                return LogConfig::Verbosity::Debug;
            }
            if (normalized == "INFO") {
                return LogConfig::Verbosity::Info;
            }
            if (normalized == "WARN" || normalized == "WARNING") {
                return LogConfig::Verbosity::Warning;
            }
            if (normalized == "ERROR" || normalized == "ERR") {
                return LogConfig::Verbosity::Warning;
            }
            return std::nullopt;
        }

        const char* VerbosityToString(LogConfig::Verbosity verbosity)
        {
            switch (verbosity) {
            case LogConfig::Verbosity::Warning:
                return "warning";
            case LogConfig::Verbosity::Info:
                return "info";
            case LogConfig::Verbosity::Debug:
                return "debug";
            default:
                return "warning";
            }
        }

        std::filesystem::path GetConfigPath()
        {
            return std::filesystem::path("Data") / "SKSE" / "Plugins" / "ImmersiveReading.ini";
        }

        std::string JoinTags(const std::unordered_set<std::string>& tags)
        {
            if (tags.empty()) {
                return "none";
            }
            std::vector<std::string> ordered(tags.begin(), tags.end());
            std::sort(ordered.begin(), ordered.end());
            std::string result;
            for (std::size_t i = 0; i < ordered.size(); ++i) {
                if (i > 0) {
                    result += ",";
                }
                result += ordered[i];
            }
            return result;
        }

        std::string GetRuntimeName()
        {
            if (REL::Module::IsVR()) {
                return "Skyrim VR";
            }
            if (REL::Module::IsAE()) {
                return "Skyrim AE";
            }
            return "Skyrim SE";
        }

        std::string FormatSKSEVersion(std::uint32_t rawVersion)
        {
            const auto major = static_cast<std::uint8_t>((rawVersion >> 24) & 0xFF);
            const auto minor = static_cast<std::uint8_t>((rawVersion >> 16) & 0xFF);
            const auto patch = static_cast<std::uint8_t>((rawVersion >> 8) & 0xFF);
            const auto build = static_cast<std::uint8_t>(rawVersion & 0xFF);

            return fmt::format("{}.{}.{}.{}", major, minor, patch, build);
        }

        std::filesystem::path ResolveLogPath()
        {
            constexpr const char* kLogName = "ImmersiveReading.log";
            std::filesystem::path logPath;

            PWSTR docs = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)) && docs) {
                std::filesystem::path p(docs);
                CoTaskMemFree(docs);

                p /= "My Games";
                p /= (REL::Module::IsVR() ? "Skyrim VR" : "Skyrim Special Edition");
                p /= "SKSE";

                std::error_code ec;
                std::filesystem::create_directories(p, ec);
                if (std::filesystem::exists(p)) {
                    logPath = p / kLogName;
                }
            }

            if (logPath.empty()) {
                if (auto d = SKSE::log::log_directory()) {
                    logPath = *d / kLogName;
                } else {
                    SKSE::stl::report_and_fail("Failed to resolve log directory"sv);
                }
            }

            std::error_code ec;
            std::filesystem::create_directories(logPath.parent_path(), ec);
            return logPath;
        }

        ConfigLoadResult LoadConfig(const std::filesystem::path& path)
        {
            ConfigLoadResult result;
            std::ifstream file(path);
            if (!file.is_open()) {
                return result;
            }

            result.found = true;
            std::string line;
            std::size_t lineIndex = 0;
            while (std::getline(file, line)) {
                ++lineIndex;
                auto trimmed = Trim(line);
                if (trimmed.empty()) {
                    continue;
                }
                auto firstChar = trimmed.front();
                if (firstChar == ';' || firstChar == '#') {
                    continue;
                }
                if (trimmed.front() == '[' && trimmed.back() == ']') {
                    continue;
                }
                auto separator = trimmed.find('=');
                if (separator == std::string::npos) {
                    continue;
                }
                auto key = ToUpper(Trim(trimmed.substr(0, separator)));
                auto value = Trim(trimmed.substr(separator + 1));
                if (key == "LOGLEVEL") {
                    auto parsed = ParseLevel(value);
                    if (!parsed) {
                        result.issues.push_back({lineIndex, "Invalid LogLevel value"});
                        continue;
                    }
                    result.config.verbosity = *parsed;
                } else if (key == "LOGINCLUDETAGS") {
                    for (const auto& tag : SplitList(value)) {
                        result.config.include_tags.insert(detail::NormalizeTag(tag));
                    }
                } else if (key == "LOGEXCLUDETAGS") {
                    for (const auto& tag : SplitList(value)) {
                        result.config.exclude_tags.insert(detail::NormalizeTag(tag));
                    }
                }
            }

            return result;
        }

        bool IsTagAllowed(std::string_view tag)
        {
            if (!g_config.include_tags.empty()) {
                return g_config.include_tags.find(std::string(tag)) != g_config.include_tags.end();
            }
            if (!g_config.exclude_tags.empty()) {
                return g_config.exclude_tags.find(std::string(tag)) == g_config.exclude_tags.end();
            }
            return true;
        }
    }

    std::string detail::NormalizeTag(std::string_view tag)
    {
        auto trimmed = Trim(tag);
        if (trimmed.empty()) {
            return "[GENERAL]";
        }
        std::string result = trimmed;
        if (result.front() != '[' || result.back() != ']') {
            result = fmt::format("[{}]", result);
        }
        return ToUpper(result);
    }

    bool detail::ShouldLog(spdlog::level::level_enum level, std::string_view tag)
    {
        if (level >= spdlog::level::warn) {
            return true;
        }
        if (!IsTagAllowed(tag)) {
            return false;
        }
        switch (g_config.verbosity) {
        case LogConfig::Verbosity::Warning:
            return false;
        case LogConfig::Verbosity::Info:
            return level >= spdlog::level::info;
        case LogConfig::Verbosity::Debug:
            return level >= spdlog::level::debug;
        default:
            return false;
        }
    }

    void detail::LogMessage(spdlog::level::level_enum level, std::string_view tag, std::string_view message)
    {
        spdlog::log(level, "{} {}", tag, message);
    }

    void Initialize(const SKSE::LoadInterface* skse)
    {
        auto logPath = ResolveLogPath();
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
        auto logger = std::make_shared<spdlog::logger>("global", std::move(sink));
        spdlog::set_default_logger(std::move(logger));
        spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
        spdlog::set_level(spdlog::level::trace);
        spdlog::flush_on(spdlog::level::info);

        auto configPath = GetConfigPath();
        auto configResult = LoadConfig(configPath);
        g_config = configResult.config;

        Debug("LOG", "Log level: {}", VerbosityToString(g_config.verbosity));
        if (!g_config.include_tags.empty()) {
            Debug("LOG", "Log include tags: {}", JoinTags(g_config.include_tags));
        }
        if (!g_config.exclude_tags.empty()) {
            Debug("LOG", "Log exclude tags: {}", JoinTags(g_config.exclude_tags));
        }

        if (skse) {
            Debug("LOG", "{} {}", GetRuntimeName(), std::to_string(skse->RuntimeVersion()));
            Debug("LOG", "SKSE {}", FormatSKSEVersion(skse->SKSEVersion()));
        }

        spdlog::default_logger()->flush();
    }

    std::string RelativePathForLog(const std::filesystem::path& path)
    {
        return NormalizePathForLog(path.generic_string());
    }

    std::string RelativePathForLog(const std::string& path)
    {
        return NormalizePathForLog(path);
    }

    std::string RelativePathForLog(std::string_view path)
    {
        return NormalizePathForLog(std::string(path));
    }
}
