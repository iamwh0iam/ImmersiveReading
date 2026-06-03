#include "PCH.h"

#include "Logging.h"
#include "HiggsAdapter.h"
#include "ActiveBookDetector.h"
#include "HeldBookReadingRuntime.h"
#include "SpellIncantationDb.h"

#include <Windows.h>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace
{
    immersive_reading::ActiveBookDetector g_activeDetector{};
    immersive_reading::HeldBookReadingRuntime g_runtime{};
    constexpr std::uint32_t kSerializationUID = 'IRRD';
    constexpr std::uint32_t kProxySessionRecordType = 'PRXY';
    constexpr std::uint32_t kProxySessionRecordVersion = 1;

    struct SerializedProxySessionV1
    {
        RE::FormID originalBookRefrId{ 0 };
        RE::FormID originalBookBaseId{ 0 };
        std::uint32_t isLeftHand{ 0 };
        std::uint32_t modelType{ 0 };
    };

    bool IsTweenMenu(const RE::BSFixedString& menuName)
    {
        const auto* ifs = RE::InterfaceStrings::GetSingleton();
        return ifs && menuName == ifs->tweenMenu;
    }

    bool IsInventoryMenu(const RE::BSFixedString& menuName)
    {
        const auto* ifs = RE::InterfaceStrings::GetSingleton();
        return ifs && menuName == ifs->inventoryMenu;
    }

    struct PendingDroppedBook
    {
        RE::FormID bookBaseId{ 0 };
        RE::NiPoint3 playerPosition{};
    };

    bool g_inventoryMenuOpen{ false };
    std::optional<PendingDroppedBook> g_pendingDroppedBook{};

    float DistanceSquared(const RE::NiPoint3& a, const RE::NiPoint3& b)
    {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        const float dz = a.z - b.z;
        return dx * dx + dy * dy + dz * dz;
    }

    RE::TESObjectREFR* ResolveNearbyDroppedBookRef(RE::TESObjectBOOK* book, const RE::NiPoint3& origin)
    {
        if (!book) {
            return nullptr;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return nullptr;
        }

        constexpr float kScanRadius = 512.0f;
        constexpr float kScanRadiusSq = kScanRadius * kScanRadius;
        RE::TESObjectREFR* bestRef = nullptr;
        float bestDistSq = std::numeric_limits<float>::max();

        cell->ForEachReference([&](RE::TESObjectREFR& ref) {
            if (ref.GetBaseObject() != book) {
                return RE::BSContainer::ForEachResult::kContinue;
            }

            const float distSq = DistanceSquared(ref.GetPosition(), origin);
            if (distSq <= kScanRadiusSq && distSq < bestDistSq) {
                bestDistSq = distSq;
                bestRef = &ref;
            }

            return RE::BSContainer::ForEachResult::kContinue;
        });

        if (bestRef) {
            immersive_reading::log::Info("MAIN",
                "Nearby scan resolved dropped ref refr={} base=0x{:08X} dist={:.1f}",
                static_cast<const void*>(bestRef),
                book->GetFormID(),
                std::sqrt(bestDistSq));
        }

        return bestRef;
    }

    void HandleInventoryMenuClosed()
    {
        g_inventoryMenuOpen = false;
        immersive_reading::log::Info("MAIN",
            "InventoryMenu closed; pendingDroppedBook={}",
            g_pendingDroppedBook ? "yes" : "no");

        if (!g_pendingDroppedBook) {
            g_runtime.ResumeProxyAfterInventoryClose();
            return;
        }

        const auto pending = *g_pendingDroppedBook;
        g_pendingDroppedBook.reset();

        auto* book = RE::TESForm::LookupByID<RE::TESObjectBOOK>(pending.bookBaseId);
        auto* refr = ResolveNearbyDroppedBookRef(book, pending.playerPosition);
        if (book && refr && g_runtime.TryActivateInventoryDroppedBook(refr, book)) {
            return;
        }

        immersive_reading::log::Warn("MAIN", "Inventory dropped book activation failed; resuming previous proxy");
        g_runtime.ResumeProxyAfterInventoryClose();
    }

    class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::MenuOpenCloseEvent* event,
            RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
        {
            if (!event) {
                return RE::BSEventNotifyControl::kContinue;
            }

            if (IsInventoryMenu(event->menuName)) {
                if (event->opening) {
                    g_inventoryMenuOpen = true;
                    g_pendingDroppedBook.reset();
                    return RE::BSEventNotifyControl::kContinue;
                }

                SKSE::GetTaskInterface()->AddUITask([]() {
                    HandleInventoryMenuClosed();
                });
                return RE::BSEventNotifyControl::kContinue;
            }

            if (!IsTweenMenu(event->menuName)) {
                return RE::BSEventNotifyControl::kContinue;
            }

            if (event->opening) {
                if (g_runtime.PauseProxyForInventoryOpen()) {
                    g_activeDetector.ForceClear();
                }
                return RE::BSEventNotifyControl::kContinue;
            }

            if (g_inventoryMenuOpen) {
                return RE::BSEventNotifyControl::kContinue;
            }

            SKSE::GetTaskInterface()->AddUITask([]() {
                g_runtime.ResumeProxyAfterInventoryClose();
            });
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    class ContainerChangedSink final : public RE::BSTEventSink<RE::TESContainerChangedEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESContainerChangedEvent* event,
            RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
        {
            if (!event || !g_inventoryMenuOpen || !g_runtime.IsAutoReadDroppedBooksEnabled()) {
                return RE::BSEventNotifyControl::kContinue;
            }

            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player ||
                event->oldContainer != player->GetFormID() ||
                event->newContainer != 0) {
                return RE::BSEventNotifyControl::kContinue;
            }

            auto* book = RE::TESForm::LookupByID<RE::TESObjectBOOK>(event->baseObj);
            if (!book) {
                return RE::BSEventNotifyControl::kContinue;
            }

            g_pendingDroppedBook = PendingDroppedBook{
                book->GetFormID(),
                player->GetPosition()
            };
            immersive_reading::log::Info("MAIN",
                "ContainerChanged inventory drop candidate base=0x{:08X}",
                book->GetFormID());
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    MenuSink g_menuSink{};
    ContainerChangedSink g_containerChangedSink{};

    std::optional<immersive_reading::ModelType> ParseModelType(std::uint32_t raw)
    {
        switch (raw) {
        case 0:
            return immersive_reading::ModelType::BookStandard;
        case 1:
            return immersive_reading::ModelType::BookTall;
        case 2:
            return immersive_reading::ModelType::Journal;
        case 3:
            return immersive_reading::ModelType::Note;
        default:
            return std::nullopt;
        }
    }

    void OnSerializationSave(SKSE::SerializationInterface* intfc)
    {
        if (!intfc) {
            return;
        }

        const auto state = g_runtime.GetPersistedProxySession();
        if (!state) {
            return;
        }

        if (!intfc->OpenRecord(kProxySessionRecordType, kProxySessionRecordVersion)) {
            immersive_reading::log::Warn("MAIN", "Serialization save: OpenRecord failed");
            return;
        }

        const SerializedProxySessionV1 record{
            state->originalBookRefrId,
            state->originalBookBaseId,
            state->isLeftHand ? 1u : 0u,
            static_cast<std::uint32_t>(state->modelType)
        };
        if (!intfc->WriteRecordData(record)) {
            immersive_reading::log::Warn("MAIN", "Serialization save: WriteRecordData failed");
            return;
        }

        immersive_reading::log::Debug("MAIN", "Serialization save: proxy session stored");
    }

    void OnSerializationLoad(SKSE::SerializationInterface* intfc)
    {
        if (!intfc) {
            return;
        }

        g_runtime.OnRevertGame();

        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;
        while (intfc->GetNextRecordInfo(type, version, length)) {
            if (type != kProxySessionRecordType) {
                if (length > 0) {
                    std::vector<std::uint8_t> skip(length, 0);
                    intfc->ReadRecordData(skip.data(), length);
                }
                continue;
            }

            if (version != kProxySessionRecordVersion) {
                immersive_reading::log::Warn("MAIN", "Serialization load: unsupported record version={}", version);
                if (length > 0) {
                    std::vector<std::uint8_t> skip(length, 0);
                    intfc->ReadRecordData(skip.data(), length);
                }
                continue;
            }

            SerializedProxySessionV1 record{};
            if (length != sizeof(record)) {
                immersive_reading::log::Warn("MAIN",
                    "Serialization load: invalid record length={} expected={}",
                    length,
                    sizeof(record));
                if (length > 0) {
                    std::vector<std::uint8_t> skip(length, 0);
                    intfc->ReadRecordData(skip.data(), length);
                }
                continue;
            }
            if (!intfc->ReadRecordData(record)) {
                immersive_reading::log::Warn("MAIN", "Serialization load: ReadRecordData failed");
                continue;
            }

            RE::FormID resolvedRefrId = 0;
            RE::FormID resolvedBaseId = 0;
            if (!intfc->ResolveFormID(record.originalBookRefrId, resolvedRefrId) ||
                !intfc->ResolveFormID(record.originalBookBaseId, resolvedBaseId)) {
                immersive_reading::log::Warn("MAIN", "Serialization load: ResolveFormID failed");
                continue;
            }
            if (resolvedRefrId == 0 || resolvedBaseId == 0) {
                immersive_reading::log::Warn("MAIN",
                    "Serialization load: resolved IDs invalid refr=0x{:08X} base=0x{:08X}",
                    resolvedRefrId,
                    resolvedBaseId);
                continue;
            }

            const auto modelType = ParseModelType(record.modelType);
            if (!modelType) {
                immersive_reading::log::Warn("MAIN", "Serialization load: invalid model type={}", record.modelType);
                continue;
            }

            g_runtime.QueuePostLoadRestore(immersive_reading::HeldBookReadingRuntime::PersistedProxySession{
                resolvedRefrId,
                resolvedBaseId,
                record.isLeftHand != 0,
                *modelType
            });

            immersive_reading::log::Debug("MAIN",
                "Serialization load: proxy session queued refr=0x{:08X} base=0x{:08X}",
                resolvedRefrId,
                resolvedBaseId);
        }
    }

    void OnSerializationRevert(SKSE::SerializationInterface*)
    {
        g_runtime.OnRevertGame();
    }

    std::filesystem::path GetDataDirectory()
    {
        wchar_t buf[MAX_PATH]{};
        const auto len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return {};
        }
        std::filesystem::path p(buf);
        return p.parent_path() / L"Data";
    }

    bool LogBookCoversPluginStatus()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            immersive_reading::log::Warn("MAIN", "TESDataHandler missing; cannot check Book Covers Skyrim plugin");
            return false;
        }

        constexpr std::string_view kBookCoversPlugin = "Book Covers Skyrim.esp"sv;
        const bool hasBookCovers = dh->GetModIndex(kBookCoversPlugin).has_value();
        return hasBookCovers;
    }

    std::pair<bool, std::size_t> LogSpellIncantationStatus()
    {
        const auto dataDir = GetDataDirectory();
        if (dataDir.empty()) {
            immersive_reading::log::Warn("MAIN", "Data directory missing; cannot check Spell Incantation mod");
            return { false, 0 };
        }

        auto& spellDb = immersive_reading::SpellIncantationDb::GetSingleton();
        spellDb.EnsureInitialized(dataDir);
        const auto filesCount = spellDb.GetLoadedFilesCount();
        return { filesCount > 0, filesCount };
    }

    void OnSkseMessage(SKSE::MessagingInterface::Message* message)
    {
        if (!message) {
            return;
        }

        if (message->type == SKSE::MessagingInterface::kPreLoadGame && g_runtime.HasProxyLoadCleanupState()) {
            immersive_reading::log::Info("MAIN", "kPreLoadGame received: proxy/runtime cleanup");
            g_runtime.PrepareForGameLoad();
            g_activeDetector.ForceClear();
        }

        if (message->type == SKSE::MessagingInterface::kPostLoadGame) {
            bool loadSucceeded = true;
            if (message->dataLen == sizeof(bool)) {
                const auto raw = reinterpret_cast<std::uintptr_t>(message->data);
                if (raw <= 1) {
                    // Some runtimes pass success as sentinel 0/1 in the pointer value itself.
                    loadSucceeded = (raw != 0);
                } else if (message->data) {
                    loadSucceeded = *static_cast<const bool*>(message->data);
                }
            }
            if (loadSucceeded) {
                g_runtime.OnPostLoadGame();
            } else {
                g_runtime.OnRevertGame();
            }
        }

        if (message->type == SKSE::MessagingInterface::kNewGame) {
            g_runtime.OnRevertGame();
        }

        if (message->type == SKSE::MessagingInterface::kPostLoad) {
            const auto handle = SKSE::GetPluginHandle();
            immersive_reading::higgs::Initialize(handle, SKSE::GetMessagingInterface(), g_activeDetector, g_runtime.GetVrInput());
        }

        if (message->type == SKSE::MessagingInterface::kDataLoaded) {
            g_runtime.Initialize();
            if (auto* ui = RE::UI::GetSingleton()) {
                ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_menuSink);
                immersive_reading::log::Debug("MAIN", "Menu event sink registered");
            } else {
                immersive_reading::log::Warn("MAIN", "UI singleton missing; menu event sink not registered");
            }
            if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
                holder->AddEventSink<RE::TESContainerChangedEvent>(&g_containerChangedSink);
                immersive_reading::log::Debug("MAIN", "TESContainerChangedEvent sink registered");
            } else {
                immersive_reading::log::Warn("MAIN", "ScriptEventSourceHolder missing; TESContainerChangedEvent sink not registered");
            }

            const bool hasBookCovers = LogBookCoversPluginStatus();
            const auto [spellAvailable, spellFiles] = LogSpellIncantationStatus();

            immersive_reading::log::Info("MAIN", "Book Covers Skyrim={} | Read The Spell Incantation={} (files={})",
                hasBookCovers ? "True" : "False",
                spellAvailable ? "True" : "False",
                spellFiles);
        }
    }
}

extern "C" __declspec(dllexport) bool SKSEAPI SKSEPlugin_Load(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    immersive_reading::log::Initialize(skse);

    g_activeDetector.SetActiveBookChangedCallback([](const immersive_reading::ActiveBookInfo* info) {
        g_runtime.OnActiveBookChanged(info);
    });

    immersive_reading::log::Debug("MAIN", "SKSEPlugin_Load called");

    auto* messaging = SKSE::GetMessagingInterface();
    if (!messaging) {
        immersive_reading::log::Error("MAIN", "SKSE messaging interface missing");
        return false;
    }

    messaging->RegisterListener(OnSkseMessage);

    auto* serialization = SKSE::GetSerializationInterface();
    if (!serialization) {
        immersive_reading::log::Error("MAIN", "SKSE serialization interface missing");
        return false;
    }
    serialization->SetUniqueID(kSerializationUID);
    serialization->SetSaveCallback(OnSerializationSave);
    serialization->SetLoadCallback(OnSerializationLoad);
    serialization->SetRevertCallback(OnSerializationRevert);

    immersive_reading::log::Info("MAIN", "Plugin loaded successfully");
    return true;
}
