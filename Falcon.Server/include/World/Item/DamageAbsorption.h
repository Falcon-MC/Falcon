#pragma once

#include <array>
#include <cstdint>

class ActorDamageSource;
class ItemStack;

// minecraft:damage_absorption: an item worn in an armor slot takes the whole of a hit of a cause it lists
class DamageAbsorption {
public:
    // head, chest, legs, feet and body: the armor slots in the game's order
    static constexpr int SLOT_COUNT = 5;

    static bool absorbs(const ItemStack &item, const ActorDamageSource &source);

    // the slot of the item taking the hit, -1 when none does
    static int findSlot(const std::array<const ItemStack *, SLOT_COUNT> &slots, const ActorDamageSource &source);

    // the durability the hit costs the item
    static int32_t wearOf(float amount);
};
