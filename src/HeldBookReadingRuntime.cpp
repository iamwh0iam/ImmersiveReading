#include "PCH.h"

#include "HeldBookReadingRuntime.h"

#include "Logging.h"
#include "PageGenConfig.h"
#include "HiggsAdapter.h"
#include "SwipeDetector.h"

#include "higgsinterface001.h"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>

namespace immersive_reading
{
    namespace
    {
        constexpr const char* kBasePagePath = "textures\\ImmersiveReading\\page.dds";
        constexpr const char* kPagesDirBase = "textures\\ImmersiveReading\\pages\\";
        constexpr std::string_view kVrikOpenFingersEvent = "IR_VRIK_OpenFingers";
        constexpr std::string_view kVrikCloseFingersEvent = "IR_VRIK_CloseFingers";
        constexpr std::string_view kVrikRestoreFingersEvent = "IR_VRIK_RestoreFingers";
        constexpr std::string_view kBookOpenedCompletedEvent = "IR_BookOpenedCompleted";
        constexpr std::string_view kEnableBookEvent = "IR_EnableBook";
        constexpr std::string_view kDisableBookEvent = "IR_DisableBook";
        constexpr float kHapticPulseSeconds = 0.003f;
        constexpr float kTriggerThresholdDefault = 0.20f;
        constexpr float kTriggerThresholdProxy = 0.55f;
        constexpr std::uint32_t kQueuedInitialSpreadMaxTicks = 300;
        constexpr std::uint32_t kPoseHotkeys[] = {
            VK_NUMPAD0,
            VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3,
            VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6,
            0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
            VK_NUMPAD7, VK_NUMPAD9, VK_NUMPAD8
        };
        std::string WideToUtf8(std::wstring_view wide)
        {
            if (wide.empty()) {
                return {};
            }
            const int len = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            if (len <= 0) {
                return {};
            }
            std::string result(static_cast<std::size_t>(len), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                static_cast<int>(wide.size()), result.data(), len, nullptr, nullptr);
            return result;
        }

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

        std::string BuildFingerRangeCsv(const std::array<float, 10>& values)
        {
            std::ostringstream ss;
            ss.setf(std::ios::fixed, std::ios::floatfield);
            ss << std::setprecision(3);
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (i > 0) {
                    ss << ',';
                }
                ss << values[i];
            }
            return ss.str();
        }

