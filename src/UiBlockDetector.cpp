#include "PCH.h"

#include "UiBlockDetector.h"

namespace immersive_reading
{
    bool UiBlockDetector::IsUiBlockingHotkeys() const
    {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) {
            return false;
        }

        if (ui->GameIsPaused()) {
            return true;
        }

        const auto* ifs = RE::InterfaceStrings::GetSingleton();
        if (!ifs) {
            return false;
        }

        return ui->IsMenuOpen(ifs->console) ||
            ui->IsMenuOpen(ifs->dialogueMenu) ||
            ui->IsMenuOpen(ifs->inventoryMenu) ||
            ui->IsMenuOpen(ifs->journalMenu) ||
            ui->IsMenuOpen(ifs->mapMenu) ||
            ui->IsMenuOpen(ifs->magicMenu) ||
            ui->IsMenuOpen(ifs->messageBoxMenu) ||
            ui->IsMenuOpen(ifs->sleepWaitMenu) ||
            ui->IsMenuOpen(ifs->statsMenu) ||
            ui->IsMenuOpen(ifs->craftingMenu) ||
            ui->IsMenuOpen(ifs->barterMenu) ||
            ui->IsMenuOpen(ifs->containerMenu) ||
            ui->IsMenuOpen(ifs->favoritesMenu) ||
            ui->IsMenuOpen(ifs->giftMenu) ||
            ui->IsMenuOpen(ifs->lockpickingMenu) ||
            ui->IsMenuOpen(ifs->trainingMenu) ||
            ui->IsMenuOpen(ifs->tweenMenu) ||
            ui->IsMenuOpen(ifs->bookMenu);
    }
}