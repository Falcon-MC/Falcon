#include "Server/Commands/GiveCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/CommandItems.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"

#include <algorithm>

GiveCommand::GiveCommand(ServerNetworkHandler &handler)
        : LabelledCommand(handler, "give", "commands.give.description") {}

bool GiveCommand::give(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, const Item &item,
                       std::optional<Ranged<1, 32767>> amount, std::optional<Ranged<0, 32767>> data) {
    std::shared_ptr<ItemDefinition> definition = mHandler.getItemDefinitions().getDefinition(item.getIdentifier());
    if (definition == nullptr || definition->isAir()) {
        sender.sendTranslation("commands.give.item.notFound", {item.getIdentifier()});
        return false;
    }

    // as many stacks as an inventory holds, whatever is asked for
    const int count = std::min<int>(amount.has_value() ? (int) *amount : 1,
                                    item.getMaxStackSize() * PlayerInventory::CONTAINER_SIZE);
    const int damage = data.has_value() ? (int) *data : 0;

    for (ServerPlayer *target: targets) {
        ItemStack stack;
        stack.mDefinition = definition;
        stack.mBlockDefinition = mHandler.getBlockDefinitions().getDefinition(item.getIdentifier());
        stack.mCount = count;
        stack.mDamage = damage;
        CommandItems::applyData(stack, damage);

        std::string error;
        if (!CommandItems::prepareFor(mHandler, *target, stack, error)) {
            sender.sendTranslation(error, {});
            break;
        }

        std::vector<int> touchedSlots;
        const int remaining = target->getInventory().addItemPartial(stack, touchedSlots);
        for (const int slot: touchedSlots)
            target->getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);

        // the player throws what does not fit; one in creative has every item at hand
        if (!target->isCreative()) {
            for (int left = remaining; left > 0; left -= item.getMaxStackSize()) {
                stack.mCount = std::min<int>(left, item.getMaxStackSize());
                mHandler._throwItem(*target, stack);
            }
        }

        sender.sendTranslation("commands.give.success", {item.getName(), std::to_string(count), target->getName()});
    }

    return true;
}
