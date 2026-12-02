#include "World/Level/Storage/Loot/LootCondition.h"
#include "World/Level/Storage/Loot/LootContext.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"

#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>

namespace {
    const char *const DISC = "minecraft:music_disc_lava_chicken";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // how many of 50 kills drop the disc
    int discDrops(const char *table, bool baby, const std::string &vehicle) {
        const LootTable *loot = LootTableRegistry::getInstance().get(table);
        require(loot != nullptr, std::string("no table ") + table);
        std::mt19937 random(7);
        int discs = 0;
        for (int kill = 0; kill < 50; ++kill) {
            LootContext context(random);
            context.mKilledByPlayer = true;
            context.mIsBaby = baby;
            context.mVehicleType = vehicle;
            for (const LootDrop &drop: loot->roll(context))
                discs += drop.mIdentifier == DISC ? 1 : 0;
        }
        return discs;
    }

    // vanilla zombie and husk_rider give the disc only for a baby riding a chicken (the chicken jockey)
    void lavaChickenDiscOnlyFromChickenJockeys() {
        for (const char *table: {"loot_tables/entities/zombie.json", "loot_tables/entities/husk_rider.json"}) {
            const std::string name(table);
            require(discDrops(table, false, "") == 0, name + ": an adult zombie dropped the disc");
            require(discDrops(table, true, "") == 0, name + ": a baby on foot dropped the disc");
            require(discDrops(table, false, "minecraft:chicken") == 0, name + ": an adult on a chicken dropped the disc");
            require(discDrops(table, true, "minecraft:spider") == 0, name + ": a baby on a spider dropped the disc");
            require(discDrops(table, true, "minecraft:chicken") == 50, name + ": a chicken jockey did not drop the disc");
            // a pack's own chicken is not the vanilla one
            require(discDrops(table, true, "mypack:chicken") == 0, name + ": a baby on a pack's chicken dropped the disc");
        }
    }

    bool passengerOf(const char *entityType, const std::string &vehicle) {
        const std::unique_ptr<json::Value> definition = json::parse(std::string("{\"condition\":\"passenger_of_entity\",\"entity_type\":\"")
                                                   + entityType + "\"}");
        const std::unique_ptr<LootCondition> condition = LootCondition::create(*definition);
        require(condition != nullptr, "passenger_of_entity was not understood");
        std::mt19937 random(3);
        LootContext context(random);
        context.mVehicleType = vehicle;
        return condition->test(context);
    }

    // entity_type without a namespace means the vanilla entity; a pack's entity is only matched by its full name
    void passengerOfEntityKeepsTheNamespace() {
        require(passengerOf("chicken", "minecraft:chicken"), "chicken did not match minecraft:chicken");
        require(passengerOf("minecraft:chicken", "minecraft:chicken"), "minecraft:chicken did not match itself");
        require(!passengerOf("chicken", "mypack:chicken"), "chicken matched mypack:chicken");
        require(!passengerOf("minecraft:chicken", "mypack:chicken"), "minecraft:chicken matched mypack:chicken");
        require(passengerOf("mypack:chicken", "mypack:chicken"), "mypack:chicken did not match itself");
        require(!passengerOf("mypack:chicken", "minecraft:chicken"), "mypack:chicken matched minecraft:chicken");
    }

    int countOf(const char *table, const char *item) {
        const LootTable *loot = LootTableRegistry::getInstance().get(table);
        require(loot != nullptr, std::string("no table ") + table);
        std::mt19937 random(11);
        int found = 0;
        for (int kill = 0; kill < 50; ++kill) {
            LootContext context(random);
            context.mKilledByPlayer = true;
            context.mKillerIdentifier = "minecraft:player";
            for (const LootDrop &drop: loot->roll(context))
                found += drop.mIdentifier == item ? 1 : 0;
        }
        return found;
    }

    // the poppy needs minecraft:has_flower; a golem the roll can't look at doesn't have one
    void copperGolemPoppyOnlyWithAFlower() {
        require(countOf("loot_tables/entities/copper_golem.json", "minecraft:poppy") == 0,
                "a copper golem without a flower dropped a poppy");
    }
}

int main() {
    try {
        lavaChickenDiscOnlyFromChickenJockeys();
        passengerOfEntityKeepsTheNamespace();
        copperGolemPoppyOnlyWithAFlower();
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << std::endl;
        return 1;
    }
    std::cout << "loot condition tests passed" << std::endl;
    return 0;
}
