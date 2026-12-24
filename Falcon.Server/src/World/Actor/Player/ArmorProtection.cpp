#include "World/Actor/Player/ArmorProtection.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/DamageCause.h"
#include "World/Item/BodyArmor.h"
#include "World/Item/Components/ItemComponentTypes.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemEnchantments.h"

#include <algorithm>
#include <cstdlib>

namespace {
    const float FULL_SHARE = 25.0f;
    const float MOST_POINTS = 20.0f;
    const float MOST_SHARE = 0.8f;
    const float LEAST_POINTS_SHARE = 0.2f;
    const float HELMET_SHARE = 0.75f;
    const int MOST_ENCHANTMENT_POINTS = 20;
    const float ENCHANTMENT_POINT_SHARE = 0.04f;

    int enchantmentPoints(const ItemStack &piece, const ActorDamageSource &source) {
        int points = ItemEnchantments::getLevel(piece, EnchantmentIds::PROTECTION);
        if (DamageCause::isFire(source))
            points += 2 * ItemEnchantments::getLevel(piece, EnchantmentIds::FIRE_PROTECTION);
        if (DamageCause::isFall(source))
            points += 3 * ItemEnchantments::getLevel(piece, EnchantmentIds::FEATHER_FALLING);
        if (DamageCause::matches("entity_explosion", source) || DamageCause::matches("block_explosion", source))
            points += 2 * ItemEnchantments::getLevel(piece, EnchantmentIds::BLAST_PROTECTION);
        if (DamageCause::matches("projectile", source))
            points += 2 * ItemEnchantments::getLevel(piece, EnchantmentIds::PROJECTILE_PROTECTION);
        return points;
    }
}

float ArmorProtection::apply(const ItemStack *armor, size_t count, float amount, const ActorDamageSource &source) {
    int points = 0;
    int toughness = 0;
    int enchantments = 0;
    for (size_t slot = 0; slot < count; ++slot) {
        const ItemStack &piece = armor[slot];
        if (piece.isAir() || piece.mDefinition == nullptr)
            continue;

        points += getPoints(piece);
        toughness += getToughness(piece);
        enchantments += enchantmentPoints(piece, source);
    }

    if (DamageCause::isReducedByArmor(source)) {
        // the head is the first slot
        if (DamageCause::fallsOnHead(source) && count > 0 && !armor[0].isAir())
            amount *= HELMET_SHARE;
        // a strong blow goes through armor, toughness holds it back
        const float left = (float) points - amount / (2.0f + (float) toughness * 0.25f);
        float share = left > MOST_POINTS ? MOST_SHARE
                                         : std::max(left, (float) points * LEAST_POINTS_SHARE) / FULL_SHARE;
        // breach
        share = std::clamp(share - (1.0f - source.mArmorEfficiency), 0.0f, 1.0f);
        amount *= 1.0f - share;
    }

    if (DamageCause::isReducedByEnchantments(source))
        amount *= 1.0f - (float) std::min(enchantments, MOST_ENCHANTMENT_POINTS) * ENCHANTMENT_POINT_SHARE;
    return amount;
}

int ArmorProtection::getPoints(const ItemStack &item) {
    if (item.isAir() || item.mDefinition == nullptr)
        return 0;

    if (const BodyArmorData *body = BodyArmor::find(item))
        return body->mPoints;

    if (const CustomItemDefinition *custom =
                CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier()))
        return custom->mWearableSlot == ArmorSlot::None ? 0 : custom->mProtection;

    const ItemData *data = ItemDataTable::find(item.mDefinition->getIdentifier());
    return data == nullptr ? 0 : data->mArmorPoints;
}

int ArmorProtection::wearOf(float amount) {
    return std::max(1, (int) amount / 4);
}

int ArmorProtection::helmetWearOf(float amount) {
    const float roll = (float) std::rand() / ((float) RAND_MAX + 1.0f);
    return (int) (amount * (4.0f + 2.0f * roll));
}

bool ArmorProtection::isWornBy(const ItemStack &item, const ActorDamageSource &source) {
    if (item.isAir() || item.mDefinition == nullptr)
        return false;
    if (!DamageCause::isFire(source))
        return true;

    const FireResistantItemComponent *component =
            ItemDataTable::getComponents(item.mDefinition->getIdentifier()).get<FireResistantItemComponent>();
    return component == nullptr || !component->isFireResistant();
}

int ArmorProtection::getToughness(const ItemStack &item) {
    if (item.isAir() || item.mDefinition == nullptr)
        return 0;

    if (const BodyArmorData *body = BodyArmor::find(item))
        return body->mToughness;

    if (CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier()) != nullptr)
        return 0;

    const ItemData *data = ItemDataTable::find(item.mDefinition->getIdentifier());
    return data == nullptr ? 0 : data->mArmorToughness;
}
