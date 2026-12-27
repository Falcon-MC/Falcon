#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/ItemCodec.h"
#include "Protocol/Packets/BlockPickRequestPacket.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Mob/Hostile/StrayActor.h"
#include "World/Actor/Mob/Passive/PigActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockNetworkIdTable.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/Components/CreativeContentTable.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/IceCrevasseFeature.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/LightSystem.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void selectsBiomeAndSchedulesCrevasses() {
        const OverworldGenerator generator(1261399440456475LL);
        require(generator.pickBiome(191, -11, -25) == BiomeIds::ICE_CAVES, "the preview cave was not selected");
        require(generator.pickBiome(191, 320, -25) != BiomeIds::ICE_CAVES, "the sky became an ice cave");

        const auto *rules = BiomeChunkGenDataRegistry::getConsolidatedFeatures(BiomeIds::ICE_CAVES);
        require(rules != nullptr, "ice caves have no feature rules");
        for (const BiomeFeatureEntry &rule: *rules) {
            if (rule.mFeature == "minecraft:ice_crevasse_snap_to_floor_feature" && rule.mPass == "surface_pass") {
                require(OverworldRulePlacer::handles(rule), "the crevasse scatter rule is not handled");
                return;
            }
        }
        throw std::runtime_error("the crevasse surface rule is missing");
    }

    void carvesConnectedFloorAndKeepsBedrock() {
        Level level("ice-crevasse-test", 2);
        LevelChunk &chunk = level.insertChunk(LevelChunk(0, 0));
        chunk.setBiome(BiomeIds::ICE_CAVES);
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const BlockState bedrock = VanillaBlocks::BEDROCK().toBlockState();
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z) {
                chunk.setBlock(x, -10, z, bedrock);
                for (int32_t y = -9; y <= 0; ++y)
                    chunk.setBlock(x, y, z, stone);
            }
        }

        BlockManager blocks(level);
        std::mt19937 random(7);
        require(IceCrevasseFeature::place(blocks, 8, 0, 8, random), "the connected floor refused a crevasse");
        blocks.applySubChunkUpdate();
        require(chunk.getBlock(8, 0, 8).mName == BlockNames::BRITTLE_ICE, "the crevasse has no brittle cover");
        require(chunk.getBlock(8, -1, 8).mName == BlockNames::AIR, "there is no hollow below the cover");
        bool hasWater = false;
        for (int32_t y = -10; y <= -4; ++y)
            hasWater = hasWater || chunk.getBlock(8, y, 8).mName == BlockNames::WATER;
        require(hasWater, "the crevasse has no water at its base");
        require(chunk.getBlock(8, -10, 8) == bedrock, "the crevasse cut through bedrock");
        require(!IceCrevasseFeature::place(blocks, 40, 0, 40, random), "an unloaded floor accepted a crevasse");
    }

    void brittleIceKeepsItsPreviewHash() {
        const BlockState cover = VanillaBlocks::BRITTLE_ICE().toBlockState();
        require(VanillaBlocks::BRITTLE_ICE().getFrictionFactor() == 0.98f, "brittle ice has the wrong friction");
        require(cover.mStates.getInt("age", -1) == 0, "fresh brittle ice has the wrong age");
        require(static_cast<uint32_t>(cover.getHash()) == 0xe3924081u, "the preview does not know this state");
        const int32_t ice = VanillaBlocks::ICE().toBlockState().getHash();
        const auto older = BlockNetworkIdTable::getNetworkIds(2225);
        require(older != nullptr && older->toClient(cover.getHash()) == ice, "older clients need a known cover block");
        require(older->toCurrent(ice) == ice, "a client's ordinary ice turned into brittle ice");
        require(BlockNetworkIdTable::getNetworkIds(2259) == nullptr, "the preview's brittle ice was remapped");
    }

    // ice, frosted ice and brittle ice take 1 from the light and still top the heightmap
    void brittleIceFiltersSkylight() {
        Level level("ice-light", 4, 1, DimensionType::Overworld);
        LevelChunk &chunk = level.insertChunk(LevelChunk(0, 0));
        const BlockState cover = VanillaBlocks::BRITTLE_ICE().toBlockState();
        Tag cracked = cover.mStates;
        cracked.putInt("age", 3);
        chunk.setBlock(8, 24, 8, cover);
        chunk.setBlock(9, 24, 8, BlockState(cover.mName, cracked));
        chunk.setBlock(10, 24, 8, BlockState("minecraft:ice"));
        chunk.setBlock(11, 24, 8, VanillaBlocks::fromIdentifier("minecraft:frosted_ice")->toBlockState());
        LightSystem::computeSkyLight(level, chunk);
        require(chunk.getSkyLight(8, 25, 8) == LightSystem::MAX_LIGHT, "the sky above the ice is dark");
        require(chunk.getSkyLight(8, 23, 8) == 14, "fresh brittle ice has the wrong skylight attenuation");
        require(chunk.getSkyLight(9, 23, 8) == 14, "fully cracked ice has the wrong skylight attenuation");
        require(chunk.getSkyLight(10, 23, 8) == 14, "ice has the wrong skylight attenuation");
        require(chunk.getSkyLight(11, 23, 8) == 14, "frosted ice has the wrong skylight attenuation");
        for (int32_t x = 8; x <= 11; ++x)
            require(chunk.getHeight(x, 8) == 25, "ice no longer tops the heightmap");
    }

    void brittleIceItemSurvivesPickupAndPlacement() {
        const auto *item = ItemNetworkIdTable::find(BlockNames::BRITTLE_ICE);
        const auto *ice = ItemNetworkIdTable::find(BlockNames::ICE);
        require(item != nullptr && item->mNetworkId == -1249 && item->mVersion == 2 && !item->mComponentBased,
                "brittle ice is missing its 26.70 item registry entry");
        require(ice != nullptr, "regular ice is missing from the item registry");
        for (const int32_t protocol: {2169, 2225}) {
            const auto older = ItemNetworkIdTable::getNetworkIds(protocol);
            require(older != nullptr, "the older client has no item translation");
            const int32_t oldIce = older->toClient(ice->mNetworkId);
            require(oldIce != 0 && older->toClient(item->mNetworkId) == oldIce
                            && older->toCurrent(oldIce) == ice->mNetworkId,
                    "the brittle ice alias changed how an older client reads regular ice");
        }

        const auto *entries = CreativeContentTable::getEntries();
        const size_t count = CreativeContentTable::getEntryCount();
        size_t index = 0;
        while (index < count && std::string_view(entries[index].mIdentifier) != BlockNames::BRITTLE_ICE)
            ++index;
        require(index < count && CreativeContentTable::isKnownBy(index, 2259)
                        && !CreativeContentTable::isKnownBy(index, 2225),
                "the brittle ice creative entry is missing or visible on the wrong protocol");

        ServerNetworkHandler owner("Brittle ice items", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.setSpawnPosition(Vector3i(500, 64, 500));
        level.dropChunk(0, 0);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3i source(11, 100, 12);
        const Vector3i support(12, 99, 12);
        const BlockState cover = VanillaBlocks::BRITTLE_ICE().toBlockState();
        Tag cracked = cover.mStates;
        cracked.putInt("age", 3);
        const BlockState brittleIce(cover.mName, cracked);
        level.setBlock(source, brittleIce, false);
        level.setBlock(support, VanillaBlocks::STONE().toBlockState(), false);

        const NetworkIdentifier id("ice-placer", 7);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4008).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(12.5f, 100.0f, 10.4f));
        player.setGameType((int32_t) GameType::Creative);
        player.setOp(true);
        player.getInventoryManager().attach(&player, &owner);
        player.getInventory().setSelectedSlot(0);

        BlockPickRequestPacket pick;
        pick.mBlockPosition = source;
        pick.mAddUserData = false;
        pick.mMaxSlots = 9;
        pick.handle(id, owner);
        const ItemStack picked = player.getInventory().getItemInHand();
        require(!picked.isAir() && picked.mDefinition->getIdentifier() == BlockNames::BRITTLE_ICE,
                "creative pick-block did not return brittle ice");
        // a held item stays when another slot of the hotbar is free, and gives way when none is
        player.getInventory().setItem(0, owner.createItemStack("minecraft:stone", 1));
        pick.handle(id, owner);
        require(player.getInventory().getSelectedSlot() == 1 && !player.getInventory().getItem(0).isAir()
                        && player.getInventory().getItemInHand().mDefinition->getIdentifier() == BlockNames::BRITTLE_ICE,
                "pick-block did not go to the free slot");
        for (int slot = 0; slot < PlayerInventory::HOTBAR_SIZE; ++slot)
            player.getInventory().setItem(slot, owner.createItemStack("minecraft:stone", 1));
        player.getInventory().setSelectedSlot(4);
        pick.handle(id, owner);
        require(player.getInventory().getSelectedSlot() == 4
                        && player.getInventory().getItemInHand().mDefinition->getIdentifier() == BlockNames::BRITTLE_ICE,
                "pick-block did not replace the held item of a full hotbar");
        for (int slot = 0; slot < PlayerInventory::HOTBAR_SIZE; ++slot)
            player.getInventory().setItem(slot, ItemStack::air());
        player.getInventory().setSelectedSlot(0);

        ItemStack pickaxe = owner.createItemStack("minecraft:diamond_pickaxe", 1);
        require(BlockActionHandler::blockDrops(owner, &level, source, brittleIce, pickaxe).empty(),
                "brittle ice dropped without Silk Touch");
        ItemEnchantments::write(pickaxe, {{EnchantmentIds::SILK_TOUCH, 1}});
        const auto drops = BlockActionHandler::blockDrops(owner, &level, source, brittleIce, pickaxe);
        require(drops.size() == 1 && !drops.front().isAir()
                        && drops.front().mDefinition->getIdentifier() == BlockNames::BRITTLE_ICE,
                "Silk Touch did not drop brittle ice");

        const PacketCodecContext &context = owner.getCodecContext();
        BinaryStream bytes;
        ItemCodec::writeItemInstance(bytes, context, drops.front());
        ReadOnlyBinaryStream input(bytes.getBuffer());
        const ItemStack decoded = ItemCodec::readItemInstance(input, context);
        require(!decoded.isAir() && decoded.mBlockDefinition != nullptr
                        && decoded.mDefinition->getRuntimeId() == -1249,
                "brittle ice did not survive item serialization");
        player.getInventory().setItem(0, decoded);

        ItemUseTransaction use;
        use.mBlockFace = 1;
        use.mHotbarSlot = 0;
        use.mItemInHand = decoded;
        use.mBlockPosition = support;
        use.mPlayerPosition = player.getPosition();
        use.mClickPosition = Vector3f(0.5f, 1.0f, 0.5f);
        use.mClientInteractPrediction = ItemUsePredictedResult::Success;
        require(BlockActionHandler::placeBlock(owner, player, use), "the brittle ice item could not be placed");
        require(level.getBlockState(12, 100, 12) == cover, "the placed block did not reset its crack age");
    }

    void footContactCracksBrittleIce() {
        ServerNetworkHandler owner("Ice caves test", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.setSpawnPosition(Vector3i(500, 64, 500));
        level.dropChunk(0, 0);
        LevelChunk &chunk = level.insertChunk(LevelChunk(0, 0));

        const Vector3i cover(8, 24, 8);
        const Vector3f onIce(8.5f, 25.0f, 8.5f);
        level.setBlock(cover, VanillaBlocks::BRITTLE_ICE().toBlockState(), false);
        level.setBlock(Vector3i(9, 24, 8), VanillaBlocks::STONE().toBlockState(), false);
        const auto age = [&] {
            return level.getBlockState(cover.x, cover.y, cover.z).mStates.getInt("age", -1);
        };
        LiquidPhysicsSystem &ticks = level.getLiquidPhysics();
        const std::vector<int64_t> columns{BlockTickingQueue::column(0, 0)};
        level.getGameRules().setFromString("randomtickspeed", "0");
        ticks.tick(1, columns);

        PigActor pig(4001, "minecraft:pig");
        pig.getAttributes() = ActorAttributes::createActorDefaults();
        pig.applyDefaults(owner.getProperties().getDifficulty());
        pig.moveToLevel(level);
        pig.setPosition(onIce);
        pig.setOnGround(true);
        level.getGameRules().setFromString("mobgriefing", "false");
        BlockContactSystem::tick(owner, pig);
        require(age() == 0, "a mob cracked ice with mob griefing off");

        const NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4002).first->second;
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(onIce);
        player.setOnGround(true);
        BlockContactSystem::tick(owner, player);
        require(age() == 0, "a player cracked ice with mob griefing off");

        level.getGameRules().setFromString("mobgriefing", "true");
        BlockContactSystem::tick(owner, player);
        require(age() == 1, "the player's first footstep did not crack the ice");
        require(ticks.savePendingTicks(chunk), "the first crack did not save its cooldown");
        ticks.dropPendingTicks(0, 0);
        ticks.loadPendingTicks(chunk);

        BlockContactSystem::tick(owner, pig);
        require(age() == 1, "a second entity shortened the cooldown");
        for (int64_t tick = 2; tick < 25; ++tick) {
            ticks.tick(tick, columns);
            BlockContactSystem::tick(owner, player);
            require(age() == 1, "the ice cracked before 24 ticks passed");
        }
        ticks.tick(25, columns);
        BlockContactSystem::tick(owner, pig);
        require(age() == 2, "a mob could not advance the crack after 24 ticks");

        player.setPosition(Vector3f(9.5f, 25.0f, 8.5f));
        for (int64_t tick = 26; tick <= 50; ++tick) {
            ticks.tick(tick, columns);
            BlockContactSystem::tick(owner, player);
        }
        require(age() == 2, "the ice kept cracking after the player stepped off");

        StrayActor stray(4003, "minecraft:stray");
        stray.getAttributes() = ActorAttributes::createActorDefaults();
        stray.applyDefaults(owner.getProperties().getDifficulty());
        stray.moveToLevel(level);
        stray.setPosition(onIce);
        stray.setOnGround(true);
        BlockContactSystem::tick(owner, stray);
        require(age() == 2, "a stray cracked the ice");

        player.setPosition(onIce);
        BlockContactSystem::tick(owner, player);
        require(age() == 3, "returning to the cover after the cooldown did not advance the crack");
        for (int64_t tick = 51; tick <= 74; ++tick) {
            ticks.tick(tick, columns);
            BlockContactSystem::tick(owner, player);
        }
        require(level.getBlockState(cover.x, cover.y, cover.z).mName == BlockNames::AIR,
                "remaining on fully cracked ice did not break it");
    }

    struct IceEffects {
        std::vector<LevelEventPacket> mEvents;
        std::vector<LevelSoundEventPacket> mSounds;
    };

    // the level events and sounds the viewers are sent while `action` runs
    template<typename Action>
    IceEffects effectsOf(ServerNetworkHandler &owner, Action action) {
        IceEffects effects;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, receiver = 0;
            const MinecraftPacketIds packetId = Packet::peekId(header, sender, receiver);
            ReadOnlyBinaryStream body(bytes);
            if (packetId == MinecraftPacketIds::LevelEvent) {
                LevelEventPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                effects.mEvents.push_back(packet);
            } else if (packetId == MinecraftPacketIds::LevelSoundEvent) {
                LevelSoundEventPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                effects.mSounds.push_back(std::move(packet));
            }
            return false;
        });
        action();
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        return effects;
    }

    BlockState brittleIceAged(int32_t age) {
        const BlockState fresh = VanillaBlocks::BRITTLE_ICE().toBlockState();
        Tag states = fresh.mStates;
        states.putInt("age", age);
        return BlockState(fresh.mName, states);
    }

    struct IceArena {
        ServerNetworkHandler mOwner;
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        LiquidPhysicsSystem &mTicks = mLevel.getLiquidPhysics();
        const std::vector<int64_t> mColumns{BlockTickingQueue::column(0, 0)};
        ServerPlayer *mPlayer = nullptr;
        int64_t mTick = 1;

        explicit IceArena(const char *name) : mOwner(name, "", 1) {
            mLevel.setOwner(&mOwner);
            mLevel.setSpawnPosition(Vector3i(500, 64, 500));
            mLevel.dropChunk(0, 0);
            mLevel.insertChunk(LevelChunk(0, 0));
            mLevel.getGameRules().setFromString("randomtickspeed", "0");
            mTicks.tick(mTick, mColumns);

            const NetworkIdentifier id("ice-walker", 4101);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 4101).first->second;
            mPlayer->moveToLevel(mLevel);
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->rememberSentChunk(BlockTickingQueue::column(0, 0));
            mPlayer->setOnGround(true);
        }

        BlockState at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z);
        }

        IceEffects stepOn(const Vector3i &position) {
            mPlayer->setPosition(Vector3f((float) position.x + 0.5f, (float) position.y + 1.0f,
                                          (float) position.z + 0.5f));
            return effectsOf(mOwner, [this] { BlockContactSystem::tick(mOwner, *mPlayer); });
        }

        void waitCooldown() {
            for (int32_t tick = 0; tick < 24; ++tick)
                mTicks.tick(++mTick, mColumns);
        }
    };

    // the first stage and the break show the block's particles without sound; one sound per step, from the corner
    void crackEffectsMatchTheGame() {
        IceArena arena("Brittle ice effects");
        const int32_t uncracked = VanillaBlocks::BRITTLE_ICE().getNetworkHash();

        const Vector3i held(4, 24, 4);
        arena.mLevel.setBlock(held, VanillaBlocks::BRITTLE_ICE().toBlockState(), false);
        arena.mTicks.queueTick(held, VanillaBlocks::fromIdentifier(BlockNames::STONE), 300);
        const IceEffects heldBack = arena.stepOn(held);
        require(arena.at(held).mStates.getInt("age", -1) == 0, "a tick queued for another block let fresh ice crack");
        require(heldBack.mEvents.empty() && heldBack.mSounds.empty(), "ice held back by a queued tick made effects");

        const Vector3i cover(8, 24, 8);
        arena.mLevel.setBlock(cover, VanillaBlocks::BRITTLE_ICE().toBlockState(), false);
        const Vector3f center(8.5f, 24.5f, 8.5f);
        const Vector3f corner(8.0f, 24.0f, 8.0f);
        for (int32_t stage = 0; stage <= 3; ++stage) {
            const IceEffects effects = arena.stepOn(cover);
            const bool breaks = stage == 3;
            require(effects.mSounds.size() == 1, "a crack did not play exactly one sound");
            const LevelSoundEventPacket &sound = effects.mSounds.front();
            require(sound.mSound == (breaks ? LevelSoundEvent::BREAK : LevelSoundEvent::CRACK),
                    "a crack played the wrong sound");
            require(sound.mPosition == corner && sound.mExtraData == uncracked,
                    "a crack sound was not played at the corner with the uncracked block");

            const bool particles = stage == 0 || breaks;
            require(effects.mEvents.size() == (particles ? 1u : 0u), "a crack sent the wrong level events");
            if (particles) {
                const LevelEventPacket &event = effects.mEvents.front();
                require(event.mEventId == 2021 && event.mPosition == center && event.mData == uncracked,
                        "the first crack or the break did not show the uncracked block's particles silently");
            }
            if (breaks) {
                require(arena.at(cover).mName == BlockNames::AIR, "the last step did not break the ice");
                break;
            }
            require(arena.at(cover) == brittleIceAged(stage + 1), "a step did not advance the crack by one stage");
            arena.waitCooldown();
        }

        // the break queues the cooldown too: ice set back in place waits for it
        arena.mLevel.setBlock(cover, VanillaBlocks::BRITTLE_ICE().toBlockState(), false);
        const IceEffects early = arena.stepOn(cover);
        require(arena.at(cover) == brittleIceAged(0) && early.mSounds.empty(),
                "ice set back after a break cracked before the cooldown ran out");
        arena.waitCooldown();
        arena.stepOn(cover);
        require(arena.at(cover) == brittleIceAged(1), "ice set back after a break never cracked again");
    }

    // only the block broken underfoot passes the break on: each brittle neighbour cracks or breaks once
    void breakSpreadsToBrittleNeighbours() {
        IceArena arena("Brittle ice neighbours");
        const int32_t uncracked = VanillaBlocks::BRITTLE_ICE().getNetworkHash();
        const Vector3i source(8, 24, 8);
        const Vector3i below(8, 23, 8);
        const Vector3i north(8, 24, 7);
        const Vector3i south(8, 24, 9);
        const Vector3i west(7, 24, 8);
        const Vector3i east(9, 24, 8);
        const Vector3i beyond(8, 24, 6);
        const BlockState frosted = VanillaBlocks::FROSTED_ICE().toBlockState();
        arena.mLevel.setBlock(source, brittleIceAged(3), false);
        arena.mLevel.setBlock(below, brittleIceAged(0), false);
        arena.mLevel.setBlock(north, brittleIceAged(3), false);
        arena.mLevel.setBlock(south, brittleIceAged(2), false);
        arena.mLevel.setBlock(west, frosted, false);
        arena.mLevel.setBlock(east, brittleIceAged(1), false);
        arena.mLevel.setBlock(beyond, brittleIceAged(3), false);

        const IceEffects effects = arena.stepOn(source);
        require(arena.at(source).mName == BlockNames::AIR, "fully cracked ice did not break underfoot");
        require(arena.at(below) == brittleIceAged(1), "the fresh neighbour did not crack");
        require(arena.at(north).mName == BlockNames::AIR, "the fully cracked neighbour did not break");
        require(arena.at(south) == brittleIceAged(3) && arena.at(east) == brittleIceAged(2),
                "the cracked neighbours did not advance one stage");
        require(arena.at(west) == frosted, "the break cracked frosted ice");
        require(arena.at(beyond) == brittleIceAged(3), "a broken neighbour passed the break on");
        require(!arena.mTicks.hasTickAt(below) && !arena.mTicks.hasTickAt(north) && arena.mTicks.hasTickAt(source),
                "the cooldown was not queued for the stepped block alone");

        const Vector3f expected[] = {Vector3f(8.5f, 23.5f, 8.5f), Vector3f(8.5f, 24.5f, 7.5f),
                                     Vector3f(8.5f, 24.5f, 8.5f)};
        require(effects.mEvents.size() == 3, "the break did not show particles over the fresh and broken blocks only");
        for (size_t index = 0; index < 3; ++index) {
            const LevelEventPacket &event = effects.mEvents[index];
            require(event.mEventId == 2021 && event.mPosition == expected[index] && event.mData == uncracked,
                    "the break showed the wrong particles or in the wrong order");
        }
        require(effects.mSounds.size() == 1 && effects.mSounds.front().mSound == LevelSoundEvent::BREAK,
                "the break did not play its sound exactly once");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));
    BlockPaletteRegistry::getInstance().initialize();
    BiomeChunkGenDataRegistry::initialize();
    try {
        selectsBiomeAndSchedulesCrevasses();
        carvesConnectedFloorAndKeepsBedrock();
        brittleIceKeepsItsPreviewHash();
        brittleIceFiltersSkylight();
        brittleIceItemSurvivesPickupAndPlacement();
        footContactCracksBrittleIce();
        crackEffectsMatchTheGame();
        breakSpreadsToBrittleNeighbours();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
