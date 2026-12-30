#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/GlidingCollisionDamageSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Vehicle/BoatActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void approx(const Vector3f &actual, const Vector3f &expected, const std::string &message) {
        require(std::fabs(actual.x - expected.x) < 1.0e-4f && std::fabs(actual.y - expected.y) < 1.0e-4f
                        && std::fabs(actual.z - expected.z) < 1.0e-4f,
                message + ": " + std::to_string(actual.x) + " " + std::to_string(actual.y) + " "
                        + std::to_string(actual.z));
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Block contact", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Arena() {
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
        }

        MobActor &spawn(const char *identifier, const Vector3f &position) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position));
            require(mob != nullptr, std::string(identifier) + " did not spawn");
            mob->startDefinition(mOwner);
            mob->setMotion(Vector3f());
            return *mob;
        }

        void fallFrom(MobActor &mob, float height) {
            mob.setHighestPosition(mob.getPosition().y + height);
            mob.updateFallDistance();
        }
    };

    BlockState bush(int32_t growth) {
        const BlockState young = VanillaBlocks::fromIdentifier("minecraft:sweet_berry_bush")->toBlockState();
        Tag states = young.mStates;
        states.putInt("growth", growth);
        return BlockState(young.mName, states);
    }

    void thornsHurtWhatMoves() {
        Arena arena;
        const Vector3f middle(0.5f, 64.0f, 0.5f);
        arena.mLevel.setBlockState(0, 64, 0, bush(3));

        MobActor &cow = arena.spawn("minecraft:cow", middle);
        const float health = cow.getHealth();
        BlockContactSystem::tick(arena.mOwner, cow);
        Vector3f slowdown;
        require(cow.getHealth() == health, "a cow standing still in a bush was hurt");
        require(cow.takeStuckMultiplier(slowdown) && slowdown == Vector3f(0.8f, 0.75f, 0.8f),
                "the bush did not slow the cow");
        cow.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        BlockContactSystem::tick(arena.mOwner, cow);
        require(cow.getHealth() == health - 1.0f, "a cow walking through a bush was not hurt by 1");

        MobActor &fox = arena.spawn("minecraft:fox", middle);
        const float foxHealth = fox.getHealth();
        fox.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        BlockContactSystem::tick(arena.mOwner, fox);
        require(fox.getHealth() == foxHealth && fox.takeStuckMultiplier(slowdown),
                "a fox was hurt by a bush, or not slowed");

        arena.mLevel.setBlockState(0, 64, 0, bush(0));
        MobActor &sheep = arena.spawn("minecraft:sheep", middle);
        const float sheepHealth = sheep.getHealth();
        sheep.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        BlockContactSystem::tick(arena.mOwner, sheep);
        require(sheep.getHealth() == sheepHealth && sheep.takeStuckMultiplier(slowdown),
                "a young bush hurt, or did not slow");
    }

    // the top hurts as the sides do
    void cactusHurtsOnTop() {
        Arena arena;
        arena.mLevel.setBlockState(0, 63, 0, VanillaBlocks::CACTUS().toBlockState());
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 64.0f, 0.5f));
        const float health = cow.getHealth();
        cow.setOnGround(false);
        BlockContactSystem::tick(arena.mOwner, cow);
        require(cow.getHealth() == health, "a cow jumping over a cactus was hurt");
        cow.setOnGround(true);
        BlockContactSystem::tick(arena.mOwner, cow);
        require(cow.getHealth() == health - 1.0f, "a cow standing on a cactus was not hurt by 1");
    }

    void slowestBlockWins() {
        Arena arena;
        const Vector3f middle(0.5f, 64.0f, 0.5f);
        arena.mLevel.setBlockState(0, 64, 0, BlockState("minecraft:web"));
        arena.mLevel.setBlockState(0, 65, 0, BlockState("minecraft:powder_snow"));

        // tall enough for both
        MobActor &creeper = arena.spawn("minecraft:creeper", middle);
        arena.fallFrom(creeper, 6.0f);
        BlockContactSystem::tick(arena.mOwner, creeper);
        Vector3f slowdown;
        require(creeper.takeStuckMultiplier(slowdown) && slowdown == Vector3f(0.25f, 0.05f, 0.25f),
                "powder snow over a web undid the web's slowdown");
        require(creeper.getFallDistance() == 0.0f, "a web did not break the fall");

        // immune in its definition: neither slowed nor caught
        MobActor &spider = arena.spawn("minecraft:cave_spider", middle);
        arena.fallFrom(spider, 6.0f);
        BlockContactSystem::tick(arena.mOwner, spider);
        require(!spider.takeStuckMultiplier(slowdown) && spider.getFallDistance() == 6.0f,
                "a web slowed a cave spider or broke its fall");
    }

    void honeySlowsAlongItsSide() {
        Arena arena;
        arena.mLevel.setBlockState(1, 64, 0, BlockState("minecraft:honey_block"));
        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 64.2f, 0.5f));
        // the honey starts 1/16 in its block
        cow.setPosition(Vector3f(1.0625f - cow.getSize().mWidth * 0.5f, 64.2f, 0.5f));
        cow.setMotion(Vector3f(0.1f, -0.5f, 0.2f));
        arena.fallFrom(cow, 6.0f);
        BlockContactSystem::tick(arena.mOwner, cow);
        approx(cow.getMotion(), Vector3f(0.04f, -0.12f, 0.08f), "the slide along honey");
        require(cow.getFallDistance() == 0.0f, "a slide along honey did not break the fall");
    }

    void boatsBreakLilyPads() {
        Arena arena;
        const auto padAt = [&arena] { return arena.mLevel.getBlockState(0, 64, 0).mName; };
        arena.mLevel.setBlockState(0, 63, 0, VanillaBlocks::WATER().toBlockState());
        arena.mLevel.setBlockState(0, 64, 0, VanillaBlocks::WATERLILY().toBlockState());

        MobActor &cow = arena.spawn("minecraft:cow", Vector3f(0.5f, 64.0f, 0.5f));
        BlockContactSystem::tick(arena.mOwner, cow);
        require(padAt() == "minecraft:waterlily", "a cow broke a lily pad");

        ServerActor *boat = arena.mOwner.spawnActor(arena.mLevel, BoatActor::BOAT, Vector3f(0.5f, 63.9f, 0.5f));
        require(boat != nullptr, "the boat did not spawn");
        boat->setMotion(Vector3f(0.4f, -0.2f, 0.2f));
        BlockContactSystem::tick(arena.mOwner, *boat);
        require(padAt() == BlockNames::AIR, "a boat did not break the lily pad");
        approx(boat->getMotion(), Vector3f(0.2f, -0.1f, 0.1f), "the boat after a lily pad");
    }

    void wallsHurtGliders() {
        require(std::fabs(GlidingCollisionDamageSystem::damageOf(1.0f, 0.2f) - 5.0f) < 1.0e-4f,
                "losing 0.8 of its speed to a wall did not cost 5");
        require(GlidingCollisionDamageSystem::damageOf(0.4f, 0.2f) < 0.0f, "a brush against a wall hurt");
    }

    void spectatorsGoThroughEveryBlock() {
        Arena arena;
        arena.mLevel.setBlockState(0, 64, 0, BlockState("minecraft:powder_snow"));
        const NetworkIdentifier id("ghost", 4201);
        ServerPlayer &player = arena.mOwner.getPlayers().try_emplace(id, id, 4201).first->second;
        player.moveToLevel(arena.mLevel);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(0.5f, 64.0f, 0.5f));

        player.setGameType((int32_t) GameType::Spectator);
        BlockContactSystem::tick(arena.mOwner, player);
        require(!player.touchedFreezingBlock(arena.mOwner.getCurrentTick()), "powder snow touched a spectator");
        player.setGameType((int32_t) GameType::Survival);
        BlockContactSystem::tick(arena.mOwner, player);
        require(player.touchedFreezingBlock(arena.mOwner.getCurrentTick()), "powder snow missed a player");

        // against it, not in it
        arena.mLevel.setBlockState(0, 64, 0, BlockState("minecraft:air"));
        arena.mLevel.setBlockState(1, 64, 0, BlockState("minecraft:powder_snow"));
        player.markInFreezingBlock(-1);
        player.setPosition(Vector3f(0.7f, 64.0f, 0.5f));
        BlockContactSystem::tick(arena.mOwner, player);
        require(!player.touchedFreezingBlock(arena.mOwner.getCurrentTick()), "a box beside a block was inside it");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        thornsHurtWhatMoves();
        cactusHurtsOnTop();
        slowestBlockWins();
        honeySlowsAlongItsSide();
        boatsBreakLilyPads();
        wallsHurtGliders();
        spectatorsGoThroughEveryBlock();
    } catch (const std::exception &error) {
        std::clog << "Block contact regression failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "block contact checks passed\n";
    return 0;
}
