#pragma once

#include "Protocol/Types/ItemStack.h"

#include <cstddef>

class ActorDamageSource;

class ArmorProtection {
public:
    // what armor, then its enchantments leave of the damage; the head is the first piece
    static float apply(const ItemStack *armor, size_t count, float amount, const ActorDamageSource &source);

    // body armor included: its points are not in the item table
    static int getPoints(const ItemStack &item);

    static int getToughness(const ItemStack &item);

    // how much every piece worn wears down under a hit, from its damage before any protection
    static int wearOf(float amount);

    // the rest a helmet takes from what falls on it
    static int helmetWearOf(float amount);

    // fire leaves what cannot burn alone
    static bool isWornBy(const ItemStack &item, const ActorDamageSource &source);
};
