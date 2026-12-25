#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const float HIT = 4.0f;
    const float STRONGER_HIT = 6.0f;
    const int32_t DEFAULT_TICKS = 10;
    const int32_t PATIENCE_TICKS = 40;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // what a listener of the damage event was told, and what it asks for: below 0 it asks nothing
    struct Listener {
        int32_t mTold = -1;
        int32_t mAsked = -1;
    };

    void onDamage(FalconEvent *event, void *userData) {
        const FalconServerApi &api = PluginServerApi::get();
        Listener &listener = *static_cast<Listener *>(userData);
        listener.mTold = api.eventImmunityTicks(event);
        if (listener.mAsked >= 0)
            api.eventSetImmunityTicks(event, listener.mAsked);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Hit immunity", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        const FalconServerApi &mApi = PluginServerApi::get();
        ServerPlayer *mPlayer = nullptr;
        MobActor *mMob = nullptr;

        Arena() {
            for (int32_t x = -1; x <= 1; ++x) {
                for (int32_t z = -1; z <= 1; ++z) {
                    mLevel.dropChunk(x, z);
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
            const NetworkIdentifier id("struck", 7201);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, 7201).first->second;
            player.setName("Struck");
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setPosition(Vector3f(1.5f, 100.0f, 0.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &mOwner);
            mPlayer = &player;
            mMob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, "minecraft:zombie", Vector3f(4.5f, 100.0f, 0.5f)));
            require(mMob != nullptr, "the zombie did not spawn");
        }

        bool hit(Actor &target, float damage) {
            return mApi.entityDamage(reinterpret_cast<FalconEntity *>(&target), damage, nullptr, nullptr) != 0;
        }

        // the ticks between a hit that lands and the next equal one that does
        int32_t ticksBetweenHits(Actor &target) {
            target.setHealth(20.0f);
            mApi.entitySetImmunityTicks(reinterpret_cast<FalconEntity *>(&target), 0);
            require(hit(target, HIT), "the first hit did not land");
            int32_t ticks = 0;
            while (!hit(target, HIT)) {
                require(++ticks < PATIENCE_TICKS, "the second hit never landed");
                target.tickCombat();
            }
            return ticks;
        }
    };

    void checkTarget(Arena &arena, Actor &target, const std::string &name) {
        const FalconServerApi &api = arena.mApi;
        FalconEntity *handle = reinterpret_cast<FalconEntity *>(&target);
        require(arena.ticksBetweenHits(target) == DEFAULT_TICKS, name + ": the default immunity is not 10 ticks");

        LoadedPlugin plugin;
        plugin.mDescription.mName = "Immunity";
        plugin.mEnabled = true;
        Listener listener;
        const uint64_t id = api.subscribe(PluginManager::toHandle(plugin), FALCON_EVENT_ENTITY_DAMAGE,
                                          FALCON_PRIORITY_NORMAL, 0, &onDamage, &listener);
        require(arena.ticksBetweenHits(target) == DEFAULT_TICKS && listener.mTold == DEFAULT_TICKS,
                name + ": a listener that asks nothing changed the immunity");
        listener.mAsked = 8;
        require(arena.ticksBetweenHits(target) == 8, name + ": the second hit did not land after the 8 ticks asked");
        require(api.entityImmunityTicks(handle) == 8, name + ": the ticks left are not the ones the hit gave");
        listener.mAsked = 0;
        require(arena.ticksBetweenHits(target) == 0, name + ": 0 ticks left an immunity");
        api.unsubscribe(id);

        target.setHealth(20.0f);
        api.entitySetImmunityTicks(handle, 0);
        require(arena.hit(target, HIT) && !arena.hit(target, HIT), name + ": an equal hit landed during the immunity");
        require(arena.hit(target, STRONGER_HIT), name + ": a stronger hit did not land during the immunity");
        api.entitySetImmunityTicks(handle, 3);
        require(api.entityImmunityTicks(handle) == 3 && !arena.hit(target, STRONGER_HIT),
                name + ": the ticks given were not kept");
        api.entitySetImmunityTicks(handle, -5);
        require(api.entityImmunityTicks(handle) == 0 && arena.hit(target, STRONGER_HIT),
                name + ": the immunity taken away still stopped a hit");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        Arena arena;
        checkTarget(arena, *arena.mMob, "mob");
        checkTarget(arena, *arena.mPlayer, "player");
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "hit immunity tests passed" << std::endl;
    return 0;
}
