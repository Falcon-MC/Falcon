#include "World/Actor/Mob/Component/MobEquipmentChanged.h"

#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "Protocol/Types/ItemDefinition.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <string_view>

namespace {
    std::string_view identifierOf(const ItemStack &item) {
        return item.isAir() || item.mDefinition == nullptr ? std::string_view()
                                                          : std::string_view(item.mDefinition->getIdentifier());
    }

    void fire(ServerNetworkHandler &owner, MobActor &mob, const json::Value *event) {
        if (event != nullptr && event->isString())
            mob.fireEvent(owner, event->mString);
        else
            EntityEvents::fireTrigger(owner, mob, event);
    }
}

void MobEquipmentChanged::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *slots = mob._fields<EntityDefinitions::OnEquipmentChanged>(
            EntityDefinitions::ComponentId::OnEquipmentChanged);
    if (slots == nullptr || slots->empty())
        return;

    const auto entity = mob.getLevelEntity();
    auto &state = entity ? entity.get_or_emplace<MobEquipmentChangedComponent>() : mob.mDetachedEquipmentChanged;
    if (state.mItems == nullptr)
        state.mItems = std::make_shared<MobEquipmentChangedComponent::SlotItems>();

    // keep the selected slot list and remembered items through callbacks that change groups or transfer the mob
    const auto items = state.mItems;
    for (const auto &slot: *slots) {
        const std::string_view current = identifierOf(mob.getEquipment().getSlot(slot.mSlot));
        auto &previous = (*items)[slot.mSlot];
        if (!previous) {
            // a loaded mob already has the groups its equipped item gave it
            previous.emplace(current);
            continue;
        }
        if (current == *previous)
            continue;

        const bool hadItem = !previous->empty();
        const bool hasItem = !current.empty();
        previous->assign(current);
        if (hadItem)
            fire(owner, mob, slot.mOnUnequip);
        if (hasItem)
            fire(owner, mob, slot.mOnEquip);
    }
}