        bool WriteUtf8TextFile(const std::filesystem::path& filePath, const std::string& content)
        {
            std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                return false;
            }
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            return out.good();
        }

        void SendModEvent(std::string_view eventName, RE::TESForm* sender, float numArg, std::string_view strArg = "")
        {
            auto* source = SKSE::GetModCallbackEventSource();
            if (!source) {
                log::Warn("EVENTS", "ModCallbackEventSource missing; cannot send '{}'", eventName);
                return;
            }

            const RE::BSFixedString ev{ eventName.data() };
            const RE::BSFixedString arg{ strArg.data() };
            SKSE::ModCallbackEvent event{ ev, arg, numArg, sender };
            source->SendEvent(&event);
        }

        const char* HandToString(bool left)
        {
            return left ? "left" : "right";
        }

        bool EndsWithInsensitive(std::string_view text, std::string_view suffix)
        {
            if (suffix.size() > text.size()) {
                return false;
            }
            const auto offset = text.size() - suffix.size();
            for (std::size_t i = 0; i < suffix.size(); ++i) {
                const auto a = static_cast<char>(std::tolower(static_cast<unsigned char>(text[offset + i])));
                const auto b = static_cast<char>(std::tolower(static_cast<unsigned char>(suffix[i])));
                if (a != b) {
                    return false;
                }
            }
            return true;
        }

        std::optional<std::string> TryNormalizeNoteSmallTexture(std::string_view path)
        {
            constexpr std::string_view kSmallSuffix = "small.dds";
            if (!EndsWithInsensitive(path, kSmallSuffix)) {
                return std::nullopt;
            }
            if (path.size() < 9) {
                return std::nullopt;
            }

            std::string normalized(path);
            const std::size_t ddsPos = normalized.size() - 4;
            if (ddsPos < 5) {
                return std::nullopt;
            }
            normalized.erase(ddsPos - 5, 5);
            return normalized;
        }

        std::optional<std::string> TryBuildNormalTexturePath(std::string_view diffusePath)
        {
            constexpr std::string_view kDdsSuffix = ".dds";
            if (!EndsWithInsensitive(diffusePath, kDdsSuffix)) {
                return std::nullopt;
            }

            std::string normalPath(diffusePath);
            normalPath.insert(normalPath.size() - kDdsSuffix.size(), "_n");
            return normalPath;
        }

        std::string CanonicalizeTexturePathForEngine(std::string path)
        {
            std::replace(path.begin(), path.end(), '/', '\\');

            constexpr std::string_view kDataPrefix = "data\\";
            if (path.size() >= kDataPrefix.size() &&
                EndsWithInsensitive(std::string_view(path).substr(0, kDataPrefix.size()), kDataPrefix)) {
                path.erase(0, kDataPrefix.size());
            }

            if (!path.empty() && (path.front() == '\\' || path.front() == '/')) {
                path.erase(0, 1);
            }

            std::string lower = path;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const std::string needle = "\\data\\";
            if (const auto pos = lower.find(needle); pos != std::string::npos) {
                path.erase(0, pos + needle.size());
            }

            return path;
        }

    }

    HeldBookReadingRuntime::HeldBookReadingRuntime()
        : textureManager_(bookState_, kBasePagePath, kPagesDirBase)
        , textureApplier_(nullptr)
        , flipController_(
            bookState_,
            textureManager_,
            [this](std::string_view evt) {
                if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                    const RE::BSFixedString ev{ evt.data() };
                    player->NotifyAnimationGraph(ev);
                    log::Info("PROXY", "Proxy anim event '{}' sent via player", evt);
                    if (evt == "Open") {
                        const bool isLeft = GetActiveHandLeft();
                        ModelType modelType = ModelType::BookStandard;
                        if (activeInfo_) {
                            modelType = activeInfo_->modelType;
                        }
                        const auto openRangeCsv = BuildFingerRangeCsv(
                            proxyController_.GetVrikFingerRange(modelType, isLeft, true));
                        std::thread([this, isLeft, openRangeCsv]() {
                            using namespace std::chrono_literals;
                            std::this_thread::sleep_for(100ms);
                            SKSE::GetTaskInterface()->AddUITask([this, isLeft, openRangeCsv]() {
                                auto* player = RE::PlayerCharacter::GetSingleton();
                                if (!player) {
                                    return;
                                }
                                log::Debug("VRIK", "open fingers event hand={}", HandToString(isLeft));
                                SendModEvent(kVrikOpenFingersEvent, player, isLeft ? 1.0f : 2.0f, openRangeCsv);
                            });
                        }).detach();
                    } else if (evt == "Close") {
                        const bool isLeft = GetActiveHandLeft();
                        ModelType modelType = ModelType::BookStandard;
                        if (activeInfo_) {
                            modelType = activeInfo_->modelType;
                        }
                        const auto closeRangeCsv = BuildFingerRangeCsv(
                            proxyController_.GetVrikFingerRange(modelType, isLeft, false));
                        std::thread([this, isLeft, closeRangeCsv]() {
                            using namespace std::chrono_literals;
                            std::this_thread::sleep_for(500ms);
                            SKSE::GetTaskInterface()->AddUITask([this, isLeft, closeRangeCsv]() {
                                auto* player = RE::PlayerCharacter::GetSingleton();
                                if (!player) {
                                    return;
                                }
                                log::Debug("VRIK", "close fingers event hand={}", HandToString(isLeft));
                                SendModEvent(kVrikCloseFingersEvent, player, isLeft ? 1.0f : 2.0f, closeRangeCsv);
                            });
                        }).detach();
                    }
                }
            },
            [this]() {
                NotifyBookOpenedCompleted();
            },
            [](std::function<void()> task) {
                SKSE::GetTaskInterface()->AddUITask([task = std::move(task)]() { task(); });
            },
            [this](std::size_t spreadIndex) {
                if (!activeInfo_) {
                    return;
                }
                const int spreadBlockSize = std::max(pageGenRuntimeSettings_.spreadBlockSize, 1);
                const int pageBlockSize = spreadBlockSize * 2;
                int nextStartPage = 1;
                int currentLabel = 1;

                if (bookState_.noteMode.load()) {
                    const int currentPage = static_cast<int>(spreadIndex) + 1;
                    const int blockIndex = (currentPage - 1) / pageBlockSize;
                    nextStartPage = (blockIndex + 1) * pageBlockSize + 1;
                    currentLabel = currentPage;
                } else {
                    const int currentSpread = static_cast<int>(spreadIndex / 2) + 1;
                    const int blockIndex = (currentSpread - 1) / spreadBlockSize;
                    const int nextBlockIndex = blockIndex + 1;
                    const int nextStartSpread = nextBlockIndex * spreadBlockSize + 1;
                    nextStartPage = (nextStartSpread - 1) * 2 + 1;
                    currentLabel = currentSpread;
                }

                if (workerRunning_.load()) {
                    return;
                }

                const int requested = pageGenRequestedPage_.load();
                if (requested >= nextStartPage) {
                    return;
                }

                const auto dataDir = GetDataDirectory();
                if (dataDir.empty()) {
                    return;
                }

                const std::filesystem::path nextPage = dataDir / std::filesystem::path(currentPagesDir_) /
                    std::filesystem::path(L"page" + std::to_wstring(nextStartPage) + L".dds");
                std::error_code ec;
                if (std::filesystem::exists(nextPage, ec) && !ec) {
                    pageGenRequestedPage_.store(nextStartPage);
                    return;
                }

                pageGenRequestedPage_.store(nextStartPage);
                pageGenStartPage_.store(nextStartPage);
                const PageGenSettings activeSettings = BuildPageGenSettings(*activeInfo_);
                std::string bookText;
                if (hasCachedBookText_ && cachedBookTextFormID_ == activeInfo_->formID) {
                    bookText = cachedBookText_;
                } else {
                    bookText = textProvider_.GetBookTextUtf8(*activeInfo_->book,
                        activeInfo_.has_value() ? &(*activeInfo_) : nullptr,
                        activeSettings,
                        GetDataDirectory());
                    cachedBookText_ = bookText;
                    cachedBookTextFormID_ = activeInfo_->formID;
                    hasCachedBookText_ = true;
                }
                log::Debug("PAGEGEN", "Queue next block at={} startPage={}", currentLabel, nextStartPage);
                StartPageGenWorker(*activeInfo_, bookText, activeSettings);
            })
    {
        vrInput_.SetCanHandleHotkeyFn([this]() { return CanHandleHotkey(); });
        vrInput_.SetFlipHandler([this](bool forward) {
            if (!activeInfo_) {
                log::Debug("SWAP", "Flip ignored: no active book");
                return;
            }
            auto* activeRefr = activeInfo_->refr;
            auto* grabbedRefr = ResolveGrabbedRefr();
            (void)activeRefr;
            (void)grabbedRefr;
            textureApplier_.SetRefr(proxyController_.GetProxyRefr());
            if (!textureApplier_.HasReady3D()) {
                log::Warn("SWAP", "Flip degraded: proxy 3D not ready");
                return;
            }
            flipController_.HandlePageFlip(forward, textureApplier_);
        });
        vrInput_.SetGripHandler([this](bool leftHand) {
            if (!activeInfo_) {
                return;
            }
            if (pendingProxyDrop_) {
                log::Debug("PROXY", "[DROPPIPE] Grip ignored (pending drop)");
                return;
            }
            log::Info("PROXY", "Proxy toggle requested via grip input hand={}",
                leftHand ? "left" : "right");
            ToggleProxyRelease();
        });
        vrInput_.SetTriggerHoldHandler([this]() {
            HandleTriggerHoldClose();
        });

        swipeDetector_.SetFlipHandler([this](bool forward) {
            if (!activeInfo_ || !active_.load()) {
                log::Debug("SWIPE", "Swipe flip ignored: inactive state");
                return;
            }
            if (!proxyActive_) {
                log::Debug("SWIPE", "Swipe flip ignored: proxy inactive");
                return;
            }
            textureApplier_.SetRefr(proxyController_.GetProxyRefr());
            if (!textureApplier_.HasReady3D()) {
                log::Warn("SWIPE", "Swipe flip degraded: proxy 3D not ready");
                return;
            }
            const bool freeIsLeft = !activeInfo_->isLeftHand;
            vrInput_.TriggerHaptic(freeIsLeft, kHapticPulseSeconds);
            flipController_.HandlePageFlip(forward, textureApplier_);
        });
        swipeDetector_.SetSwipeAllowedFn([this]() {
            return !flipController_.IsFlipInProgress();
        });
    }

    void HeldBookReadingRuntime::NotifyBookOpenedCompleted()
    {
        RE::TESObjectREFR* openedRefr = nullptr;
        RE::FormID openedFormID = 0;
        std::string openedName;
        RE::TESObjectBOOK* openedBook = nullptr;

        if (activeInfo_) {
            openedRefr = activeInfo_->refr;
            openedFormID = activeInfo_->formID;
            openedName = activeInfo_->name;
            openedBook = activeInfo_->book;
        }

        if (!openedRefr) {
            log::Debug("EVENTS", "Skip completed-open event: no active book reference");
            return;
        }

        SKSE::GetTaskInterface()->AddUITask(
            [openedRefr, openedFormID, openedName = std::move(openedName), openedBook, questEvents = readingSettings_.questEvents]() {
                    if (openedBook && !openedBook->IsRead()) {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    if (player) {
                        const bool ok = openedBook->Read(player);
                        log::Debug("TEACH", "book->Read() formID=0x{:08X} name='{}' result={}",
                            openedFormID, openedName, ok);
                    }

                    if (questEvents) {
                        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
                        if (vm) {
                            auto* policy = vm->GetObjectHandlePolicy();
                            if (policy) {
                                auto handle = policy->GetHandleForObject(
                                    RE::FormType::Reference,
                                    static_cast<const RE::TESForm*>(openedRefr));
                                if (handle != policy->EmptyHandle()) {
                                    auto* args = RE::MakeFunctionArguments();
                                    vm->SendEvent(handle, RE::BSFixedString("OnRead"), args);
                                    log::Debug("TEACH",
                                        "VM OnRead dispatched formID=0x{:08X} name='{}'",
                                        openedFormID, openedName);
                                } else {
                                    log::Warn("TEACH",
                                        "VM handle empty for formID=0x{:08X}, OnRead skipped",
                                        openedFormID);
                                }
                            }
                        }
                    }
                }

                log::Debug("EVENTS",
                    "Send completed-open event | formID=0x{:08X} | name='{}'",
                    openedFormID, openedName);
                SendModEvent(kBookOpenedCompletedEvent, openedRefr, 0.0f);
            });
    }

    void HeldBookReadingRuntime::Initialize()
    {
        const auto dataDir = GetDataDirectory();
        LoadPageGenConfig(pageGenSettingsBook_, pageGenSettingsNote_, pageGenRuntimeSettings_, dataDir);
        LoadGestureConfig(gestureSettings_, dataDir);
        LoadReadingConfig(readingSettings_, dataDir);
        pagesCache_.SetCapacity(static_cast<std::size_t>(pageGenRuntimeSettings_.cacheBooks));
        pagesCache_.SetDataDirectory(dataDir);
        pagesCache_.PurgeOrphanedDiskFolders();
        swipeDetector_.SetSettings(gestureSettings_);
        bookOffset_.InstallCloneHookOnce();
        bookOffset_.InitializeFromIni(std::filesystem::path("Data") / "SKSE" / "Plugins" / "ImmersiveReading.ini");
        proxyController_.Initialize();
        if (REL::Module::IsVR()) {
            vrInput_.Init();
            vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);
        }
        RegisterHiggsCallbacks();
    }

    void HeldBookReadingRuntime::OnPostLoadGame()
    {
        pendingPostLoadRestore_ = pendingPostLoadRestoreState_.has_value();
        pendingPostLoadRestoreTicks_ = 0;
        pendingPostLoadRestoreEnableRequested_ = false;
        if (pendingPostLoadRestore_) {
            log::Info("HELD", "Post-load proxy cleanup queued");
        }
    }

    void HeldBookReadingRuntime::QueuePostLoadRestore(const PersistedProxySession& state)
    {
        pendingPostLoadRestoreState_ = state;
    }

    std::optional<HeldBookReadingRuntime::PersistedProxySession> HeldBookReadingRuntime::GetPersistedProxySession() const
    {
        return persistedProxySession_;
    }

    bool HeldBookReadingRuntime::HasProxyLoadCleanupState() const
    {
        return proxyActive_ ||
            pendingProxyDrop_ ||
            persistedProxySession_.has_value() ||
            pendingPostLoadRestoreState_.has_value();
    }

    void HeldBookReadingRuntime::OnRevertGame()
    {
        pendingPostLoadRestore_ = false;
        pendingPostLoadRestoreState_.reset();
        inventoryResumeInfo_.reset();
        persistedProxySession_.reset();
        pendingPostLoadRestoreTicks_ = 0;
        pendingPostLoadRestoreEnableRequested_ = false;
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;
    }

    void HeldBookReadingRuntime::PrepareForGameLoad()
    {
        active_.store(false);
        vrInput_.SetActive(false);
        vrInput_.SetInputBlockActive(false);
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);
        flipController_.ResetStateOnly();
        swipeDetector_.Reset();
        bookState_.noteMode.store(false);
        handAttachAttempts_ = 0;
        handAttachWaitingLogged_ = false;
        bookOffset_.NotifyProxyActive(false);
        proxyController_.ForceUnequipForLoad();

        activeInfo_.reset();
        inventoryResumeInfo_.reset();
        cachedBookText_.clear();
        cachedBookTextFormID_ = 0;
        hasCachedBookText_ = false;
        proxyActive_ = false;
        pendingProxyDrop_ = false;
        pendingProxyDropHandLeft_ = false;
        pendingProxyDropStep_ = 0;
        pendingProxyDropTicks_ = 0;
        pendingProxyDropStart_ = {};
        pendingCoverEntries_.clear();
        pendingCoverApply_ = false;
        pendingCoverTicks_ = 0;
        pendingOriginalCull_ = false;
        pendingOriginalCullRefr_ = nullptr;
        pendingCombatReset_ = false;
        originalHidden_ = false;
        lastPostHiggsTime_ = {};
        pendingPostLoadRestore_ = false;
        pendingPostLoadRestoreState_.reset();
        inventoryResumeInfo_.reset();
        persistedProxySession_.reset();
        pendingPostLoadRestoreTicks_ = 0;
        pendingPostLoadRestoreEnableRequested_ = false;
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;

        log::Debug("HELD", "Runtime pre-load cleanup completed");
    }

    void HeldBookReadingRuntime::OnActiveBookChanged(const ActiveBookInfo* info)
    {
        if (!info) {
            HandleBookReleased();
            return;
        }

        if (proxyActive_) {
            log::Debug("PROXY", "Proxy toggle requested via repeated grab");
            ToggleProxyRelease();
            return;
        }

        HandleBookGrabbed(*info);
    }

    void HeldBookReadingRuntime::HandleBookGrabbed(const ActiveBookInfo& info)
    {
        if (!info.book || !info.refr) {
            log::Warn("HELD", "Grab ignored: missing book/refr");
            return;
        }

        proxyController_.ReloadConfig();
        {
            const auto mode = proxyController_.GetActivationMode();
            const auto src = info.grabSource;
            const bool match =
                (mode == ProxyBookController::ActivationMode::kOnGrip && src == GrabSource::kGrip) ||
                (mode == ProxyBookController::ActivationMode::kOnTrigger && src == GrabSource::kTrigger);
            if (!match) {
                const char* srcLabel = src == GrabSource::kGrip ? "grip" :
                                       src == GrabSource::kTrigger ? "trigger" : "unknown";
                const char* modeLabel = mode == ProxyBookController::ActivationMode::kOnTrigger ? "trigger" : "grip";
                log::Info("PROXY", "Proxy activation skipped (source={} mode={})", srcLabel, modeLabel);
                return;
            }
        }

        bookOffset_.InitializeFromIni(std::filesystem::path("Data") / "SKSE" / "Plugins" / "ImmersiveReading.ini");
        LoadGestureConfig(gestureSettings_, GetDataDirectory());
        LoadReadingConfig(readingSettings_, GetDataDirectory());
        swipeDetector_.SetSettings(gestureSettings_);
        lastPostHiggsTime_ = {};
        active_.store(true);
        activeInfo_ = info;
        cachedBookText_.clear();
        cachedBookTextFormID_ = 0;
        hasCachedBookText_ = false;
        bookState_.noteMode.store(info.modelType == ModelType::Note);

        if (bookState_.noteMode.load()) {
            log::Debug("SWIPE", "Note gestures: remap vertical axis to note plane (swap fwd<->up)");
        }

        handAttachAttempts_ = 0;
        handAttachWaitingLogged_ = false;
        textureApplier_.SetRefr(info.refr);
        RegisterHiggsCallbacks();
        vrInput_.SetActive(true);
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);
        log::Debug("HELD", "Held book active form=0x{:08X} editor='{}' name='{}' hand={}",
            info.formID,
            info.editorID,
            info.name,
            info.isLeftHand ? "left" : "right");

        if (!UpdateProxyState(info)) {
            HandleBookReleased();
            return;
        }

        if (auto* iface = higgs::GetInterface()) {
            auto* grabbed = iface->GetGrabbedObject(info.isLeftHand);
            log::Debug("HELD", "HIGGS grabbed obj at activate: {} (activeRef={})",
                static_cast<const void*>(grabbed),
                static_cast<const void*>(info.refr));
        }

        const auto dataDir = GetDataDirectory();
        if (dataDir.empty()) {
            log::Warn("HELD", "Data directory not found; cannot load pages");
            return;
        }

        const PageGenSettings activeSettings = BuildPageGenSettings(info);
        const auto edidKey = BookPageGen::MakeEdidKey(info);
        const auto pagesDirBase = std::filesystem::path(activeSettings.outputDirRelative);
        const auto pagesDirPath = pagesDirBase / edidKey;
        currentPagesDir_ = pagesDirPath.string();
        if (!currentPagesDir_.empty() && currentPagesDir_.back() != '\\') {
            currentPagesDir_ += "\\";
        }
        textureManager_.SetPagesDirPath(currentPagesDir_);
        textureManager_.SetBasePagePath(WideToUtf8(activeSettings.basePagePath));

        BookPagesEntry cached{};
        if (pagesCache_.TryGet(info.formID, dataDir, cached)) {
            log::Info("CACHE", "Cache hit for form=0x{:08X} totalPages={}", info.formID, cached.totalPages);
            QueueInitialSpreadApply(info.formID);
            return;
        }

        log::Info("CACHE", "Cache miss for form=0x{:08X}", info.formID);
        const auto bookText = textProvider_.GetBookTextUtf8(*info.book, &info, activeSettings, GetDataDirectory());
        cachedBookText_ = bookText;
        cachedBookTextFormID_ = info.formID;
        hasCachedBookText_ = true;
        pageGenStartPage_.store(1);
        pageGenRequestedPage_.store(0);
        StartPageGenWorker(info, bookText, activeSettings);
    }

    void HeldBookReadingRuntime::HandleBookReleased()
    {
        active_.store(false);
        vrInput_.SetActive(false);
        vrInput_.SetInputBlockActive(false);
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);
        flipController_.ResetStateOnly();
        swipeDetector_.Reset();
        bookState_.noteMode.store(false);
        handAttachAttempts_ = 0;
        handAttachWaitingLogged_ = false;
        bookOffset_.NotifyProxyActive(false);
        proxyController_.Unequip();
        RestoreOriginalVisibility();
        if (pendingProxyDrop_) {
            if (auto* iface = higgs::GetInterface()) {
                iface->EnableHand(pendingProxyDropHandLeft_);
                log::Debug("PROXY", "[DROPPIPE] Hand force-enabled on release hand={}",
                    pendingProxyDropHandLeft_ ? "left" : "right");
            }
        }
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            log::Info("VRIK", "restore fingers (release) hand={}",
                HandToString(pendingProxyDropHandLeft_));
            SendModEvent(kVrikRestoreFingersEvent, player, pendingProxyDropHandLeft_ ? 1.0f : 2.0f);
        }
        activeInfo_.reset();
        cachedBookText_.clear();
        cachedBookTextFormID_ = 0;
        hasCachedBookText_ = false;
        proxyActive_ = false;
        pendingProxyDrop_ = false;
        pendingProxyDropHandLeft_ = false;
        pendingProxyDropStep_ = 0;
        pendingProxyDropTicks_ = 0;
        pendingProxyDropStart_ = {};
        pendingCoverEntries_.clear();
        pendingCoverApply_ = false;
        pendingCoverTicks_ = 0;
        pendingOriginalCull_ = false;
        pendingOriginalCullRefr_ = nullptr;
        pendingPostLoadRestore_ = false;
        pendingPostLoadRestoreState_.reset();
        pendingPostLoadRestoreTicks_ = 0;
        pendingPostLoadRestoreEnableRequested_ = false;
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;
        ClearPersistedProxySession();
        inventoryResumeInfo_.reset();
        log::Info("HELD", "Held book released");
    }

    void HeldBookReadingRuntime::RefreshPersistentProxySessionFromActiveInfo(const ActiveBookInfo& info)
    {
        if (!info.refr || !info.book) {
            return;
        }

        persistedProxySession_ = PersistedProxySession{
            info.refr->GetFormID(),
            info.book->GetFormID(),
            info.isLeftHand,
            info.modelType
        };
    }

    void HeldBookReadingRuntime::ClearPersistedProxySession()
    {
        persistedProxySession_.reset();
    }

    void HeldBookReadingRuntime::QueueInitialSpreadApply(RE::FormID formID)
    {
        pendingInitialSpreadApply_ = formID != 0;
        pendingInitialSpreadFormID_ = formID;
        pendingInitialSpreadTicks_ = 0;
    }

    void HeldBookReadingRuntime::TryApplyQueuedInitialSpread()
    {
        if (!pendingInitialSpreadApply_) {
            return;
        }
        if (!active_.load() || !activeInfo_) {
            pendingInitialSpreadApply_ = false;
            pendingInitialSpreadFormID_ = 0;
            pendingInitialSpreadTicks_ = 0;
            return;
        }
        if (pendingInitialSpreadFormID_ != 0 && activeInfo_->formID != pendingInitialSpreadFormID_) {
            pendingInitialSpreadApply_ = false;
            pendingInitialSpreadFormID_ = 0;
            pendingInitialSpreadTicks_ = 0;
            return;
        }
        if (!proxyController_.IsHandAttachActive()) {
            if (++pendingInitialSpreadTicks_ >= kQueuedInitialSpreadMaxTicks) {
                log::Warn("SWAP", "Initial spread queue dropped: hand attach not ready");
                pendingInitialSpreadApply_ = false;
                pendingInitialSpreadFormID_ = 0;
                pendingInitialSpreadTicks_ = 0;
            }
            return;
        }

        auto* proxy = proxyController_.GetProxyRefr();
        if (!proxy) {
            if (++pendingInitialSpreadTicks_ >= kQueuedInitialSpreadMaxTicks) {
                log::Warn("SWAP", "Initial spread queue dropped: proxy reference not ready");
                pendingInitialSpreadApply_ = false;
                pendingInitialSpreadFormID_ = 0;
                pendingInitialSpreadTicks_ = 0;
            }
            return;
        }

        textureApplier_.SetRefr(proxy);
        if (!textureApplier_.HasReady3D()) {
            if (++pendingInitialSpreadTicks_ >= kQueuedInitialSpreadMaxTicks) {
                log::Warn("SWAP", "Initial spread queue dropped: proxy 3D not ready");
                pendingInitialSpreadApply_ = false;
                pendingInitialSpreadFormID_ = 0;
                pendingInitialSpreadTicks_ = 0;
            }
            return;
        }

        ApplyInitialSpread(*activeInfo_);
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;
    }

    void HeldBookReadingRuntime::TryRestoreProxySessionPostLoad()
    {
        if (!pendingPostLoadRestore_ || !pendingPostLoadRestoreState_) {
            return;
        }

        const auto state = *pendingPostLoadRestoreState_;
        auto clearPendingState = [this]() {
            pendingPostLoadRestore_ = false;
            pendingPostLoadRestoreState_.reset();
            pendingPostLoadRestoreTicks_ = 0;
            pendingPostLoadRestoreEnableRequested_ = false;
        };
        clearPendingState();
        ClearPersistedProxySession();

        auto* originalRefr = RE::TESForm::LookupByID<RE::TESObjectREFR>(state.originalBookRefrId);
        if (!originalRefr) {
            log::Warn("HELD", "Post-load cleanup: original refr missing id=0x{:08X}",
                state.originalBookRefrId);
            proxyController_.ForceUnequipForLoad();
            active_.store(false);
            activeInfo_.reset();
            return;
        }

        SendModEvent(kEnableBookEvent, originalRefr, 0.0f);
        originalHidden_ = false;
        proxyController_.ForceUnequipForLoad();
        proxyActive_ = false;
        bookOffset_.NotifyProxyActive(false);
        vrInput_.SetInputBlockActive(false);
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);
        pendingCoverEntries_.clear();
        pendingCoverApply_ = false;
        pendingCoverTicks_ = 0;
        pendingOriginalCull_ = false;
        pendingOriginalCullRefr_ = nullptr;
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;
        pendingProxyDrop_ = false;
        pendingProxyDropHandLeft_ = false;
        pendingProxyDropStep_ = 0;
        pendingProxyDropTicks_ = 0;
        pendingProxyDropStart_ = {};
        pendingCombatReset_ = false;
        handAttachAttempts_ = handAttachAttemptsMax_;
        handAttachWaitingLogged_ = false;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            log::Info("VRIK", "restore fingers (post-load cleanup) hand={}",
                HandToString(state.isLeftHand));
            SendModEvent(kVrikRestoreFingersEvent, player, state.isLeftHand ? 1.0f : 2.0f);
        }
        active_.store(false);
        activeInfo_.reset();
        log::Info("HELD", "Post-load proxy cleanup complete: proxy removed, original book left to player control refr=0x{:08X}",
            originalRefr->GetFormID());
    }

    void HeldBookReadingRuntime::RegisterHiggsCallbacks()
    {
        if (postHiggsRegistered_.exchange(true)) {
            return;
        }

        higgs::RegisterPostVrikPostHiggsCallback([this]() {
            HandlePostVrikPostHiggs();
        });
    }

    RE::TESObjectREFR* HeldBookReadingRuntime::ResolveGrabbedRefr() const
    {
        if (!activeInfo_) {
            return nullptr;
        }

        auto* iface = higgs::GetInterface();
        if (!iface) {
            log::Debug("HIGGS", "ResolveGrabbedRefr fallback: HIGGS iface missing, using active refr");
            return activeInfo_->refr;
        }

        auto* grabbed = iface->GetGrabbedObject(activeInfo_->isLeftHand);
        if (grabbed) {
            return grabbed;
        }
        log::Debug("HIGGS", "ResolveGrabbedRefr fallback: grabbed is null, using active refr");
        return activeInfo_->refr;
    }

    void HeldBookReadingRuntime::HandlePostVrikPostHiggs()
    {
        if (pendingPostLoadRestore_) {
            TryRestoreProxySessionPostLoad();
        }

        if (!active_.load()) {
            return;
        }

        PollPoseHotkeys();

        const bool uiBlocking = uiBlockDetector_.IsUiBlockingHotkeys();
        vrInput_.SetInputBlockActive(proxyActive_ && !uiBlocking);

        bookOffset_.TickApplyRetries();

        if (gestureSettings_.enabled && activeInfo_ && proxyActive_) {
            const auto now = std::chrono::steady_clock::now();
            float deltaTime = 0.0f;
            if (lastPostHiggsTime_.time_since_epoch().count() > 0) {
                const auto elapsed = std::chrono::duration<float>(now - lastPostHiggsTime_);
                deltaTime = elapsed.count();
            }
            lastPostHiggsTime_ = now;

            auto* proxy = proxyController_.GetProxyRefr();
            RE::NiAVObject* bookNode = nullptr;
            if (proxy) {
                if (auto* root = proxy->Get3D(true)) {
                    bookNode = root->GetObjectByName("BookOffset");
                }
                if (!bookNode) {
                    if (auto* root = proxy->Get3D(false)) {
                        bookNode = root->GetObjectByName("BookOffset");
                    }
                }
            }

            if (bookNode) {
                UpdateProximityMarker(bookNode);
            }

            if (deltaTime > 0.0f && deltaTime < 0.5f) {
                const bool freeIsLeft = !activeInfo_->isLeftHand;
                const char* freeHandNodeName = freeIsLeft ? "NPC L Hand [LHnd]" : "NPC R Hand [RHnd]";
                const char* bookHandNodeName = activeInfo_->isLeftHand
                    ? "NPC L Hand [LHnd]" : "NPC R Hand [RHnd]";

                auto* player = RE::PlayerCharacter::GetSingleton();
                RE::NiAVObject* freeHandNode = nullptr;
                RE::NiAVObject* bookHandNode = nullptr;

                if (player) {
                    if (auto* root = player->Get3D(true)) {
                        freeHandNode = root->GetObjectByName(freeHandNodeName);
                        if (gestureSettings_.proximityFromHand) {
                            bookHandNode = root->GetObjectByName(bookHandNodeName);
                        }
                    }
                }

                RE::NiPoint3 bookPos = bookHandNode
                    ? bookHandNode->world.translate
                    : (bookNode ? bookNode->world.translate : RE::NiPoint3{});
                RE::NiMatrix3 bookRot = bookHandNode
                    ? bookHandNode->world.rotate
                    : (bookNode ? bookNode->world.rotate : RE::NiMatrix3{});

                const bool hasBookRef = bookHandNode || bookNode;

                if (freeHandNode && hasBookRef) {
                    const bool noteMode = bookState_.noteMode.load();
                    RE::NiMatrix3 swipeRot = bookRot;
                    SwipeAxis swipeAxis = SwipeAxis::Lateral;
                    if (noteMode) {
                        swipeAxis = SwipeAxis::Vertical;
                        for (int row = 0; row < 3; ++row) {
                            std::swap(swipeRot.entry[row][1], swipeRot.entry[row][2]);
                            swipeRot.entry[row][2] *= -1.0f;
                        }
                    }

                    swipeDetector_.Tick(
                        freeHandNode->world.translate,
                        bookPos,
                        swipeRot,
                        deltaTime,
                        swipeAxis);
                }
            }
        }

        if (pendingCombatReset_) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                if (player->AsActorState()->IsWeaponDrawn()) {
                    player->DrawWeaponMagicHands(false);
                    log::Debug("PROXY", "One-shot combat reset after equip");
                }
            }
            pendingCombatReset_ = false;
        }

        if (proxyActive_ && handAttachAttempts_ < handAttachAttemptsMax_) {
            const bool isLeft = activeInfo_ ? activeInfo_->isLeftHand : false;
            ++handAttachAttempts_;
            const auto attachResult = proxyController_.UpdateHandAttachment(true, isLeft);
            if (attachResult == ProxyBookController::HandAttachResult::kAttached) {
                handAttachAttempts_ = handAttachAttemptsMax_;
                handAttachWaitingLogged_ = false;
            } else if (attachResult == ProxyBookController::HandAttachResult::kWaitingForAnchor) {
                if (!handAttachWaitingLogged_) {
                    log::Debug("PROXY", "Hand attach waiting for page anchor 'Base Page1'");
                    handAttachWaitingLogged_ = true;
                }
                if (handAttachAttempts_ >= handAttachAttemptsMax_) {
                    log::Warn("PROXY",
                        "Hand attach timed out waiting for page anchor 'Base Page1' after {} retries",
                        handAttachAttemptsMax_);
                }
            } else if (handAttachAttempts_ >= handAttachAttemptsMax_) {
                log::Warn("PROXY", "Hand attach failed after {} retries", handAttachAttemptsMax_);
            }
        }

        if (pendingInitialSpreadApply_) {
            TryApplyQueuedInitialSpread();
        }

        if (pendingProxyDrop_) {
            auto* iface = higgs::GetInterface();
            if (!iface || !activeInfo_ || !activeInfo_->refr) {
                log::Warn("PROXY", "[DROPPIPE] Pending drop aborted (iface/refr missing)");
                pendingProxyDrop_ = false;
                HandleBookReleased();
                return;
            }

            const bool left = activeInfo_->isLeftHand;
            auto* grabbed = iface->GetGrabbedObject(left);

            if (pendingProxyDropStep_ == 0) {
                if (iface->CanGrabObject(left)) {
                    iface->GrabObject(activeInfo_->refr, left);
                    log::Debug("PROXY", "[DROPPIPE] External grab requested hand={}", left ? "left" : "right");
                } else {
                    log::Debug("PROXY", "[DROPPIPE] Hand not grabbable yet; will retry");
                }
                pendingProxyDropStep_ = 1;
                pendingProxyDropTicks_ = 0;
                return;
            }

            if (pendingProxyDropStep_ == 1) {
                if (grabbed == activeInfo_->refr || pendingProxyDropTicks_ >= 2) {
                    iface->DisableHand(left);
                    log::Debug("PROXY", "[DROPPIPE] Hand disabled to force drop hand={}", left ? "left" : "right");
                    pendingProxyDropStep_ = 2;
                    pendingProxyDropTicks_ = 0;
                } else {
                    log::Debug("PROXY", "[DROPPIPE] Waiting for grab to bind (grabbed={})",
                        static_cast<const void*>(grabbed));
                }
                ++pendingProxyDropTicks_;
                return;
            }

            if (pendingProxyDropStep_ == 2) {
                iface->EnableHand(left);
                log::Debug("PROXY", "[DROPPIPE] Hand re-enabled hand={}", left ? "left" : "right");
                pendingProxyDropStep_ = 3;
                pendingProxyDropTicks_ = 0;
                return;
            }

            if (pendingProxyDropStep_ == 3) {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - pendingProxyDropStart_);
                if (elapsed > std::chrono::milliseconds(1500)) {
                    log::Warn("PROXY", "[DROPPIPE] Drop timeout; forcing release cleanup");
                    pendingProxyDrop_ = false;
                    HandleBookReleased();
                }
                return;
            }
        }

        if (proxyActive_ && pendingCoverApply_) {
            if (IsPendingCoverSwapReady()) {
                ++pendingCoverTicks_;
                if (pendingCoverTicks_ % pendingCoverRetryInterval_ == 0) {
                    if (TryApplyPendingCoverSwap()) {
                        pendingCoverApply_ = false;
                        pendingCoverEntries_.clear();
                        pendingCoverTicks_ = 0;
                        if (pendingOriginalCull_) {
                            CullOriginalBook(pendingOriginalCullRefr_);
                            pendingOriginalCull_ = false;
                            pendingOriginalCullRefr_ = nullptr;
                        }
                    }
                }

                if (pendingCoverApply_ && pendingCoverTicks_ >= pendingCoverTicksMax_) {
                    log::Warn("SWAP", "Cover swap timed out; culling original anyway");
                    pendingCoverApply_ = false;
                    pendingCoverEntries_.clear();
                    pendingCoverTicks_ = 0;
                    if (pendingOriginalCull_) {
                        CullOriginalBook(pendingOriginalCullRefr_);
                        pendingOriginalCull_ = false;
                        pendingOriginalCullRefr_ = nullptr;
                    }
                }
            }
        }
    }

    void HeldBookReadingRuntime::PollPoseHotkeys()
    {
        for (const auto key : kPoseHotkeys) {
            const SHORT state = ::GetAsyncKeyState(static_cast<int>(key));
            const bool down = (state & 0x8000) != 0;
            const bool wasDown = (poseHotkeyPrev_[key] & 0x8000) != 0;
            poseHotkeyPrev_[key] = state;
            if (!down || wasDown) {
                continue;
            }

            if (!readingSettings_.poseHotkeysEnabled ||
                !activeInfo_ || !proxyActive_ || !CanHandleHotkey()) {
                continue;
            }

            if (!proxyController_.IsProxyEquippedInHand(activeInfo_->isLeftHand)) {
                continue;
            }

            if (key == VK_NUMPAD7) {
                poseHotkeyStep_ = (std::max)(1.0f, poseHotkeyStep_ - 1.0f);
                log::Debug("OFFSET", "[Hotkey] Step = {:.1f}", poseHotkeyStep_);
                continue;
            }
            if (key == VK_NUMPAD9) {
                poseHotkeyStep_ += 1.0f;
                log::Debug("OFFSET", "[Hotkey] Step = {:.1f}", poseHotkeyStep_);
                continue;
            }
            if (key == VK_NUMPAD8) {
                if (bookOffset_.SaveCurrentPoseAsBase()) {
                    log::Debug("OFFSET", "[Hotkey] Saved pose as default hand={} type={}",
                        activeInfo_->isLeftHand ? "left" : "right",
                        ModelTypeToString(activeInfo_->modelType));
                }
                continue;
            }

            bool changed = false;
            if (key == VK_NUMPAD1) { changed = bookOffset_.AdjustCurrentPoseTranslation(0, -poseHotkeyStep_); }
            if (key == VK_NUMPAD2) { changed = bookOffset_.AdjustCurrentPoseTranslation(1, -poseHotkeyStep_); }
            if (key == VK_NUMPAD3) { changed = bookOffset_.AdjustCurrentPoseTranslation(2, -poseHotkeyStep_); }
            if (key == VK_NUMPAD4) { changed = bookOffset_.AdjustCurrentPoseTranslation(0, +poseHotkeyStep_); }
            if (key == VK_NUMPAD5) { changed = bookOffset_.AdjustCurrentPoseTranslation(1, +poseHotkeyStep_); }
            if (key == VK_NUMPAD6) { changed = bookOffset_.AdjustCurrentPoseTranslation(2, +poseHotkeyStep_); }

            if (key == 0x34) { changed = bookOffset_.AdjustCurrentPoseRotation(0, -poseHotkeyStep_); }
            if (key == 0x36) { changed = bookOffset_.AdjustCurrentPoseRotation(1, -poseHotkeyStep_); }
            if (key == 0x38) { changed = bookOffset_.AdjustCurrentPoseRotation(2, -poseHotkeyStep_); }
            if (key == 0x35) { changed = bookOffset_.AdjustCurrentPoseRotation(0, +poseHotkeyStep_); }
            if (key == 0x37) { changed = bookOffset_.AdjustCurrentPoseRotation(1, +poseHotkeyStep_); }
            if (key == 0x39) { changed = bookOffset_.AdjustCurrentPoseRotation(2, +poseHotkeyStep_); }

            if (key == VK_NUMPAD0) {
                changed = bookOffset_.ResetCurrentPoseToZero();
                if (changed) {
                    log::Debug("OFFSET", "[Hotkey] Reset pose to zero hand={} type={}",
                        activeInfo_->isLeftHand ? "left" : "right",
                        ModelTypeToString(activeInfo_->modelType));
                }
            }

            if (!changed) {
                continue;
            }

            const auto pose = bookOffset_.GetCurrentEditablePose();
            if (!pose) {
                continue;
            }

            log::Debug("OFFSET", "[Hotkey] Updated hand={} type={} T=({:.2f},{:.2f},{:.2f}) R=({:.2f},{:.2f},{:.2f})",
                activeInfo_->isLeftHand ? "left" : "right",
                ModelTypeToString(activeInfo_->modelType),
                pose->translate.x, pose->translate.y, pose->translate.z,
                pose->yawDeg, pose->pitchDeg, pose->rollDeg);
        }
    }

    PageGenSettings HeldBookReadingRuntime::BuildPageGenSettings(const ActiveBookInfo& info)
    {
        PageGenSettings settings = info.modelType == ModelType::Note
            ? pageGenSettingsNote_
            : pageGenSettingsBook_;

        if (info.modelType != ModelType::Note) {
            return settings;
        }

        NiBookPageApplier originalApplier(info.refr);
        if (auto base = originalApplier.GetDiffuseTexturePath("Note Front")) {
            if (auto normalized = TryNormalizeNoteSmallTexture(*base)) {
                auto finalPath = CanonicalizeTexturePathForEngine(*normalized);
                settings.basePagePath = Utf8ToWide(finalPath);
                settings.preferResourceForBasePage = true;
                log::Debug("PAGEGEN", "Note base page override Note Front='{}' -> '{}'",
                    log::RelativePathForLog(*base), log::RelativePathForLog(finalPath));
            } else {
                log::Debug("PAGEGEN", "Note base page override skipped: Note Front is not *small.dds ('{}')",
                    log::RelativePathForLog(*base));
            }
        } else {
            log::Warn("PAGEGEN", "Note base page missing Note Front; using config basePagePath='{}'",
                log::RelativePathForLog(WideToUtf8(settings.basePagePath)));
        }

        return settings;
    }

    void HeldBookReadingRuntime::StartPageGenWorker(const ActiveBookInfo& info, std::string bookText, const PageGenSettings& settings)
    {
        if (workerRunning_.exchange(true)) {
            log::Debug("PAGEGEN", "PageGen worker already running");
            return;
        }

        const int spreadBlockSize = std::max(pageGenRuntimeSettings_.spreadBlockSize, 1);
        const int pageBlockSize = spreadBlockSize * 2;
        const int startPage = pageGenStartPage_.load();
        BookRenderRequest request;
        request.firstPage = startPage;
        request.pageCount = pageBlockSize;

        const ActiveBookInfo infoCopy = info;
        const PageGenSettings settingsCopy = settings;
        std::thread([this, infoCopy, settingsCopy, request, bookText = std::move(bookText)]() {
            const auto dataDir = GetDataDirectory();
            if (dataDir.empty()) {
                log::Warn("PAGEGEN", "Data directory not found; pagegen aborted");
                workerRunning_.store(false);
                return;
            }

            if (settingsCopy.debugBookText) {
                const auto outputDir = dataDir / BookPageGen::GetOutputDir(infoCopy, settingsCopy);
                std::error_code ioEc;
                std::filesystem::create_directories(outputDir, ioEc);
                if (ioEc) {
                    log::Warn("PAGEGEN", "DebugBookText: failed to create directory '{}' error='{}'",
                        log::RelativePathForLog(outputDir), ioEc.message());
                } else {
                    const auto rawPath = outputDir / "BookTextRaw.txt";
                    if (!WriteUtf8TextFile(rawPath, bookText)) {
                        log::Warn("PAGEGEN", "DebugBookText: failed to write '{}'",
                            log::RelativePathForLog(rawPath));
                    } else {
                        log::Debug("PAGEGEN", "DebugBookText: wrote raw text '{}'",
                            log::RelativePathForLog(rawPath));
                    }
                }
            }

            log::Info("PAGEGEN", "PageGen block start form=0x{:08X} pages={}..{}",
                infoCopy.formID, request.firstPage, request.firstPage + request.pageCount - 1);
            auto result = pageGen_.GeneratePages(infoCopy, bookText, settingsCopy, dataDir, request);
            if (!result.success) {
                log::Error("PAGEGEN", "PageGen failed: {}", result.errorMessage);
                workerRunning_.store(false);
                return;
            }

            BookPagesEntry entry{};
            entry.edidKey = BookPageGen::MakeEdidKey(infoCopy);
            entry.totalPages = result.totalPages;
            entry.relDir = BookPageGen::GetOutputDir(infoCopy, settingsCopy);
            pagesCache_.Put(infoCopy.formID, entry);

            log::Info("PAGEGEN", "PageGen block done form=0x{:08X} total={} generated={} relDir='{}'",
                infoCopy.formID, result.totalPages, result.generatedPages, log::RelativePathForLog(entry.relDir));

            if (infoCopy.book && infoCopy.book->TeachesSpell()) {
                SKSE::GetTaskInterface()->AddUITask([this, formID = infoCopy.formID, found = result.incantationFound]() {
                    if (!activeInfo_ || activeInfo_->formID != formID) {
                        return;
                    }
                    activeInfo_->incantationFound = found;
                });
            }

            if (request.firstPage == 1) {
                SKSE::GetTaskInterface()->AddUITask([this, infoCopy]() {
                    QueueInitialSpreadApply(infoCopy.formID);
                });
            }

            workerRunning_.store(false);
        }).detach();
    }

    void HeldBookReadingRuntime::ApplyInitialSpread(const ActiveBookInfo& info)
    {
        if (!active_.load()) {
            return;
        }
        if (!activeInfo_ || activeInfo_->formID != info.formID) {
            log::Debug("SWAP", "Initial spread skipped: stale task form=0x{:08X}", info.formID);
            return;
        }
        if (auto* proxy = proxyController_.GetProxyRefr()) {
            log::Debug("PROXY", "ApplyInitialSpread using proxy refr {}", static_cast<const void*>(proxy));
            textureApplier_.SetRefr(proxy);
        }
        if (!textureApplier_.HasReady3D()) {
            log::Warn("SWAP", "Initial spread degraded: target 3D not ready");
            return;
        }

        const bool ok = textureManager_.ApplySpreadToPairByState(textureApplier_, false, 0);
        log::Debug("SWAP", "Initial apply spread1 -> pair12 ok={}", ok);

    }

    void HeldBookReadingRuntime::DumpSceneGraph(const RE::NiAVObject* root, std::size_t maxNodes, int maxDepth) const
    {
        (void)root;
        (void)maxNodes;
        (void)maxDepth;
    }



    bool HeldBookReadingRuntime::CanHandleHotkey() const
    {
        if (!active_.load()) {
            return false;
        }
        if (uiBlockDetector_.IsUiBlockingHotkeys()) {
            log::Debug("INPUT", "Hotkey ignored: UI/menu open");
            return false;
        }
        if (!textureApplier_.HasReady3D()) {
            return false;
        }
        return true;
    }

    bool HeldBookReadingRuntime::UpdateProxyState(const ActiveBookInfo& info, bool adoptExistingEquip)
    {
        if (!proxyController_.SetModelType(info.modelType)) {
            log::Warn("PROXY", "Proxy model type apply failed type={}",
                ModelTypeToString(info.modelType));
        }
        bookOffset_.SetModelType(info.modelType);
        pendingCoverEntries_.clear();
        pendingCoverApply_ = false;
        pendingCoverTicks_ = 0;
        pendingOriginalCull_ = false;
        pendingOriginalCullRefr_ = nullptr;
        if (proxyController_.IsCoverSwapEnabled() && info.refr) {
            textureApplier_.SetRefr(info.refr);
            if (!textureApplier_.HasReady3D()) {
                log::Warn("SWAP", "Cover swap skipped: original 3D missing");
            } else {
                auto pushEntry = [&](const char* sourceShapeName, const char* targetShapeName, bool requireSmallSuffix) {
                    if (!sourceShapeName || !targetShapeName) {
                        return;
                    }
                    const bool hasShape = textureApplier_.HasTriShape(sourceShapeName);
                    if (auto tex = textureApplier_.GetDiffuseTexturePath(sourceShapeName)) {
                        std::string finalDiffusePath = *tex;
                        if (requireSmallSuffix) {
                            auto normalized = TryNormalizeNoteSmallTexture(*tex);
                            if (!normalized) {
                                log::Debug("SWAP", "Note swap skipped for source='{}'",
                                    sourceShapeName);
                                return;
                            }
                            finalDiffusePath = *normalized;
                        }
                        finalDiffusePath = CanonicalizeTexturePathForEngine(finalDiffusePath);
                        if (requireSmallSuffix && EndsWithInsensitive(finalDiffusePath, "small.dds")) {
                            log::Warn("SWAP", "Note swap hard-skip: final path still small for source='{}' path='{}'",
                                sourceShapeName,
                                log::RelativePathForLog(finalDiffusePath));
                            return;
                        }

                        std::string finalNormalPath;
                        if (auto normalPath = TryBuildNormalTexturePath(finalDiffusePath)) {
                            finalNormalPath = CanonicalizeTexturePathForEngine(*normalPath);
                        } else {
                            log::Warn("SWAP", "Normal derivation skipped for source='{}' diffuse='{}'",
                                sourceShapeName,
                                finalDiffusePath);
                        }

                        pendingCoverEntries_.push_back(CoverSwapEntry{
                            sourceShapeName,
                            targetShapeName,
                            finalDiffusePath,
                            finalNormalPath
                        });
                        log::Debug("SWAP", "Original {} diffuse='{}' -> '{}' normal='{}' target='{}'",
                            sourceShapeName,
                            *tex,
                            finalDiffusePath,
                            finalNormalPath,
                            targetShapeName);
                    } else {
                        if (!hasShape) {
                            log::Warn("SWAP", "Original shape not found shape='{}'", sourceShapeName);
                        } else {
                            log::Warn("SWAP", "Original shape found but diffuse missing shape='{}'", sourceShapeName);
                        }
                    }
                };

                switch (info.modelType) {
                case ModelType::Journal:
                    pushEntry("JournalCover", "JournalCover", false);
                    break;
                case ModelType::Note:
                {
                    const auto noteEntriesStart = pendingCoverEntries_.size();
                    pushEntry("Note Front", "Base Page1", true);
                    pushEntry("Note Back", "BottomPage:1", true);
                    const auto noteEntriesAdded = pendingCoverEntries_.size() - noteEntriesStart;
                    if (noteEntriesAdded != 2) {
                        pendingCoverEntries_.resize(noteEntriesStart);
                        log::Debug("SWAP", "Note cover swap skipped");
                    }
                    break;
                }
                case ModelType::BookTall:
                case ModelType::BookStandard:
                default:
                    pushEntry("Cover", "Cover", false);
                    break;
                }
            }
        }
        const bool ok = adoptExistingEquip
            ? proxyController_.AdoptEquippedProxyForLoad(info.isLeftHand)
            : proxyController_.EnsureEquipped(info.isLeftHand);
        if (!ok) {
            log::Warn("PROXY", "{} failed; cannot continue",
                adoptExistingEquip ? "Proxy adopt post-load" : "Proxy equip");
            ClearPersistedProxySession();
            return false;
        }
        proxyActive_ = true;
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdProxy);
        bookOffset_.SetDesiredHand(info.isLeftHand);
        bookOffset_.NotifyProxyActive(true);
        pendingCombatReset_ = true;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            const auto closeRangeCsv = BuildFingerRangeCsv(
                proxyController_.GetVrikFingerRange(info.modelType, info.isLeftHand, false));
            log::Info("VRIK", "close fingers (proxy active) hand={}", HandToString(info.isLeftHand));
            SendModEvent(kVrikCloseFingersEvent, player, info.isLeftHand ? 1.0f : 2.0f, closeRangeCsv);
        }
        if (!pendingCoverEntries_.empty()) {
            pendingCoverApply_ = true;
            pendingCoverTicks_ = 0;
            pendingOriginalCull_ = (info.refr != nullptr);
            pendingOriginalCullRefr_ = info.refr;
        } else if (info.refr) {
            CullOriginalBook(info.refr);
        }
        RefreshPersistentProxySessionFromActiveInfo(info);
        return true;
    }

    bool HeldBookReadingRuntime::IsPendingCoverSwapReady()
    {
        if (!pendingCoverApply_ || pendingCoverEntries_.empty()) {
            return false;
        }

        auto* proxy = proxyController_.GetProxyRefr();
        if (!proxy) {
            return false;
        }

        textureApplier_.SetRefr(proxy);
        if (!textureApplier_.HasReady3D()) {
            return false;
        }

        for (const auto& entry : pendingCoverEntries_) {
            if (!entry.targetShapeName) {
                continue;
            }
            if (!textureApplier_.HasTriShape(entry.targetShapeName)) {
                return false;
            }
        }

        return true;
    }

    bool HeldBookReadingRuntime::TryApplyPendingCoverSwap()
    {
        if (!pendingCoverApply_ || pendingCoverEntries_.empty()) {
            return true;
        }

        auto* proxy = proxyController_.GetProxyRefr();
        if (!proxy) {
            return false;
        }

        textureApplier_.SetRefr(proxy);
        if (!textureApplier_.HasReady3D()) {
            return false;
        }

        for (const auto& entry : pendingCoverEntries_) {
            if (!entry.targetShapeName || entry.diffusePath.empty()) {
                log::Warn("SWAP", "Cover swap invalid entry: target/diffuse missing");
                pendingCoverApply_ = false;
                pendingCoverEntries_.clear();
                pendingCoverTicks_ = 0;
                pendingOriginalCull_ = false;
                pendingOriginalCullRefr_ = nullptr;
                return false;
            }
            if (!textureApplier_.HasTriShape(entry.targetShapeName)) {
                return false;
            }
        }

        bool allApplied = true;
        for (const auto& entry : pendingCoverEntries_) {
            const char* normalPath = entry.normalPath.empty() ? nullptr : entry.normalPath.c_str();
            const bool applied = textureApplier_.ApplyPageTexture(
                entry.targetShapeName,
                entry.diffusePath.c_str(),
                normalPath);
            log::Info("SWAP", "Proxy {} diffuse='{}' normal='{}' applied={} (from '{}')",
                entry.targetShapeName,
                entry.diffusePath,
                entry.normalPath,
                applied,
                entry.sourceShapeName ? entry.sourceShapeName : "");
            allApplied &= applied;
        }

        return allApplied;
    }

    void HeldBookReadingRuntime::CullOriginalBook(RE::TESObjectREFR* refr)
    {
        if (!refr || originalHidden_) {
            return;
        }

        originalHidden_ = true;
        SKSE::GetTaskInterface()->AddUITask([this, refr]() {
            log::Info("PROXY", "Original book disable requested refr={}", static_cast<const void*>(refr));
            SendModEvent(kDisableBookEvent, refr, 0.0f);
        });
    }

    void HeldBookReadingRuntime::RestoreOriginalVisibility()
    {
        if (!originalHidden_) {
            return;
        }
        if (!activeInfo_ || !activeInfo_->refr) {
            return;
        }
        auto* refr = activeInfo_->refr;
        SKSE::GetTaskInterface()->AddUITask([this, refr]() {
            log::Info("PROXY", "Original book enable requested refr={}", static_cast<const void*>(refr));
            SendModEvent(kEnableBookEvent, refr, 0.0f);
            originalHidden_ = false;
        });
    }

    bool HeldBookReadingRuntime::PauseProxyForInventoryOpen()
    {
        if (!proxyActive_ || !activeInfo_) {
            return false;
        }

        inventoryResumeInfo_ = *activeInfo_;

        const bool wasLeftHand = activeInfo_->isLeftHand;
        auto* originalRefr = activeInfo_->refr;
        log::Warn("PROXY", "TweenMenu opened while proxy active; pausing proxy session");

        if (originalHidden_ && originalRefr) {
            log::Info("PROXY", "Original book enable requested for TweenMenu pause refr={}",
                static_cast<const void*>(originalRefr));
            SendModEvent(kEnableBookEvent, originalRefr, 0.0f);
            originalHidden_ = false;
        } else if (originalHidden_) {
            log::Warn("PROXY", "Original book enable skipped for TweenMenu pause: active refr missing");
            originalHidden_ = false;
        }

        proxyController_.Unequip();
        proxyActive_ = false;
        active_.store(false);
        vrInput_.SetActive(false);
        vrInput_.SetInputBlockActive(false);
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);
        flipController_.ResetStateOnly();
        swipeDetector_.Reset();
        bookState_.noteMode.store(false);
        bookOffset_.NotifyProxyActive(false);
        handAttachAttempts_ = 0;
        handAttachWaitingLogged_ = false;
        lastPostHiggsTime_ = {};

        pendingCoverEntries_.clear();
        pendingCoverApply_ = false;
        pendingCoverTicks_ = 0;
        pendingOriginalCull_ = false;
        pendingOriginalCullRefr_ = nullptr;
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;
        pendingPostLoadRestore_ = false;
        pendingPostLoadRestoreState_.reset();
        pendingPostLoadRestoreTicks_ = 0;
        pendingPostLoadRestoreEnableRequested_ = false;
        pendingCombatReset_ = false;
        pendingProxyDrop_ = false;
        pendingProxyDropHandLeft_ = false;
        pendingProxyDropStep_ = 0;
        pendingProxyDropTicks_ = 0;
        pendingProxyDropStart_ = {};
        ClearPersistedProxySession();

        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            log::Info("VRIK", "restore fingers (TweenMenu pause) hand={}", HandToString(wasLeftHand));
            SendModEvent(kVrikRestoreFingersEvent, player, wasLeftHand ? 1.0f : 2.0f);
        }

        activeInfo_.reset();
        cachedBookText_.clear();
        cachedBookTextFormID_ = 0;
        hasCachedBookText_ = false;
        log::Info("PROXY", "TweenMenu proxy pause completed");
        return true;
    }

    bool HeldBookReadingRuntime::ResumeProxyAfterInventoryClose()
    {
        if (!inventoryResumeInfo_) {
            return false;
        }

        if (active_.load() || proxyActive_) {
            log::Warn("PROXY", "TweenMenu proxy resume skipped: runtime already active");
            inventoryResumeInfo_.reset();
            return false;
        }

        auto info = *inventoryResumeInfo_;
        inventoryResumeInfo_.reset();

        if (!info.refr || !info.book) {
            log::Warn("PROXY", "TweenMenu proxy resume skipped: saved book state is incomplete");
            return false;
        }

        proxyController_.ReloadConfig();
        info.grabSource = proxyController_.GetActivationMode() == ProxyBookController::ActivationMode::kOnTrigger
            ? GrabSource::kTrigger
            : GrabSource::kGrip;

        log::Info("PROXY", "TweenMenu closed; restoring proxy session refr={} form=0x{:08X} hand={}",
            static_cast<const void*>(info.refr),
            info.formID,
            info.isLeftHand ? "left" : "right");

        HandleBookGrabbed(info);
        return active_.load() && proxyActive_;
    }

    bool HeldBookReadingRuntime::IsAutoReadDroppedBooksEnabled()
    {
        LoadReadingConfig(readingSettings_, GetDataDirectory());
        return readingSettings_.autoReadDroppedBooks;
    }

    bool HeldBookReadingRuntime::TryActivateInventoryDroppedBook(RE::TESObjectREFR* refr, RE::TESObjectBOOK* book)
    {
        if (!refr || !book) {
            return false;
        }

        proxyController_.ReloadConfig();
        LoadReadingConfig(readingSettings_, GetDataDirectory());

        const auto grabSource = proxyController_.GetActivationMode() == ProxyBookController::ActivationMode::kOnTrigger
            ? GrabSource::kTrigger
            : GrabSource::kGrip;
        auto info = ActiveBookDetector::CreateActiveBookInfo(
            readingSettings_.dropReadingHandLeft,
            refr,
            book,
            grabSource);
        if (!info) {
            return false;
        }

        const auto savedInventoryResumeInfo = inventoryResumeInfo_;
        HandleBookGrabbed(*info);
        const bool activated = active_.load() && proxyActive_;
        if (activated) {
            inventoryResumeInfo_.reset();
        } else {
            inventoryResumeInfo_ = savedInventoryResumeInfo;
        }
        return activated;
    }


    std::filesystem::path HeldBookReadingRuntime::GetDataDirectory() const
    {
        wchar_t buf[MAX_PATH]{};
        const auto len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return {};
        }
        std::filesystem::path p(buf);
        return p.parent_path() / L"Data";
    }

    void HeldBookReadingRuntime::ToggleProxyRelease()
    {
        if (!proxyActive_) {
            return;
        }

        pendingPostLoadRestore_ = false;
        pendingPostLoadRestoreState_.reset();
        pendingPostLoadRestoreTicks_ = 0;
        pendingPostLoadRestoreEnableRequested_ = false;
        pendingInitialSpreadApply_ = false;
        pendingInitialSpreadFormID_ = 0;
        pendingInitialSpreadTicks_ = 0;
        ClearPersistedProxySession();
        proxyController_.Unequip();
        RestoreOriginalVisibility();
        proxyActive_ = false;
        vrInput_.SetTriggerPressThreshold(kTriggerThresholdDefault);

        pendingProxyDrop_ = true;
        pendingProxyDropHandLeft_ = activeInfo_ ? activeInfo_->isLeftHand : false;
        pendingProxyDropStep_ = 0;
        pendingProxyDropTicks_ = 0;
        pendingProxyDropStart_ = std::chrono::steady_clock::now();
        log::Debug("PROXY", "[DROPPIPE] Pending drop pipeline started");
        bookOffset_.NotifyProxyActive(false);
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            log::Info("VRIK", "restore fingers (drop) hand={}",
                HandToString(pendingProxyDropHandLeft_));
            SendModEvent(kVrikRestoreFingersEvent, player, pendingProxyDropHandLeft_ ? 1.0f : 2.0f);
        }
    }

    void HeldBookReadingRuntime::HandleTriggerHoldClose()
    {
        if (!active_.load() || !proxyActive_) {
            return;
        }
        textureApplier_.SetRefr(proxyController_.GetProxyRefr());
        if (!textureApplier_.HasReady3D()) {
            return;
        }
        flipController_.ForceClose(textureApplier_);
    }

    void HeldBookReadingRuntime::UpdateProximityMarker(RE::NiAVObject* bookNode)
    {
        auto* node = bookNode ? bookNode->AsNode() : nullptr;
        if (!node) {
            return;
        }
        static const RE::BSFixedString kMarkerName{ "IR_ProximityMarker" };
        auto* marker = node->GetObjectByName(kMarkerName);
        if (!marker) {
            return;
        }
        const bool show = gestureSettings_.showDetectionRange;
        marker->SetAppCulled(!show);
        if (show) {
            marker->local.scale = gestureSettings_.detectionRange;
            RE::NiUpdateData updateData{};
            updateData.time = 0.0f;
            updateData.flags = RE::NiUpdateData::Flag::kDirty;
            marker->Update(updateData);
        }
    }

    bool HeldBookReadingRuntime::GetActiveHandLeft() const
    {
        if (activeInfo_) {
            return activeInfo_->isLeftHand;
        }
        if (pendingProxyDrop_) {
            return pendingProxyDropHandLeft_;
        }
        return false;
    }
}
