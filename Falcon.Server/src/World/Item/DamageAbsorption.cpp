#include "World/Item/DamageAbsorption.h"

#include "Protocol/Types/ItemStack.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/DamageCause.h"

#include <cmath>
#include <cstdlib>

namespace {
    // the sum with the item's damage stays in range, and no item lasts this long
    const int32_t MAX_WEAR = 32767;
}

bool DamageAbsorption::absorbs(const ItemStack &item, const ActorDamageSource &source) {
    if (item.isAir() || item.mDefinition == nullptr)
        return false;

    const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(
            item.mDefinition->getIdentifier());
    if (custom == nullptr)
        return false;

    for (const std::string &cause: custom->mAbsorbableCauses) {
        if (DamageCause::matches(cause, source))
            return true;
    }
    return false;
}

int DamageAbsorption::findSlot(const std::array<const ItemStack *, SLOT_COUNT> &slots,
                               const ActorDamageSource &source) {
    // the game shuffles the slots first: with two such items worn, either may take the hit
    std::array<int, SLOT_COUNT> order = {0, 1, 2, 3, 4};
    for (int index = 1; index < SLOT_COUNT; ++index) {
        const int other = std::rand() % (index + 1);
        if (other == index)
            continue;
        order[(size_t) index] = order[(size_t) other];
        order[(size_t) other] = index;
    }

    for (const int slot: order) {
        const ItemStack *item = slots[(size_t) slot];
        if (item != nullptr && absorbs(*item, source))
            return slot;
    }
    return -1;
}

int32_t DamageAbsorption::wearOf(float amount) {
    if (!(amount > 0.0f))
        return 0;
    const float wear = std::ceil(amount);
    return wear >= (float) MAX_WEAR ? MAX_WEAR : (int32_t) wear;
}
