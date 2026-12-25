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

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const char *const RIDEABLE = "minecraft:rideable";
    const char *const SCALE = "minecraft:scale";
    const char *const STROLL = "minecraft:behavior.random_stroll";
    const char *const FAMILY = "minecraft:type_family";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool near(float value, float expected) {
        return std::fabs(value - expected) <= 0.001f;
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Own components", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        const FalconServerApi &mApi = PluginServerApi::get();

        Arena() {
            for (int32_t x = -1; x <= 1; ++x) {
                for (int32_t z = -1; z <= 1; ++z) {
                    mLevel.dropChunk(x, z);
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
        }

        // no young and no size at random: two of them are the same
        MobActor &golem() {
            const Vector3f position(0.5f, 100.0f, 0.5f);
            auto *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, "minecraft:iron_golem", position));
            require(mob != nullptr, "the golem did not spawn");
            return *mob;
        }

        static FalconEntity *handle(Actor &actor) {
            return reinterpret_cast<FalconEntity *>(&actor);
        }
    };

    void mobs(Arena &arena) {
        const FalconServerApi &api = arena.mApi;
        MobActor &golem = arena.golem();
        MobActor &other = arena.golem();
        const float width = golem.getSize().mWidth;
        require(api.entityHasComponent(Arena::handle(golem), RIDEABLE) == 0
                        && api.entityHasComponent(Arena::handle(golem), STROLL) == 1,
                "a golem does not have the components of its definition");

        require(api.entitySetComponent(Arena::handle(golem), RIDEABLE, R"({"seat_count":1})") == 1
                        && api.entitySetComponent(Arena::handle(golem), SCALE, R"({"value":2.0})") == 1
                        && api.entitySetComponent(Arena::handle(golem), STROLL, nullptr) == 1,
                "a component was refused");
        require(api.entityHasComponent(Arena::handle(golem), RIDEABLE) == 1
                        && api.entityHasComponent(Arena::handle(golem), STROLL) == 0
                        && near(golem.getSize().mWidth, width * 2.0f) && !golem.getComponents().contains(STROLL),
                "the components given do not count");
        require(api.entityHasComponent(Arena::handle(other), RIDEABLE) == 0
                        && api.entityHasComponent(Arena::handle(other), STROLL) == 1
                        && near(other.getSize().mWidth, width),
                "another golem changed too");
        require(api.entityOwnComponentCount(Arena::handle(golem)) == 3
                        && api.entityOwnComponentName(Arena::handle(golem), 0) == std::string(RIDEABLE)
                        && api.entityOwnComponentName(Arena::handle(golem), 3) == nullptr
                        && api.entityOwnComponent(Arena::handle(golem), STROLL) == std::string("null")
                        && api.entityOwnComponent(Arena::handle(golem), FAMILY) == nullptr,
                "the list of the components given is wrong");

        MobActor &loaded = arena.golem();
        loaded.loadNbt(golem.saveNbt());
        require(loaded.getOwnComponents() == golem.getOwnComponents() && loaded.getComponent(RIDEABLE) != nullptr
                        && loaded.getComponent(STROLL) == nullptr && near(loaded.getSize().mWidth, width * 2.0f),
                "the components were not saved with the golem");

        require(api.entitySetComponent(Arena::handle(golem), SCALE, R"({"value":3.0})") == 1
                        && near(golem.getSize().mWidth, width * 3.0f)
                        && api.entityOwnComponentCount(Arena::handle(golem)) == 3,
                "a component given again did not take the place of the first one");
        require(api.entityRemoveComponent(Arena::handle(golem), SCALE) == 1
                        && api.entityRemoveComponent(Arena::handle(golem), SCALE) == 0
                        && api.entityRemoveComponent(Arena::handle(golem), STROLL) == 1
                        && near(golem.getSize().mWidth, width) && golem.getComponent(STROLL) != nullptr,
                "the definition does not count again");
    }

    void refusals(Arena &arena) {
        const FalconServerApi &api = arena.mApi;
        FalconEntity *golem = Arena::handle(arena.golem());
        require(api.entitySetComponent(golem, "rideable", "{}") == 0 && api.entitySetComponent(golem, "", "{}") == 0
                        && api.entitySetComponent(golem, RIDEABLE, "{") == 0
                        && api.entitySetComponent(golem, RIDEABLE, "[]") == 0
                        && api.entitySetComponent(golem, RIDEABLE, "3") == 0
                        && api.entityOwnComponentCount(golem) == 0,
                "a wrong name or a wrong json was taken");
    }

    void players(Arena &arena) {
        const FalconServerApi &api = arena.mApi;
        const NetworkIdentifier id("components", 7401);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 7401).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(arena.mLevel);
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        const auto isVip = [&player]() {
            const std::vector<std::string> &families = player.getDefinition().getTypeFamilies();
            return std::find(families.begin(), families.end(), "vip") != families.end();
        };
        require(!isVip()
                        && api.entitySetComponent(Arena::handle(player), FAMILY, R"({"family":["player","vip"]})") == 1
                        && isVip(),
                "a player did not take a component");
        require(api.entityRemoveComponent(Arena::handle(player), FAMILY) == 1 && !isVip(),
                "a player kept a component taken back");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        Arena arena;
        mobs(arena);
        refusals(arena);
        players(arena);
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "own component tests passed" << std::endl;
    return 0;
}
