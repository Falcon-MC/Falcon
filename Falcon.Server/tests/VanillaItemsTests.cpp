#include "Core/NBT/Tag.h"
#include "World/Actor/MobEffect.h"
#include "World/Item/EnchantmentHelper.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "World/Item/VanillaItems.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void expect(const Item &item, const char *identifier) {
        require(item.getIdentifier() == identifier,
                std::string("the ") + identifier + " constant gives " + item.getIdentifier());
    }

    template <typename T>
    const T &componentOf(const std::string &identifier) {
        const T *component = ItemDataTable::getComponents(identifier).get<T>();
        require(component != nullptr, identifier + " has no " + T::componentName());
        return *component;
    }

    // every food of the game's item data against what the server loaded from it
    void foodFollowsTheData() {
        int foods = 0;
        for (size_t index = 0; index < ItemNetworkIdTable::getCount(); ++index) {
            const std::string &identifier = ItemNetworkIdTable::getEntries()[index].mIdentifier;
            const Tag *source = ItemNetworkIdTable::findComponent(identifier, "minecraft:food");
            if (source == nullptr)
                continue;

            ++foods;
            const FoodItemComponent &food = componentOf<FoodItemComponent>(identifier);
            require(food.getNutrition() == source->getInt("nutrition")
                            && food.getSaturationModifier() == source->getFloat("saturation_modifier")
                            && food.canAlwaysEat() == (source->getByte("can_always_eat") != 0)
                            && food.getUsingConvertsTo() == source->getString("using_converts_to"),
                    identifier + " does not feed as the data says");
            const Tag *effects = source->get("effects");
            require(food.getEffects().size() == (effects == nullptr ? 0 : effects->getList().size()),
                    identifier + " does not have the effects of the data");
        }
        require(foods == 40, "the data does not have its 40 foods");
    }

    void foodValues() {
        struct ExpectedFood {
            const char *mIdentifier;
            int32_t mNutrition;
            float mSaturation;
            float mUseSeconds;
        };
        constexpr ExpectedFood expected[] = {
                {"minecraft:apple", 4, 2.4f, 1.6f},         {"minecraft:baked_potato", 5, 6.0f, 1.6f},
                {"minecraft:beetroot", 1, 1.2f, 1.6f},      {"minecraft:carrot", 3, 3.6f, 1.6f},
                {"minecraft:cooked_beef", 8, 12.8f, 1.6f},  {"minecraft:dried_kelp", 1, 0.2f, 0.8f},
                {"minecraft:glow_berries", 2, 1.2f, 1.6f},  {"minecraft:honey_bottle", 6, 1.2f, 2.0f},
                {"minecraft:sweet_berries", 2, 1.2f, 1.6f},
        };
        for (const ExpectedFood &value: expected) {
            const FoodItemComponent &food = componentOf<FoodItemComponent>(value.mIdentifier);
            require(food.getNutrition() == value.mNutrition
                            && std::fabs(food.getSaturation() - value.mSaturation) < 0.001f,
                    std::string(value.mIdentifier) + " has the wrong food values");
            require(std::fabs(componentOf<UseModifiersItemComponent>(value.mIdentifier).getDuration()
                              - value.mUseSeconds)
                            < 0.001f,
                    std::string(value.mIdentifier) + " takes the wrong time to eat");
        }

        const FoodItemComponent &apple = componentOf<FoodItemComponent>("minecraft:golden_apple");
        require(apple.canAlwaysEat() && apple.getEffects().size() == 2, "the golden apple lost its effects");
        for (const FoodEffect &effect: apple.getEffects()) {
            const bool regeneration = effect.mEffectId == (int32_t) MobEffectId::Regeneration
                                      && effect.mAmplifier == 1 && effect.mDurationTicks == 100;
            const bool absorption = effect.mEffectId == (int32_t) MobEffectId::Absorption && effect.mAmplifier == 0
                                    && effect.mDurationTicks == 2400;
            require(regeneration || absorption, "the golden apple has a wrong effect");
        }
        require(componentOf<FoodItemComponent>("minecraft:honey_bottle").getRemovedEffects()
                        == std::vector<int32_t>{(int32_t) MobEffectId::Poison},
                "the honey bottle does not cure poison");
    }

    // of a hit: the item's own damage and the 1 of the hand
    void toolDamage() {
        struct ExpectedDamage {
            const char *mIdentifier;
            int32_t mDamage;
        };
        constexpr ExpectedDamage expected[] = {
                {"minecraft:copper_axe", 5},    {"minecraft:copper_hoe", 4},      {"minecraft:copper_pickaxe", 4},
                {"minecraft:copper_shovel", 3}, {"minecraft:copper_sword", 6},    {"minecraft:diamond_spear", 5},
                {"minecraft:diamond_sword", 8}, {"minecraft:iron_hoe", 5},        {"minecraft:mace", 6},
                {"minecraft:netherite_axe", 8}, {"minecraft:netherite_sword", 9}, {"minecraft:shears", 0},
                {"minecraft:trident", 9},       {"minecraft:wooden_spear", 2},    {"minecraft:wooden_sword", 5},
        };
        for (const ExpectedDamage &value: expected) {
            const ItemData *data = ItemDataTable::find(value.mIdentifier);
            require(data != nullptr && data->mAttackDamage == value.mDamage,
                    std::string(value.mIdentifier) + " hits with the wrong damage");
        }
    }

    void otherComponents() {
        require(EnchantmentHelper::getEnchantability("minecraft:copper_sword") == 13
                        && EnchantmentHelper::getEnchantability("minecraft:copper_helmet") == 8
                        && EnchantmentHelper::getEnchantability("minecraft:golden_spear") == 22
                        && EnchantmentHelper::getEnchantability("minecraft:mace") == 10,
                "an item has the wrong enchantability");

        require(componentOf<MaxStackSizeItemComponent>("minecraft:straw_bed").getValue() == 16
                        && componentOf<MaxStackSizeItemComponent>("minecraft:white_shulker_box").getValue() == 1
                        && componentOf<MaxStackSizeItemComponent>("minecraft:written_book").getValue() == 16
                        && componentOf<MaxStackSizeItemComponent>("minecraft:stone").getValue() == 64,
                "an item has the wrong stack size");

        require(componentOf<ThrowableItemComponent>("minecraft:wind_charge").getLaunchPower() == 1.5f
                        && componentOf<ProjectileItemComponent>("minecraft:wind_charge").getProjectileType()
                                   == "minecraft:wind_charge_projectile",
                "the wind charge is thrown with the wrong values");
        require(componentOf<FuelItemComponent>("minecraft:wooden_spear").getBurnTimeTicks() == 200,
                "the wooden spear burns for the wrong time");
        require(componentOf<StorageWeightLimitItemComponent>("minecraft:bundle").getLimit() == 64
                        && componentOf<StorageWeightModifierItemComponent>("minecraft:bundle").getModifier() == 4.0f,
                "the bundle has the wrong weights");

        const auto fireResistant = [](const char *identifier) {
            return ItemDataTable::getComponents(identifier).has<FireResistantItemComponent>();
        };
        require(fireResistant("minecraft:netherite_ingot") && fireResistant("minecraft:netherite_spear")
                        && fireResistant("minecraft:ancient_debris") && fireResistant("test:netherite_ring")
                        && !fireResistant("minecraft:netherite_upgrade_smithing_template")
                        && !fireResistant("minecraft:diamond"),
                "fire takes the wrong items");
        require(ItemDataTable::getComponents("minecraft:apple").has<AllowOffHandItemComponent>()
                        && ItemDataTable::getComponents("minecraft:shield").has<AllowOffHandItemComponent>()
                        && !ItemDataTable::getComponents("minecraft:bread").has<AllowOffHandItemComponent>(),
                "the off hand takes the wrong items");
    }
}

// rows added at the head of the item table once shifted every constant by two
int main() {
    try {
        expect(VanillaItems::ACACIA_BOAT(), "minecraft:acacia_boat");
        expect(VanillaItems::DIAMOND_SWORD(), "minecraft:diamond_sword");
        expect(VanillaItems::PAINTING(), "minecraft:painting");
        expect(VanillaItems::ZOMBIE_SPAWN_EGG(), "minecraft:zombie_spawn_egg");
        expect(VanillaItems::ZOMBIE_VILLAGER_SPAWN_EGG(), "minecraft:zombie_villager_spawn_egg");
        require(ItemDataTable::find("minecraft:ice_ball") != nullptr, "the ice ball row is missing");
        foodFollowsTheData();
        foodValues();
        toolDamage();
        otherComponents();
        std::cout << "vanilla item checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
