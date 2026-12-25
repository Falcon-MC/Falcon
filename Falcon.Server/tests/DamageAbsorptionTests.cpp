#include "Core/Json/Json.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/DamageAbsorption.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
    const char *const FALL_PLATE = "test:fall_plate";
    const char *const ALL_PLATE = "test:all_plate";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void registerPlate(const char *identifier, const char *components) {
        CustomItemDefinition plate;
        plate.mIdentifier = identifier;
        plate.mMaxStackSize = 1;
        const std::unique_ptr<json::Value> parsed = json::parse(components);
        require(parsed != nullptr, std::string("bad test JSON for ") + identifier);
        CustomContentRegistry::readItemComponents(plate, parsed.get());
        ItemDefinitionRegistry items;
        require(CustomContentRegistry::getInstance().registerItem(plate, items) != nullptr,
                std::string(identifier) + " did not register");
    }

    ItemStack plate(const char *identifier, int32_t damage = 0) {
        ItemStack item;
        item.mDefinition = std::make_shared<ItemDefinition>(identifier, 1, true, Tag());
        item.mCount = 1;
        item.mDamage = damage;
        return item;
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Damage absorption", "", 1};
        Level *mLevel = nullptr;

        Arena() {
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            mLevel->dropChunk(0, 0);
            mLevel->insertChunk(LevelChunk(0, 0)).setPopulated(true);
        }

        ServerPlayer &player() {
            const NetworkIdentifier id("9001", 9001);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, 9001).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(*mLevel);
            player.setPosition(Vector3f(1.5f, 100.0f, 0.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            return player;
        }

        DamageResult hurt(ServerPlayer &player, float amount, const char *deathMessageKey) {
            player.setHealth(20.0f);
            player.setNoDamageTicks(0);
            return mOwner.hurt(player, amount, ActorDamageSource::environment(deathMessageKey, player.getName()));
        }
    };

    // the component reads its causes, and needs a durability to wear down
    void definitions() {
        registerPlate(FALL_PLATE, R"({"minecraft:durability":{"max_durability":10},
                                      "minecraft:damage_absorption":{"absorbable_causes":["fall"]}})");
        registerPlate(ALL_PLATE, R"({"minecraft:durability":{"max_durability":10},
                                     "minecraft:damage_absorption":{"absorbable_causes":["all"]}})");

        CustomItemDefinition fragile;
        fragile.mIdentifier = "test:fragile_plate";
        const std::unique_ptr<json::Value> components =
                json::parse(R"({"minecraft:damage_absorption":{"absorbable_causes":["all"]}})");
        CustomContentRegistry::readItemComponents(fragile, components.get());
        require(fragile.mAbsorbableCauses.empty(), "an item without durability absorbs damage");

        const ActorDamageSource fall = ActorDamageSource::environment("death.fell.accident.generic", "Steve");
        const ActorDamageSource lava = ActorDamageSource::environment("death.attack.lava", "Steve");
        require(DamageAbsorption::absorbs(plate(FALL_PLATE), fall), "the fall plate does not take a fall");
        require(!DamageAbsorption::absorbs(plate(FALL_PLATE), lava), "the fall plate takes lava");
        require(DamageAbsorption::absorbs(plate(ALL_PLATE), lava), "an all plate does not take lava");

        require(DamageAbsorption::wearOf(3.2f) == 4, "the wear is not the hit rounded up");
        require(DamageAbsorption::wearOf(4.0f) == 4, "a whole hit is not worn as it is");
    }

    // the worn item takes the whole hit and pays it in durability, rounded up
    void wornByPlayer() {
        Arena arena;
        ServerPlayer &player = arena.player();
        PlayerInventory &inventory = player.getInventory();

        inventory.setArmor(PlayerInventory::ARMOR_TORSO, plate(FALL_PLATE));
        require(arena.hurt(player, 3.4f, "death.fell.accident.generic") == DamageResult::Absorbed,
                "the fall was not absorbed");
        require(player.getHealth() == 20.0f, "the absorbed fall took health");
        require(inventory.getArmor(PlayerInventory::ARMOR_TORSO).mDamage == 4, "the plate did not wear by 4");

        require(arena.hurt(player, 3.0f, "death.attack.lava") == DamageResult::Dealt, "lava was not dealt");
        require(player.getHealth() < 20.0f, "the fall plate absorbed lava");

        // what the item cannot pay is not dealt either
        inventory.setArmor(PlayerInventory::ARMOR_TORSO, plate(FALL_PLATE, 9));
        require(arena.hurt(player, 15.0f, "death.fell.accident.generic") == DamageResult::Absorbed,
                "the last use did not absorb");
        require(player.getHealth() == 20.0f, "the excess of the hit went through");
        require(inventory.getArmor(PlayerInventory::ARMOR_TORSO).isAir(), "the worn out plate did not break");

        // the body slot counts as an armor slot
        inventory.setBodyArmor(plate(ALL_PLATE));
        require(arena.hurt(player, 2.0f, "death.attack.lava") == DamageResult::Absorbed,
                "the body slot did not absorb");
        require(inventory.getBodyArmor().mDamage == 2, "the body plate did not wear");
    }

    // Unbreaking sparing the item no longer lets the hit through
    void unbreakingStillAbsorbs() {
        Arena arena;
        ServerPlayer &player = arena.player();
        ItemStack worn = plate(FALL_PLATE);
        ItemEnchantments::write(worn, {{EnchantmentIds::UNBREAKING, 255}});
        player.getInventory().setArmor(PlayerInventory::ARMOR_FEET, worn);

        for (int fall = 0; fall < 20; ++fall) {
            require(arena.hurt(player, 1.0f, "death.fell.accident.generic") == DamageResult::Absorbed,
                    "a fall Unbreaking spared the plate from went through");
            require(player.getHealth() == 20.0f, "a fall took health through the plate");
        }
    }

    // mobs absorb the same way, through their armor and body slots
    void wornByMob() {
        Arena arena;
        MobActor *zombie = dynamic_cast<MobActor *>(
                arena.mOwner.spawnActor(*arena.mLevel, "minecraft:zombie", Vector3f(0.5f, 100.0f, 0.5f)));
        require(zombie != nullptr, "no zombie spawned");
        zombie->getEquipment().setSlot(MobEquipment::HEAD, plate(ALL_PLATE));

        const float health = zombie->getHealth();
        require(arena.mOwner.damageActor(*zombie, 3.0f, nullptr), "the absorbed hit did not land");
        require(zombie->getHealth() == health, "the zombie lost health through the plate");
        require(zombie->getEquipment().getSlot(MobEquipment::HEAD).mDamage == 3, "the zombie's plate did not wear");
    }
}

int main() {
    try {
        definitions();
        wornByPlayer();
        unbreakingStillAbsorbs();
        wornByMob();
        std::cout << "damage absorption checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
