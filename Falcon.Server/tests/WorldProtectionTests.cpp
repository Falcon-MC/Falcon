#include "Core/Event/EventBus.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/SpawnDenyBlocks.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/PlayerAccess.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Movement/PlayerMovementReplay.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Block/Actor/BeehiveBlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Item/ItemProperties.h"
#include "World/Item/PotionEffects.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PortalBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/FallingBlockSystem.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Explosion.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const Vector3i GROUND(8, 63, 6);
    const Vector3i ABOVE(8, 64, 6);
    const int32_t NORTH = 2;
    const int32_t UP = 1;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a stone floor in a cleared area, a survival operator on it: no spawn protection unless a case drops the rank
    struct Fixture {
        ServerNetworkHandler mOwner{"World protection", "", 1};
        Level &mLevel;
        ServerPlayer *mPlayer = nullptr;
        int mClicks = 0;

        // properties close the world and open another: they come before anything is built in it
        static Level &openWorld(ServerNetworkHandler &owner, const std::string &properties) {
            if (!properties.empty()) {
                const std::filesystem::path path = ServerPaths::getRoot() / "case.properties";
                std::ofstream(path) << "level-seed=1\n" << properties;
                owner.setProperties(PropertiesSettings(path.string()));
            }
            return owner.getWorlds().getDefault().getOverworld();
        }

        explicit Fixture(const std::string &properties = std::string()) : mLevel(openWorld(mOwner, properties)) {
            mLevel.setOwner(&mOwner);
            mLevel.getChunk(0, 0);
            mLevel.getBlockActors().loadChunk(0, 0, {}, mOwner.getCodecContext());
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    for (int y = 60; y <= 75; ++y)
                        mLevel.setBlockState(x, y, z, BlockState(BlockNames::AIR));
                    mLevel.setBlockState(x, 63, z, VanillaBlocks::STONE().toBlockState());
                }
            }

            const NetworkIdentifier id("protection", 4701);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 4701, &mOwner).first->second;
            mPlayer->getAttributes() = ActorAttributes::createPlayerDefaults();
            mPlayer->moveToLevel(mLevel);
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->setGameType((int32_t) GameType::Survival);
            mPlayer->setOp(true);
            mPlayer->setPosition(Vector3f(8.5f, 64.0f, 3.5f));
            mPlayer->getInventoryManager().attach(mPlayer, &mOwner);
        }

        void hold(ItemStack item) {
            mPlayer->getInventory().setItemInHand(std::move(item));
        }

        void click(const Vector3i &position, int32_t face) {
            ItemUseTransaction use;
            use.mBlockFace = face;
            use.mBlockPosition = position;
            use.mItemInHand = mPlayer->getInventory().getItemInHand();
            use.mClientInteractPrediction = ItemUsePredictedResult::Success;
            // never the same click twice: the server drops the second one
            use.mClickPosition = Vector3f(0.5f, 0.3f + 0.01f * (float) ++mClicks, 0.5f);
            BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
        }

        std::string at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z).mName;
        }
    };

    void clicksFollowTheProtections() {
        Fixture fixture;
        const Vector3i lever(ABOVE);
        fixture.mLevel.setSpawnPosition(Vector3i(8, 64, 8));
        const BlockState resting = VanillaBlocks::LEVER().toBlockState();
        fixture.mLevel.setBlockState(lever.x, lever.y, lever.z, resting);
        const auto pulled = [&] {
            return !(fixture.mLevel.getBlockState(lever.x, lever.y, lever.z) == resting);
        };
        fixture.mPlayer->setOp(false);
        fixture.click(lever, UP);
        require(!pulled(), "a player used a block of the protected spawn");
        fixture.mPlayer->setOp(true);
        fixture.click(lever, UP);
        require(pulled(), "an operator could not use a block of the protected spawn");

        // asked for by a server: an operator in survival is held off as well
        const_cast<PropertiesSettings &>(fixture.mOwner.getProperties())
                .setProperty("spawn-protection-operators", "creative");
        fixture.mLevel.setBlockState(lever.x, lever.y, lever.z, resting);
        fixture.click(lever, UP);
        require(!pulled(), "an operator in survival used a block of the protected spawn");
        fixture.mPlayer->setGameType((int32_t) GameType::Creative);
        fixture.click(lever, UP);
        require(pulled(), "an operator in creative could not use a block of the protected spawn");
    }

    // the bees of a nest come out after its breaker, and only when a player breaks it
    void nestsReleaseTheirBeesForPlayers() {
        Fixture fixture;
        const BlockState nest = VanillaBlocks::BEE_NEST().toBlockState();
        const auto build = [&] {
            fixture.mLevel.setBlock(ABOVE, nest, false);
            Tag bee = Tag::ofCompound();
            bee.putString("identifier", "minecraft:bee");
            fixture.mLevel.getBlockActors().getOrCreate<BeehiveBlockActor>(ABOVE).addOccupant("minecraft:bee", bee, 600);
        };
        build();
        BlockActionHandler::destroyBlockByServer(fixture.mOwner, fixture.mLevel, ABOVE, nest, true, ItemStack::air());
        fixture.mLevel.getBlockActors().tick(fixture.mOwner);
        require(fixture.mOwner.getActors().empty(), "a nest no player broke let its bees out");

        build();
        VanillaBlocks::fromState(nest)->onPlayerWillDestroy(fixture.mOwner, *fixture.mPlayer, fixture.mLevel, ABOVE, nest);
        require(fixture.mOwner.getActors().size() == 1, "a nest a player broke kept its bees");
    }

    void bucketsFollowTheProtections() {
        Fixture fixture;
        fixture.hold(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));

        fixture.mPlayer->setGameType((int32_t) GameType::Adventure);
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a bucket was emptied in adventure mode");
        fixture.mPlayer->setGameType((int32_t) GameType::Survival);

        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState("minecraft:deny"));
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a bucket was emptied over a deny block");
        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState(BlockNames::AIR));

        // the clicked block is outside the protected spawn, the one in front of it inside
        fixture.mLevel.setSpawnPosition(Vector3i(8, 64, ABOVE.z - 16));
        const Vector3i outside(ABOVE.x, ABOVE.y, ABOVE.z + 1);
        fixture.mLevel.setBlockState(outside.x, outside.y, outside.z, VanillaBlocks::STONE().toBlockState());
        fixture.mPlayer->setOp(false);
        fixture.click(outside, NORTH);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a bucket was emptied into the protected spawn");
        fixture.mPlayer->setOp(true);

        fixture.mLevel.setBlockState(ABOVE.x, ABOVE.y, ABOVE.z, BlockState("minecraft:end_portal"));
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:end_portal", "a bucket replaced an end portal");
        fixture.mLevel.setBlockState(ABOVE.x, ABOVE.y, ABOVE.z, BlockState(BlockNames::AIR));

        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:water", "a bucket no longer empties where it may");
    }

    void toolsFollowAdventureMode() {
        Fixture fixture;
        fixture.mPlayer->setGameType((int32_t) GameType::Adventure);
        fixture.mLevel.setBlockState(GROUND.x, GROUND.y, GROUND.z, BlockState(BlockNames::GRASS_BLOCK));

        ItemStack hoe = fixture.mOwner.createItemStack("minecraft:iron_hoe", 1);
        fixture.hold(hoe);
        fixture.click(GROUND, UP);
        require(fixture.at(GROUND) == BlockNames::GRASS_BLOCK, "a hoe tilled in adventure mode");

        hoe.mCanPlace.push_back(BlockNames::GRASS_BLOCK);
        fixture.hold(hoe);
        fixture.click(GROUND, UP);
        require(fixture.at(GROUND) == "minecraft:farmland", "a hoe did not till a block its can_place_on names");

        fixture.mLevel.setBlockState(GROUND.x, GROUND.y, GROUND.z, BlockState("minecraft:obsidian"));
        fixture.hold(fixture.mOwner.createItemStack("minecraft:end_crystal", 1));
        fixture.click(GROUND, UP);
        require(fixture.mPlayer->getInventory().getItemInHand().isAir(),
                "an end crystal was refused in adventure mode");
    }

    void allowAndDenyBlocksDecide() {
        Fixture fixture;
        // out of the protected spawn
        fixture.mLevel.setSpawnPosition(Vector3i(500, 64, 500));
        const auto mayMine = [&] {
            return BlockActionHandler::canBreakBlock(fixture.mOwner, *fixture.mPlayer, GROUND);
        };

        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState("minecraft:deny"));
        fixture.mPlayer->setGameType((int32_t) GameType::Creative);
        fixture.mPlayer->setOp(false);
        require(!mayMine(), "creative alone got past a deny block");
        fixture.mPlayer->setOp(true);
        require(mayMine(), "an operator in creative was stopped by a deny block");
        fixture.mPlayer->setGameType((int32_t) GameType::Survival);
        require(!mayMine(), "an operator in survival got past a deny block");

        fixture.mPlayer->setGameType((int32_t) GameType::Adventure);
        fixture.mPlayer->setOp(false);
        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState(BlockNames::AIR));
        require(!mayMine(), "adventure mode mined a block no item names");
        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState("minecraft:allow"));
        require(mayMine(), "an allow block did not let adventure mode mine");
        fixture.hold(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:water", "an allow block did not let adventure mode build");
    }

    void lockedItemsStayInTheirSlot() {
        Fixture fixture;
        ItemStack shield = fixture.mOwner.createItemStack("minecraft:shield", 1);
        ItemProperties::setLockMode(shield.mTag, ItemLockMode::LockInSlot);
        fixture.hold(shield);
        InventoryHandler::swapOffhand(fixture.mOwner, *fixture.mPlayer);
        require(fixture.mPlayer->getInventory().getOffhand().isAir(), "a locked shield went to the off hand");

        ItemProperties::setLockMode(shield.mTag, ItemLockMode::None);
        fixture.hold(shield);
        InventoryHandler::swapOffhand(fixture.mOwner, *fixture.mPlayer);
        require(!fixture.mPlayer->getInventory().getOffhand().isAir(), "a free shield did not go to the off hand");
    }

    void protectedColumns() {
        Fixture fixture("spawn-protection=5\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(Vector3i(5, 65, 2));
        require(level.isSpawnProtected(Vector3i(10, level.getMinY(), 7))
                        && level.isSpawnProtected(Vector3i(10, level.getMaxY(), 7))
                        && !level.isSpawnProtected(Vector3i(11, 64, 2)) && !level.isSpawnProtected(Vector3i(5, 64, 8)),
                "the protected spawn is no square up to its corners at every height");
        fixture.mPlayer->setOp(false);
        require(!BlockActionHandler::mayChangeBlock(fixture.mOwner, *fixture.mPlayer, ABOVE),
                "a player could build on the protected edge");
        fixture.mPlayer->setOp(true);
        require(BlockActionHandler::mayChangeBlock(fixture.mOwner, *fixture.mPlayer, ABOVE),
                "an operator could not build on the protected edge");
        level.setSpawnPosition(Vector3i(100, 64, 100));
        require(!level.isSpawnProtected(ABOVE), "the old spawn stayed protected");
        require(level.isWithinSpawnRadius(Vector3i(50100, 0, 100), 50000)
                        && !level.isWithinSpawnRadius(Vector3i(50101, 0, 100), 50000),
                "a large spawn radius has the wrong edge");
    }

    // a spawn built around the corner of four blocks: as many blocks on each side of it
    void protectionAroundACorner() {
        Fixture fixture("spawn-protection=1\nspawn-protection-center=corner\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(Vector3i(0, 65, 0));
        for (int32_t x = -3; x <= 3; ++x) {
            for (int32_t z = -3; z <= 3; ++z) {
                const bool inside = (x == -1 || x == 0) && (z == -1 || z == 0);
                require(level.isSpawnProtected(Vector3i(x, 64, z)) == inside,
                        "the four blocks around the corner of the spawn are not the protected ones");
            }
        }
        require(level.isWithinSpawnRadius(Vector3i(0, 64, 0), 0) && !level.isWithinSpawnRadius(Vector3i(-1, 64, 0), 0),
                "a radius of 0 is not the spawn column");
    }

    // the client is shown deny blocks under the protected columns, never where the bottom is open
    void clientSeesDenyBlocks() {
        Fixture fixture("spawn-protection=5\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(Vector3i(5, 65, 2));
        const int32_t bottom = level.getMinY();
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z)
                level.setBlockState(x, bottom, z, BlockState("minecraft:bedrock"));
        }
        level.setBlockState(3, bottom, 3, BlockState(BlockNames::AIR));

        const auto denied = SpawnDenyBlocks::blocksOf(level, 0, 0, true).mStandardBlocks;
        require(denied.size() == 11 * 8 - 1, "the deny blocks do not cover the protected columns");
        for (const BlockChangeEntry &entry: denied) {
            require(entry.mRuntimeId == (uint32_t) BlockState("minecraft:deny").getHash()
                            && entry.mPosition.y == bottom && level.isSpawnProtected(entry.mPosition),
                    "a deny block is out of place");
        }
        const auto real = SpawnDenyBlocks::blocksOf(level, 0, 0, false).mStandardBlocks;
        require(real.size() == denied.size()
                        && real.front().mRuntimeId == (uint32_t) BlockState("minecraft:bedrock").getHash(),
                "an operator does not get the real blocks back");
        require(SpawnDenyBlocks::blocksOf(level, 1, 0, true).mStandardBlocks.empty(),
                "deny blocks were shown outside the spawn");
    }

    void indirectChanges() {
        Fixture fixture("spawn-protection=0\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(ABOVE);
        const Vector3i outside(9, 64, 6);
        require(level.isSpawnProtected(GROUND) && !level.isSpawnProtected(outside),
                "radius zero did not protect exactly the spawn column");
        for (const char *name: {"minecraft:water", "minecraft:lava"}) {
            require(!BlockChangeSystem::allowsFlow(level, outside, ABOVE, BlockState(name))
                            && BlockChangeSystem::allowsFlow(level, outside, Vector3i(10, 64, 6), BlockState(name)),
                    "fluid crossed the boundary or stopped outside it");
        }
        for (const char *name: {"minecraft:web", "minecraft:snow_layer", "minecraft:fire", "minecraft:obsidian"})
            require(!BlockChangeSystem::change(level, ABOVE, BlockState(name), BlockChangeCause::Form, true),
                    "a block formed in the protected column");
        require(!FireSystem::ignite(fixture.mOwner, level, ABOVE) && fixture.at(ABOVE) == BlockNames::AIR,
                "fire was lit in the protected column");
        const BlockState log("minecraft:oak_log");
        BlockChangeSystem::StructureBlocks tree{{outside, log}, {ABOVE, log}};
        require(!BlockChangeSystem::prepareStructure(level, outside, tree),
                "a tree could grow across the protected boundary");
        tree.pop_back();
        require(BlockChangeSystem::prepareStructure(level, outside, tree), "a tree outside spawn was blocked");
        for (const char *name: {"minecraft:sand", "minecraft:snow_layer"}) {
            const BlockState falling(name);
            level.setBlockState(ABOVE.x, ABOVE.y, ABOVE.z, falling);
            FallingBlockSystem::spawnFallingBlock(fixture.mOwner, level, ABOVE, falling);
            require(fixture.at(ABOVE) == name, "a protected block started falling");
        }
        require(!PortalBlock::spawnPortal(level, Vector3i(10, 64, 6), &fixture.mOwner)
                        && fixture.at(ABOVE) == "minecraft:snow_layer" && fixture.at(outside) == BlockNames::AIR,
                "an automatic portal cleared part of the protected spawn");
    }

    // the same columns in another dimension hold no spawn: a portal can arrive there and players can build
    void otherDimensionsHaveNoSpawn() {
        Fixture fixture("spawn-protection=16\n");
        const Vector3i arrival(4, 64, 4);
        fixture.mLevel.setSpawnPosition(arrival);
        require(fixture.mLevel.isSpawnProtected(arrival), "the overworld spawn lost its protection");
        fixture.mPlayer->setOp(false);
        for (const DimensionType dimension: {DimensionType::Nether, DimensionType::TheEnd}) {
            Level &level = fixture.mOwner.getWorlds().getDefault().getLevel(dimension);
            level.setOwner(&fixture.mOwner);
            level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
            require(!level.isSpawnProtected(arrival), "0, 0 of another dimension was protected as the spawn");
            fixture.mPlayer->moveToLevel(level);
            require(BlockActionHandler::mayChangeBlock(fixture.mOwner, *fixture.mPlayer, arrival),
                    "a player could not build at 0, 0 of another dimension");
        }
        Level &nether = fixture.mOwner.getWorlds().getDefault().getLevel(DimensionType::Nether);
        require(PortalBlock::spawnPortal(nether, arrival, &fixture.mOwner)
                        && nether.getBlockState(5, 65, 4).mName == "minecraft:portal",
                "no portal could arrive near 0, 0 of the nether");
    }

    void bedAcrossBoundary() {
        Fixture fixture("spawn-protection=0\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(ABOVE);
        const Vector3i outside(9, 64, 6);
        Tag states = Tag::ofCompound();
        states.putInt("direction", 1);
        states.putByte("head_piece_bit", 1);
        level.setBlockState(ABOVE.x, ABOVE.y, ABOVE.z, BlockState(BlockNames::BED, states));
        states.putByte("head_piece_bit", 0);
        const BlockState foot(BlockNames::BED, states);
        level.setBlockState(outside.x, outside.y, outside.z, foot);
        fixture.mPlayer->setOp(false);
        BlockActionHandler::breakBlock(fixture.mOwner, *fixture.mPlayer, outside);
        BlockActionHandler::destroyBlock(fixture.mOwner, level, outside, foot, false, ItemStack::air());
        require(fixture.at(ABOVE) == BlockNames::BED && fixture.at(outside) == BlockNames::BED,
                "breaking the exposed half of a bed removed part of a protected bed");
    }

    void fireAspectEvents() {
        Fixture fixture;
        ServerActor *target = fixture.mOwner.spawnActor(fixture.mLevel, "minecraft:pig", Vector3f(9.5f, 64, 6.5f));
        require(target != nullptr, "could not spawn the target for Fire Aspect");
        ItemStack sword = fixture.mOwner.createItemStack("minecraft:diamond_sword", 1);
        ItemEnchantments::write(sword, {{EnchantmentIds::FIRE_ASPECT, 1}});
        auto &combust = fixture.mOwner.getEventBus().before().mActorCombustByActor;
        int calls = 0;
        const auto id = combust.subscribe([&](ActorCombustBeforeEvent &event) {
            require(&event.mVictim == target && event.mSource == fixture.mPlayer && event.mDuration == 80,
                    "Fire Aspect reported the wrong victim, attacker or duration");
            if (++calls == 1)
                event.cancel();
            else
                event.mDuration = 17;
        });
        target->onMeleeEnchantmentHit(sword, fixture.mOwner, *fixture.mPlayer);
        require(!target->isOnFire(), "cancelled Fire Aspect still ignited the target");
        target->onMeleeEnchantmentHit(sword, fixture.mOwner, *fixture.mPlayer);
        require(calls == 2 && target->getFireTicks() == 17, "Fire Aspect ignored the edited duration");
        combust.unsubscribe(id);
    }

    void blastAtTheEdge() {
        Fixture fixture("spawn-protection=0\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(GROUND);
        const Vector3i outside(9, 63, 6);
        auto &blasts = fixture.mOwner.getEventBus().before().mExplosion;
        const auto cancel = blasts.subscribe([](ExplosionBeforeEvent &event) { event.mSize = 0.0; });
        Explosion stopped(fixture.mOwner, level, Vector3f(9.5f, 63.5f, 6.5f), 4.0, nullptr, true);
        require(!stopped.explode() && fixture.at(outside) == BlockNames::STONE,
                "a zero-power explosion broke a block using its original radius");
        blasts.unsubscribe(cancel);
        const auto id = blasts.subscribe([&](ExplosionBeforeEvent &event) {
            event.mSize = 0.5;
            event.mBlocks = {GROUND, outside};
        });
        Explosion blast(fixture.mOwner, level, Vector3f(9.5f, 64.5f, 6.5f), 1.0, nullptr, true);
        require(blast.explodeWithoutBlocks(), "the blast was cancelled entirely");
        blasts.unsubscribe(id);
        require(fixture.at(GROUND) == BlockNames::STONE && fixture.at(outside) == BlockNames::AIR,
                "the blast did not respect the final protected block list");
    }

    int countAround(Fixture &fixture, const Vector3i &center, const std::string &name) {
        int count = 0;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    if (fixture.at(Vector3i(center.x + dx, center.y + dy, center.z + dz)) == name)
                        ++count;
                }
            }
        }
        return count;
    }

    void weavingDeaths() {
        Fixture fixture("spawn-protection=2\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(ABOVE);
        level.getGameRules().setFromString("mobgriefing", "true");
        const int potion = findPotionId("weaving");
        const auto killPig = [&](int x, bool remove, float y = 64.0f) {
            ServerActor *pig = fixture.mOwner.spawnActor(level, "minecraft:pig", Vector3f(x + 0.5f, y, 6.5f));
            require(pig != nullptr, "no pig for weaving");
            fixture.mOwner.applyPotionEffects(*pig, potion, 1.0f);
            const MobEffectInstance *effect = pig->getEffect(MobEffectId::Weaving);
            require(effect && effect->mDuration == 3600, "the potion did not apply three minutes of weaving");
            if (remove)
                pig->removeEffect(MobEffectId::Weaving);
            pig->kill(fixture.mOwner);
        };

        killPig(8, false);
        require(countAround(fixture, ABOVE, BlockNames::WEB) == 0, "weaving placed a web in spawn");
        const Vector3i edge(10, 64, 6);
        killPig(10, false);
        const int webs = countAround(fixture, edge, BlockNames::WEB);
        require(webs >= 2 && webs <= 3 && fixture.at(edge) == BlockNames::AIR
                        && countAround(fixture, ABOVE, BlockNames::WEB) == 0,
                "weaving ignored the spawn boundary or did not use the free spaces outside it");
        const Vector3i away(3, 64, 6);
        killPig(3, false, 70.0f);
        require(countAround(fixture, Vector3i(3, 70, 6), BlockNames::WEB) == 0, "weaving made floating webs");
        auto &form = fixture.mOwner.getEventBus().before().mBlockForm;
        const auto id = form.subscribe([](BlockChangeBeforeEvent &event) { event.cancel(); });
        killPig(3, false);
        form.unsubscribe(id);
        require(countAround(fixture, away, BlockNames::WEB) == 0, "weaving ignored a cancelled block formation");
        killPig(3, true);
        require(countAround(fixture, away, BlockNames::WEB) == 0, "a removed effect still made webs");
        level.getGameRules().setFromString("mobgriefing", "false");
        killPig(3, false);
        require(countAround(fixture, away, BlockNames::WEB) == 0, "a mob ignored mobgriefing");

        fixture.mPlayer->setPosition(Vector3f(3.5f, 64.0f, 6.5f));
        fixture.mOwner.applyPotionEffects(*fixture.mPlayer, potion, 1.0f);
        fixture.mOwner.killPlayer(*fixture.mPlayer, "death.attack.generic");
        const int playerWebs = countAround(fixture, away, BlockNames::WEB);
        require(playerWebs >= 2 && playerWebs <= 3, "mobgriefing stopped a player's weaving");
    }

    void lightningFire() {
        Fixture fixture("spawn-protection=2\ndifficulty=normal\n");
        Level &level = fixture.mLevel;
        level.setSpawnPosition(ABOVE);
        level.setRainingState(false);
        level.getGameRules().setFromString("dofiretick", "true");
        fixture.mOwner.strikeLightning(level, Vector3f(8.5f, 64.0f, 6.5f));
        require(countAround(fixture, ABOVE, BlockNames::FIRE) == 0, "lightning lit the protected spawn");

        const Vector3i outside(11, 64, 6);
        const Vector3f strike(11.5f, 64.0f, 6.5f);
        level.getGameRules().setFromString("dofiretick", "false");
        fixture.mOwner.strikeLightning(level, strike);
        require(countAround(fixture, outside, BlockNames::FIRE) == 0, "lightning ignored dofiretick");
        level.getGameRules().setFromString("dofiretick", "true");
        auto &spread = fixture.mOwner.getEventBus().before().mFireSpread;
        const auto id = spread.subscribe([](FireBeforeEvent &event) { event.cancel(); });
        fixture.mOwner.strikeLightning(level, strike);
        spread.unsubscribe(id);
        require(countAround(fixture, outside, BlockNames::FIRE) == 0, "lightning ignored fire cancellation");
        fixture.mOwner.spawnActor(level, "minecraft:lightning_bolt", strike);
        require(fixture.at(outside) == BlockNames::FIRE && fixture.at(Vector3i(10, 64, 6)) == BlockNames::AIR,
                "summoned lightning missed the open floor or lit the protected edge");
    }

    void easyLightning() {
        Fixture fixture("difficulty=easy\n");
        fixture.mLevel.setSpawnPosition(Vector3i(500, 64, 500));
        fixture.mLevel.getGameRules().setFromString("dofiretick", "true");
        fixture.mOwner.strikeLightning(fixture.mLevel, Vector3f(8.5f, 64.0f, 6.5f));
        require(countAround(fixture, ABOVE, BlockNames::FIRE) == 0, "lightning lit a fire on easy");
    }

    void rainExposure() {
        Fixture fixture;
        auto &level = fixture.mLevel;
        auto &player = *fixture.mPlayer;
        auto &chunk = level.getChunk(0, 0);
        chunk.setBiome((uint32_t) BiomeIds::PLAINS);
        player.setPosition(Vector3f(8.5f, 64.5f, 6.5f));
        ItemStack held = fixture.mOwner.createItemStack("minecraft:trident", 1);
        ItemEnchantments::write(held, {{EnchantmentIds::RIPTIDE, 1}});
        fixture.hold(held);
        const auto *trident = VanillaItems::fromIdentifier("minecraft:trident");
        require(trident != nullptr, "missing trident");
        auto release = [&](int ticks) {
            return trident->onStopUsing(fixture.mOwner, player, held, ticks) == ItemReleaseResult::Completed;
        };
        level.setRainingState(false);
        chunk.setHeight(8, 6, 65);
        require(!release(10), "Riptide on dry land");
        level.setRainingState(true);
        chunk.setHeight(8, 6, 68);
        require(!release(10), "Riptide under a roof");
        chunk.setHeight(8, 6, 65);
        require(!release(9), "Riptide before charge");
        require(release(10), "Riptide with head exposed to rain");
    }

    void standaloneRiptideActions() {
        Fixture fixture;
        auto &player = *fixture.mPlayer;
        auto &chunk = fixture.mLevel.getChunk(0, 0);
        chunk.setBiome((uint32_t) BiomeIds::PLAINS);
        fixture.mLevel.setRainingState(true);
        player.setPosition(Vector3f(8.5f, 64.5f, 6.5f));
        PlayerActionPacket packet;
        packet.mRuntimeActorId = player.getRuntimeId();
        auto send = [&](PlayerActionType action) {
            packet.mAction = action;
            packet.handle(player.getNetworkIdentifier(), fixture.mOwner);
        };
        ItemStack held = fixture.mOwner.createItemStack("minecraft:trident", 1);
        fixture.hold(held);
        send(PlayerActionType::StartUsingItem);
        require(!player.getFlags().get(ActorFlag::UsingItem), "standalone start used a plain trident");
        ItemEnchantments::write(held, {{EnchantmentIds::RIPTIDE, 1}});
        fixture.hold(held);
        send(PlayerActionType::StartUsingItem);
        require(player.getFlags().get(ActorFlag::UsingItem), "standalone draw was ignored");
        const auto now = fixture.mOwner.getCurrentTick();
        chunk.setHeight(8, 6, 65);
        player.setItemUseStartTick(now - 9);
        send(PlayerActionType::StartSpinAttack);
        require(!player.getFlags().get(ActorFlag::SpinAttack), "early spin launched");
        player.setItemUseStartTick(now - 10);
        chunk.setHeight(8, 6, 68);
        send(PlayerActionType::StartSpinAttack);
        require(!player.getFlags().get(ActorFlag::SpinAttack), "spin launched under cover");
        chunk.setHeight(8, 6, 65);
        send(PlayerActionType::StartUsingItem);
        send(PlayerActionType::StartSpinAttack);
        require(player.getFlags().get(ActorFlag::SpinAttack) && !player.getFlags().get(ActorFlag::UsingItem),
                "standalone spin did not finish the charged use in rain");
        const Vector3f motion = player.getMotion();
        send(PlayerActionType::StartSpinAttack);
        require(player.getMotion() == motion, "duplicate spin applied a second impulse");
    }

    void rainLaunchVelocity() {
        Fixture fixture;
        auto &player = *fixture.mPlayer;
        auto &chunk = fixture.mLevel.getChunk(0, 0);
        chunk.setBiome((uint32_t) BiomeIds::PLAINS);
        fixture.mLevel.setRainingState(true);
        chunk.setHeight(8, 3, 70);
        chunk.setHeight(8, 6, 64);
        const Vector3f outside(8.5f, 64.0f, 6.5f);
        player.setRotation(Vector3f(0, 0, 0));
        player.queueMove(outside, Vector3f(0, 90, 90));
        player.setSimulatedPosition(outside);
        player.setSimulatedOnGround(true);
        player.setSimulatedVelocity(Vector3f(0, -0.0784f, 0));
        player.applyServerMotion(fixture.mOwner, Vector3f(-0.25f, -0.0784f, 0));
        ItemStack held = fixture.mOwner.createItemStack("minecraft:trident", 1);
        ItemEnchantments::write(held, {{EnchantmentIds::RIPTIDE, 3}});
        fixture.hold(held);
        const auto *trident = VanillaItems::fromIdentifier("minecraft:trident");
        require(trident && trident->onStopUsing(fixture.mOwner, player, held, 10) == ItemReleaseResult::Completed,
                "Riptide used the previous sheltered position after stepping into rain");
        const auto launch = player.getMotion();
        require(launch.x < -3.24f && launch.x > -3.26f && launch.z > -0.01f && launch.z < 0.01f,
                "Riptide lost the current aim or the pending push");
        require(launch.y >= MovementPhysics::JUMP_VELOCITY, "a horizontal Riptide launch stayed grounded");

        PlayerMovementReplay replay(fixture.mOwner, player, HeldKeys{}, 1);
        PlayerMovementReplay::Body body{outside, launch, true};
        replay.advance(body);
        require(!body.mOnGround && body.mFeet.y > outside.y && body.mVelocity.x < -2.9f,
                "ground friction slowed the first step of a Riptide launch");
    }

    void visitorsOnlyLook() {
        Fixture fixture("default-player-permission-level=visitor\nspawn-protection=0\n");
        fixture.mLevel.setSpawnPosition(Vector3i(500, 64, 500));
        fixture.hold(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));

        fixture.mPlayer->setOp(false);
        require(PlayerAccess::isVisitor(fixture.mOwner, *fixture.mPlayer), "a player without a rank is no visitor");
        require(!BlockActionHandler::canBreakBlock(fixture.mOwner, *fixture.mPlayer, GROUND), "a visitor may mine");
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a visitor changed the world: " + fixture.at(ABOVE));

        fixture.mPlayer->setOp(true);
        require(BlockActionHandler::canBreakBlock(fixture.mOwner, *fixture.mPlayer, GROUND),
                "an operator may not mine");
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:water", "an operator was held to the rank of the visitors");
    }
}

int main() {
    // a folder of its own: only one process at a time can open a world
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-world-protection-"
               + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        clicksFollowTheProtections();
        nestsReleaseTheirBeesForPlayers();
        bucketsFollowTheProtections();
        toolsFollowAdventureMode();
        allowAndDenyBlocksDecide();
        lockedItemsStayInTheirSlot();
        rainExposure();
        standaloneRiptideActions();
        rainLaunchVelocity();
        visitorsOnlyLook();
        protectedColumns();
        protectionAroundACorner();
        clientSeesDenyBlocks();
        indirectChanges();
        otherDimensionsHaveNoSpawn();
        bedAcrossBoundary();
        fireAspectEvents();
        blastAtTheEdge();
        weavingDeaths();
        lightningFire();
        easyLightning();
        std::cout << "world protection checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
