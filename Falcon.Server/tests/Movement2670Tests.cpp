#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Movement/PostImpulseFallDamageSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/Projectile/ProjectileHitSystem.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Movement 26.70", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        ServerPlayer *mPlayer = nullptr;

        Arena() {
            for (int32_t x = -1; x <= 1; ++x) {
                for (int32_t z = -1; z <= 1; ++z) {
                    // the opened world has generated the chunk its random seed spawns in, and an existing chunk
                    // wins the insert
                    mLevel.dropChunk(x, z);
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
            const NetworkIdentifier id("mover", 7001);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, 7001).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setPosition(Vector3f(0.5f, 80.0f, 0.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &mOwner);
            mPlayer = &player;
        }

        BlockState at(int32_t x, int32_t y, int32_t z) {
            return mLevel.getBlockState(x, y, z);
        }
    };

    // a teleport finds the ground at the destination: none in the air, none where no chunk is loaded
    void teleportGround() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        arena.mLevel.setBlockState(4, 63, 4, BlockState("minecraft:stone"));

        player.setOnGround(false);
        player.teleport(arena.mOwner, Vector3f(4.5f, 64.0f, 4.5f));
        require(player.isOnGround(), "a teleport onto stone left the player in the air");

        player.teleport(arena.mOwner, Vector3f(4.5f, 70.0f, 4.5f));
        require(!player.isOnGround(), "a grounded player teleported into the air stayed grounded");

        player.teleport(arena.mOwner, Vector3f(4.5f, 64.0f, 4.5f));
        player.teleport(arena.mOwner, Vector3f(1000.5f, 64.0f, 1000.5f));
        require(!player.isOnGround(), "a teleport into an unloaded chunk assumed ground");
    }

    // frost walker freezes a circle to the block centres, not a square
    void frostWalkerCircle() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        for (int32_t x = 4; x <= 12; ++x) {
            for (int32_t z = 4; z <= 12; ++z)
                arena.mLevel.setBlockState(x, 63, z, BlockState(BlockNames::WATER));
        }
        arena.mLevel.setBlockState(8, 63, 8, BlockState("minecraft:stone"));
        ItemStack boots = arena.mOwner.createItemStack("minecraft:diamond_boots", 1);
        ItemEnchantments::write(boots, {EnchantmentInstance{EnchantmentIds::FROST_WALKER, 1}});
        player.getInventory().setArmor(PlayerInventory::ARMOR_FEET, boots);

        player.setPosition(Vector3f(8.5f, 64.0f, 8.5f));
        MovementHandler::handleMovement(arena.mOwner, player, Vector3f(8.5f, 64.0f, 8.5f), player.getRotation());
        require(player.isOnGround(), "the player is not standing on the stone");

        const auto frozen = [&](int32_t x, int32_t z) { return arena.at(x, 63, z).mName == "minecraft:frosted_ice"; };
        require(frozen(10, 8) && frozen(8, 6) && frozen(10, 10) && frozen(6, 6), "frost walker missed the circle");
        require(!frozen(11, 8) && !frozen(8, 5), "frost walker reached past its radius along an axis");
        require(!frozen(11, 11) && !frozen(5, 5) && !frozen(11, 10), "frost walker froze the corners of a square");
    }

    // a fast fall reaches the bottom of one block of water in a single move: the water breaks it all the same
    void shallowWaterLanding() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        const auto healthAfterLanding = [&](const BlockState &above) {
            arena.mLevel.setBlockState(8, 63, 8, BlockState("minecraft:stone"));
            arena.mLevel.setBlockState(8, 64, 8, above);
            player.setHealth(20.0f);
            player.setNoDamageTicks(0);
            player.setOnGround(false);
            player.setPosition(Vector3f(8.5f, 66.0f, 8.5f));
            player.setHighestPosition(80.0f);
            player.updateFallDistance();
            MovementHandler::handleMovement(arena.mOwner, player, Vector3f(8.5f, 64.0f, 8.5f), player.getRotation());
            require(player.isOnGround() && player.getFallDistance() == 0.0f, "the fall did not end on the stone");
            return player.getHealth();
        };

        require(healthAfterLanding(BlockState(BlockNames::AIR)) < 20.0f, "a long fall onto stone did not hurt");
        require(healthAfterLanding(WaterBlock::source()) == 20.0f, "a fall into shallow water hurt at its bottom");
    }

    void windChargeLanding() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        arena.mLevel.setBlockState(8, 63, 8, BlockState("minecraft:stone"));
        const auto land = [&](float launch, float peak, float previous, const BlockState &above) {
            arena.mLevel.setBlockState(8, 64, 8, above);
            player.setHealth(20.0f);
            player.setNoDamageTicks(0);
            player.setOnGround(false);
            player.setPosition(Vector3f(8.5f, launch, 8.5f));
            PostImpulseFallDamageSystem::start(player);
            player.setPosition(Vector3f(8.5f, previous, 8.5f));
            player.setHighestPosition(peak);
            player.updateFallDistance();
            MovementHandler::handleMovement(arena.mOwner, player, Vector3f(8.5f, 64.0f, 8.5f), player.getRotation());
            require(player.isOnGround(), "the wind charge landing missed the floor");
            return player.getHealth();
        };
        const BlockState air(BlockNames::AIR);
        require(land(68, 68, 65, air) == 19.0f, "the last block below the launch height was lost");
        require(land(69, 78, 66, air) == 18.0f, "the extra height of the burst counted as a fall");
        require(land(64, 78, 66, air) == 20.0f, "landing at launch height hurt");
        require(land(69, 78, 66, WaterBlock::source()) == 20.0f, "the burst bypassed a water landing");
    }

    // the thrower lands where the pearl was the tick before it hit; the hit point when it never moved
    void enderPearlLanding() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        ServerActor *spawned = arena.mOwner.spawnActor(arena.mLevel, "minecraft:ender_pearl",
                                                       Vector3f(2.5f, 70.0f, 2.5f));
        auto *pearl = dynamic_cast<EnderPearlActor *>(spawned);
        require(pearl != nullptr, "no ender pearl spawned");
        pearl->setOwnerUniqueId(player.getUniqueId());
        ProjectileHit hit;
        hit.mPosition = Vector3f(6.0f, 64.0f, 2.5f);
        hit.mBlock = BlockClipHit{Vector3i(6, 63, 2), hit.mPosition, 1};

        ProjectileHitSystem::strike(arena.mOwner, *pearl, hit);
        require(player.getPosition().x == 6.0f && player.getPosition().y == 64.0f,
                "a pearl that never moved did not land the thrower on its hit");

        pearl->getProjectileData().mMoveStart = Vector3f(5.0f, 65.0f, 2.5f);
        ProjectileHitSystem::strike(arena.mOwner, *pearl, hit);
        require(player.getPosition().x == 5.0f && player.getPosition().y == 65.0f,
                "the thrower landed on the hit instead of where the pearl was before it");

        ServerActor *flying = arena.mOwner.spawnActor(arena.mLevel, "minecraft:ender_pearl",
                                                      Vector3f(-6.5f, 90.0f, -6.5f));
        require(flying != nullptr, "no flying pearl spawned");
        arena.mOwner.tickActors();
        const std::optional<Vector3f> &start = flying->getProjectileData().mMoveStart;
        require(start.has_value() && start->x == -6.5f && start->y == 90.0f && start->z == -6.5f,
                "a moving pearl did not keep where its move began");
    }

    // a spyglass held through a portal stops with the dimension change
    void dimensionChangeStopsItemUse() {
        Arena arena;
        ServerPlayer &player = *arena.mPlayer;
        player.getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:spyglass", 1));
        arena.mOwner.startItemUse(player, player.getInventory().getItemInHand(), 1200);
        require(player.getFlags().get(ActorFlag::UsingItem), "the spyglass use did not start");
        arena.mOwner.changePlayerDimension(player, DimensionType::Nether, Vector3f(0.5f, 64.0f, 0.5f));
        require(player.getDimension() == DimensionType::Nether, "the player did not reach the nether");
        require(!player.getFlags().get(ActorFlag::UsingItem), "the spyglass stayed in use through the portal");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        teleportGround();
        frostWalkerCircle();
        shallowWaterLanding();
        windChargeLanding();
        enderPearlLanding();
        dimensionChangeStopsItemUse();
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "movement 26.70 tests passed" << std::endl;
    return 0;
}
