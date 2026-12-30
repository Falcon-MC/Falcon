#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/PostImpulseFallDamageSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/MaceItem.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool near(float value, float expected) {
        return std::fabs(value - expected) <= 0.001f;
    }

    // a player with a mace two blocks above an iron golem
    struct Arena {
        ServerNetworkHandler mOwner{"Mace", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        ServerPlayer *mPlayer = nullptr;
        MobActor *mGolem = nullptr;

        Arena() {
            for (int32_t x = -2; x <= 1; x++) {
                for (int32_t z = -2; z <= 1; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }

            const NetworkIdentifier id("mace", 100);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 100).first->second;
            mPlayer->getAttributes() = ActorAttributes::createPlayerDefaults();
            mPlayer->moveToLevel(mLevel);
            mPlayer->setPosition(Vector3f(0.5f, 102.0f, 0.5f));
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->getInventoryManager().attach(mPlayer, &mOwner);
            holdMace({});

            mGolem = &spawn("minecraft:iron_golem", Vector3f(0.5f, 100.0f, 1.5f));
        }

        void holdMace(const std::vector<EnchantmentInstance> &enchantments) {
            ItemStack mace = mOwner.createItemStack("minecraft:mace", 1);
            if (!enchantments.empty())
                ItemEnchantments::write(mace, enchantments);
            mPlayer->getInventory().setItem(mPlayer->getInventory().getSelectedSlot(), std::move(mace));
        }

        MobActor &spawn(const char *identifier, const Vector3f &position) {
            auto *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position));
            require(mob != nullptr, std::string(identifier) + " did not spawn");
            return *mob;
        }

        // what the golem loses to a hit after that fall, 0 for a hit from the ground
        float hit(float fall) {
            mPlayer->setOnGround(fall <= 0.0f);
            mPlayer->setMotion(Vector3f(0.0f, fall > 0.0f ? -0.5f : 0.0f, 0.0f));
            mPlayer->setHighestPosition(mPlayer->getPosition().y + fall);
            mPlayer->updateFallDistance();
            mGolem->setHealth(100.0f);
            mGolem->setNoDamageTicks(0);
            mPlayer->attackActor(mOwner, mGolem->getRuntimeId(), false);
            return 100.0f - mGolem->getHealth();
        }
    };

    void damage() {
        require(MaceItem::computeSmashDamage(1.5f) == 0.0f, "a fall of a block and a half smashed");
        require(near(MaceItem::computeSmashDamage(2.5f), 10.0f), "the first three blocks do not add 4 each");
        require(near(MaceItem::computeSmashDamage(6.0f), 18.0f), "the next five do not add 2 each");
        require(near(MaceItem::computeSmashDamage(20.0f), 34.0f), "the blocks beyond do not add 1 each");

        Arena arena;
        require(near(arena.hit(0.0f), 6.0f), "a mace does not hit for 6 from the ground");
        // half as much again: a hit in a fall is critical, the smash with it
        require(near(arena.hit(1.0f), 9.0f), "a hit after a short fall is not a critical one");
        require(near(arena.hit(3.0f), 27.0f), "a smash after three blocks does not deal 27");
        require(near(arena.hit(10.0f), 45.0f), "a smash after ten blocks does not deal 45");
        arena.holdMace({{EnchantmentIds::DENSITY, 5}});
        require(near(arena.hit(4.0f), 45.0f), "density does not add half a point per level and block");
    }

    void stopsTheFall() {
        Arena arena;
        arena.hit(1.0f);
        require(arena.mPlayer->getMotion().y < 0.0f && !PostImpulseFallDamageSystem::startHeight(*arena.mPlayer).has_value(),
                "a hit too short to smash stopped the fall");
        arena.hit(6.0f);
        require(arena.mPlayer->getMotion().y == 0.0f, "the smash did not stop the fall");
        require(PostImpulseFallDamageSystem::startHeight(*arena.mPlayer) == 102.0f, "the landing does not count from the hit");
    }

    void pushesAround() {
        Arena arena;
        MobActor &pig = arena.spawn("minecraft:pig", Vector3f(2.0f, 100.0f, 1.5f));
        MobActor &far = arena.spawn("minecraft:pig", Vector3f(8.5f, 100.0f, 1.5f));
        pig.setMotion(Vector3f());
        far.setMotion(Vector3f());
        arena.hit(6.0f);
        // a block and a half away: (2.5 - 1.5) * 0.6
        require(near(pig.getMotion().x, 0.6f) && near(pig.getMotion().y, 0.6f), "the smash did not push the pig beside");
        require(far.getMotion().y == 0.0f, "the smash pushed a pig out of reach");
    }

    float launchOf(int32_t level, float fall) {
        Arena arena;
        arena.holdMace({{EnchantmentIds::WIND_BURST, level}});
        arena.hit(fall);
        return arena.mPlayer->getMotion().y;
    }

    void launches() {
        require(near(launchOf(1, 3.0f), 1.1f), "the first level does not launch at 1.1");
        require(near(launchOf(2, 3.0f), 1.63f), "the second level does not launch at 1.63");
        require(near(launchOf(3, 3.0f), 2.06f), "the third level does not launch at 2.06");
        require(near(launchOf(3, 20.0f), 2.06f), "a longer fall changed the launch");
        require(launchOf(3, 1.2f) < 0.0f, "a hit too short to smash launched the player");

        Arena arena;
        arena.holdMace({{EnchantmentIds::WIND_BURST, 1}});
        arena.hit(3.0f);
        require(!PostImpulseFallDamageSystem::startHeight(*arena.mPlayer).has_value(), "the landing after a launch does not hurt");
        require(arena.mPlayer->getFallDistance() == 0.0f, "the fall before the launch still counts");
    }

    void countsTheFall() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        player.setOnGround(false);
        player.resetFallDistance();
        player.setPosition(Vector3f(0.5f, 96.0f, 0.5f));
        MovementHandler::trackFall(player, false, -6.0f);
        require(near(player.getFallDistance(), 6.0f), "the fall was not counted");

        player.setPosition(Vector3f(0.5f, 97.0f, 0.5f));
        MovementHandler::trackFall(player, false, 1.0f);
        require(player.getFallDistance() == 0.0f, "going up did not end the fall");

        player.addEffect({MobEffectId::SlowFalling, 200, 0});
        player.setPosition(Vector3f(0.5f, 94.0f, 0.5f));
        MovementHandler::trackFall(player, false, -3.0f);
        require(player.getFallDistance() == 0.0f, "falling slowly counted as a fall");
        player.removeEffect(MobEffectId::SlowFalling);

        player.setFlying(true);
        player.setPosition(Vector3f(0.5f, 90.0f, 0.5f));
        MovementHandler::trackFall(player, false, -7.0f);
        require(player.getFallDistance() == 0.0f, "flying down counted as a fall");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-mace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        damage();
        stopsTheFall();
        pushesAround();
        launches();
        countsTheFall();
        std::cout << "mace checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
