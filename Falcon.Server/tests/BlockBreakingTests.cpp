#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/Packets/AddItemActorPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/PropertiesSettings.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner, int64_t ticks) {
        owner.mCurrentTick += ticks;
    }
};

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    PropertiesSettings settings(const std::filesystem::path &directory, const std::string &contents) {
        const auto path = directory / "test.properties";
        std::ofstream(path) << contents;
        return PropertiesSettings(path.string());
    }

    void checkSettings(const std::filesystem::path &directory) {
        PropertiesSettings defaults;
        require(!defaults.getServerAuthoritativeBlockBreaking(), "Authoritative mining default differs");
        require(defaults.getServerAuthoritativeBlockBreakingRangeScalar() == 1.5f, "Range default differs");
        const std::string generated = PropertiesSettings::getDefaultContents();
        require(generated.find("server-authoritative-block-breaking=false\n") != std::string::npos,
                "Generated properties omit authoritative mining");
        require(generated.find("server-authoritative-block-breaking-range-scalar=1.5\n") != std::string::npos,
                "Generated properties omit the range scalar");
        for (const std::string value: {"1", "0.9", "-2", "nan", "inf", "1e1000", "bad"}) {
            auto invalid = settings(directory, "server-authoritative-block-breaking-range-scalar=" + value);
            require(invalid.getServerAuthoritativeBlockBreakingRangeScalar() == 1.5f,
                    "Invalid range did not fall back to the default");
            require(invalid.getInvalidProperties().size() == 1, "Invalid range was not reported");
        }
        PropertiesSettings generatedFile((directory / "server.properties").string());
        require(generatedFile.isLoaded() && generatedFile.hasProperty("server-authoritative-block-breaking")
                        && generatedFile.hasProperty("server-authoritative-block-breaking-range-scalar"),
                "New server.properties did not receive both settings");
        auto invalidBool = settings(directory, "server-authoritative-block-breaking=1\n");
        require(!invalidBool.getServerAuthoritativeBlockBreaking() && invalidBool.getInvalidProperties().size() == 1,
                "Nonboolean mining flag was accepted");
        auto alias = settings(directory, "server-authoritative-block-breaking-pick-range-scalar=2.0\n");
        require(alias.getServerAuthoritativeBlockBreakingRangeScalar() == 2.0f, "BDS spelling was ignored");
        auto both = settings(directory, "server-authoritative-block-breaking-range-scalar=1.75\n"
                                        "server-authoritative-block-breaking-pick-range-scalar=2.0\n");
        require(both.getServerAuthoritativeBlockBreakingRangeScalar() == 1.75f, "Alias precedence differs");
    }

    // dirt by hand: 0.75 s, 15 ticks on the ground; airborne or swimming, the client's rate is a fifth of that. A
    // break the client finishes on the tick it jumps or enters water earned its progress before that tick, so the
    // finish is held to the fastest time, while the progress check still refuses a break that hasn't earned enough
    void checkFinishState(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &block) {
        const auto level = [&]() -> Level & { return owner.getLevelFor(player); };
        const double groundRate = 1.0 / 15.0;
        const double slowRate = 1.0 / 75.0;
        // ticks since the start, progress earned, and the state on the finishing tick
        const auto finish = [&](int64_t elapsed, double progress, bool onGround, bool swimming) {
            level().setBlockState(block.x, block.y, block.z, BlockState("minecraft:dirt"));
            player.setOnGround(onGround);
            player.getFlags().set(ActorFlag::Swimming, swimming);
            player.startBreakingBlock(block, 0, onGround && !swimming ? groundRate : slowRate,
                                      owner.getCurrentTick() - elapsed);
            player.addBreakProgress(progress);
            BlockActionHandler::completeBreakingBlock(owner, player, block);
            const bool broken = level().getBlockState(block.x, block.y, block.z).mName == "minecraft:air";
            player.stopBreakingBlock();
            player.setOnGround(true);
            player.getFlags().set(ActorFlag::Swimming, false);
            return broken;
        };

        require(finish(15, 1.0, true, false), "A full break on the ground was refused");
        require(finish(15, 1.0, false, false), "A break finished on the tick of a jump was refused");
        require(finish(15, 1.0, true, true), "A break finished on the tick of entering water was refused");
        require(!finish(15, 0.5, false, false), "An airborne finish without enough progress was accepted");
        require(!finish(15, 0.5, true, true), "A finish in water without enough progress was accepted");
        // a better tool put away on the way: its progress stays, however slow the hand that ends the break
        require(finish(5, 1.0, true, false), "A break a better tool began was refused to the hand that ended it");
    }

    // times measured on the 26.70 client: 1.5 times the hardness, the one of the held item when the block names it
    void checkPackBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &block) {
        CustomBlockDefinition ore;
        ore.mIdentifier = "test:ore";
        ore.mDestroyTime = 3.0f;
        ore.mHasDestroyTime = true;
        ore.mItemSpeeds.push_back({"minecraft:diamond_pickaxe", "", 0.5f});
        ore.mItemSpeeds.push_back({"", "minecraft:is_shovel", 2.0f});
        require(CustomContentRegistry::getInstance().registerBlock(ore, owner.getItemDefinitions(),
                                                                   owner.getBlockDefinitions()) != nullptr,
                "The pack block was not registered");
        player.setOnGround(true);

        const auto secondsWith = [&](const char *identifier) {
            ItemStack held = ItemStack::air();
            if (identifier != nullptr) {
                held.mDefinition = owner.getItemDefinitions().getDefinition(identifier);
                held.mCount = 1;
            }
            player.getInventory().setItemInHand(held);
            owner.getLevelFor(player).setBlockState(block.x, block.y, block.z, BlockState("test:ore"));
            BlockActionHandler::startBreakingBlock(owner, player, block, 0);
            require(player.isBreakingBlock(), "Mining a pack block did not start");
            const double seconds = 1.0 / (player.getBreakSpeed() * 20.0);
            player.stopBreakingBlock();
            return seconds;
        };
        require(std::abs(secondsWith(nullptr) - 4.5) < 1e-6, "The hardness of a pack block was ignored");
        require(std::abs(secondsWith("minecraft:diamond_pickaxe") - 0.75) < 1e-6,
                "The hardness for a named item was ignored");
        require(std::abs(secondsWith("minecraft:iron_shovel") - 3.0) < 1e-6,
                "The hardness for an item tag was ignored");
        require(std::abs(secondsWith("minecraft:iron_pickaxe") - 4.5) < 1e-6,
                "A tool the pack block does not name changed its hardness");
        player.getInventory().setItemInHand(ItemStack::air());
    }

    void checkPackTool(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &block) {
        CustomItemDefinition pick;
        pick.mIdentifier = "test:pick";
        pick.mHasDigger = true;
        pick.mDiggerSpeeds.push_back({"minecraft:stone", "", 20});
        pick.mDiggerSpeeds.push_back({"", "q.all_tags('stone', 'minecraft:is_pickaxe_item_destructible')", 6});
        require(CustomContentRegistry::getInstance().registerItem(pick, owner.getItemDefinitions()) != nullptr,
                "The pack tool was not registered");
        ItemStack held = ItemStack::air();
        held.mDefinition = owner.getItemDefinitions().getDefinition(pick.mIdentifier);
        held.mCount = 1;
        player.getInventory().setItemInHand(held);
        player.setOnGround(true);

        const auto check = [&](const char *name, bool harvest, double speed) {
            const BlockState state(name);
            const BlockData *data = BlockDataTable::find(name);
            require(data != nullptr && BlockActionHandler::canHarvest(*data, held, state) == harvest,
                    "The pack tool gave the wrong harvest result");
            owner.getLevelFor(player).setBlockState(block.x, block.y, block.z, state);
            BlockActionHandler::startBreakingBlock(owner, player, block, 0);
            const double progress = speed / data->mHardness / (harvest ? 30.0 : 100.0);
            require(player.isBreakingBlock() && std::abs(player.getBreakSpeed() - progress) < 1e-6,
                    "The pack tool gave the wrong break progress");
            player.stopBreakingBlock();
        };
        check("minecraft:stone", true, 20.0);
        check("minecraft:cobblestone", true, 6.0);
        check("minecraft:obsidian", false, 1.0);
        check("minecraft:dirt", true, 1.0);
        player.getInventory().setItemInHand(ItemStack::air());
    }

    void checkSwordMining(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &block) {
        player.setOnGround(true);
        const auto check = [&](const char *name, double ticks) {
            owner.getLevelFor(player).setBlockState(block.x, block.y, block.z, BlockState(name));
            BlockActionHandler::startBreakingBlock(owner, player, block, 0);
            require(player.isBreakingBlock() && std::abs(player.getBreakSpeed() - 1.0 / ticks) < 1e-6,
                    "Unexpected mining rate for the held item");
            player.stopBreakingBlock();
        };

        player.getInventory().setItemInHand(ItemStack::air());
        check("minecraft:melon_block", 30.0);
        for (const char *sword: {"minecraft:wooden_sword", "minecraft:iron_sword", "minecraft:netherite_sword"}) {
            player.getInventory().setItemInHand(owner.createItemStack(sword, 1));
            check("minecraft:melon_block", 20.0);
            check("minecraft:pumpkin", 20.0);
            check("minecraft:oak_leaves", 4.0);
            check("minecraft:web", 8.0);
            check("minecraft:bamboo", 1.0);
            check("minecraft:dirt", 15.0);
        }
        player.getInventory().setItemInHand(ItemStack::air());
    }

    void checkMiningEffects(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &block) {
        owner.getLevelFor(player).setBlockState(block.x, block.y, block.z, BlockState("minecraft:dirt"));
        player.setOnGround(true);

        const auto breakSpeed = [&]() {
            BlockActionHandler::startBreakingBlock(owner, player, block, 0);
            require(player.isBreakingBlock(), "Mining with effects did not start");
            const double speed = player.getBreakSpeed();
            player.stopBreakingBlock();
            return speed;
        };
        const double baseSpeed = breakSpeed();
        const auto checkEffect = [&](MobEffectId id, int32_t amplifier, double legacy, double modern) {
            MobEffectInstance effect;
            effect.mId = id;
            effect.mAmplifier = amplifier;
            effect.mDuration = 200;
            player.addEffect(effect);

            ProtocolCapabilities capabilities;
            capabilities.mProtocolVersion = 2225;
            player.setCodec(std::make_shared<ProtocolCodec>(capabilities));
            require(std::abs(breakSpeed() / baseSpeed - legacy) < 1e-6,
                    "Legacy client used the wrong mining effect multiplier");

            capabilities.mProtocolVersion = 2259;
            player.setCodec(std::make_shared<ProtocolCodec>(capabilities));
            require(std::abs(breakSpeed() / baseSpeed - modern) < 1e-6,
                    "26.70 client used the wrong mining effect multiplier");

            player.removeEffect(id);
            player.setCodec(nullptr);
        };

        checkEffect(MobEffectId::Haste, 1, 2.016, 1.4);
        checkEffect(MobEffectId::ConduitPower, 0, 1.44, 1.2);
        checkEffect(MobEffectId::MiningFatigue, 2, 0.009261, 0.027);

        // the eyes under water slow the digging, not the swimming pose
        player.getFlags().set(ActorFlag::Swimming, true);
        require(std::abs(breakSpeed() / baseSpeed - 1.0) < 1e-6, "Swimming out of the water slowed the digging");
        player.getFlags().set(ActorFlag::Swimming, false);
        owner.getLevelFor(player).setBlockState(0, 251, 0, VanillaBlocks::WATER().toBlockState());
        require(std::abs(breakSpeed() / baseSpeed - 0.2) < 1e-6, "Eyes under water did not slow the digging");
        owner.getLevelFor(player).setBlockState(0, 251, 0, BlockState("minecraft:air"));
    }

    void checkMelonBreak(const std::filesystem::path &directory, bool authoritative) {
        ServerNetworkHandler owner("Melon", "", 1);
        const std::string config = "spawn-protection=0\nserver-authoritative-block-breaking=";
        owner.setProperties(settings(directory, config + (authoritative ? "true\n" : "false\n")));
        const NetworkIdentifier id("melon", 9011);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        Level &level = owner.getLevelFor(player);
        level.dropChunk(0, 0);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(0.5f, 250.0f, 0.5f));
        player.setRotation(Vector3f(0, 0, 0));
        player.setOnGround(true);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setGameType((int32_t) GameType::Survival);
        player.getInventoryManager().attach(&player, &owner);
        player.getInventory().setItemInHand(ItemStack::air());
        player.rememberSentChunk(0);
        const Vector3i block(0, 251, 2);
        level.setBlockState(block.x, block.y, block.z, BlockState("minecraft:melon_block"));
        int sent = 0;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) == MinecraftPacketIds::AddItemActor) {
                ReadOnlyBinaryStream body(bytes);
                AddItemActorPacket spawn;
                spawn.readHeader(body);
                spawn.read(body, owner.getCodecContext());
                const ItemStack &item = spawn.mItemInHand;
                if (!item.isAir() && item.mDefinition->getIdentifier() == "minecraft:melon_slice")
                    sent += item.mCount;
            }
            return false;
        });
        PlayerActionPacket action;
        action.mRuntimeActorId = player.getRuntimeId();
        action.mBlockPosition = block;
        action.mFace = 2;
        action.mAction = PlayerActionType::StartBreak;
        action.handle(id, owner);
        require(player.isBreakingBlock(), "The hand break did not start");
        for (int tick = 1; tick <= 30; ++tick) {
            ServerTickProbe::advance(owner, 1);
            BlockActionHandler::continueBreakingBlock(owner, player);
            if (tick < 30 || !authoritative)
                require(player.isBreakingBlock() && sent == 0, "The melon broke too soon");
        }
        if (authoritative)
            require(!player.isBreakingBlock() && sent > 0, "The server did not finish the melon on tick 30");
        else
            require(player.hasCompletedBreakProgress(), "The simulated miner would wait another tick");
        action.mAction = PlayerActionType::BlockPredictDestroy;
        action.handle(id, owner);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(level.getBlockState(block.x, block.y, block.z).mName == "minecraft:air", "The melon remained");
        require(sent >= 3 && sent <= 7 && owner.getItemEntities().size() == 1
                        && owner.getItemEntities().front()->getItem().mCount == sent,
                "The miner did not receive exactly the spawned melon slices");
    }

    void checkMining(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Block regression", "", 1);
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        player.setPosition(Vector3f(0.5f, 250.0f, 0.5f));
        player.setRotation(Vector3f(0, 0, 0));
        const Vector3i outsideBase(0, 251, 8);
        const Vector3i outsideScaled(0, 251, 11);
        const Vector3i block(0, 251, 2);
        auto legacy = settings(directory, "server-authoritative-block-breaking=false\nspawn-protection=0\n");
        owner.setProperties(legacy);
        require(!BlockActionHandler::canBreakBlock(owner, player, outsideBase), "Legacy reach was extended");
        auto authoritative = settings(directory, "server-authoritative-block-breaking=true\n"
                                                 "server-authoritative-block-breaking-range-scalar=1.5\n"
                                                 "spawn-protection=0\n");
        owner.setProperties(authoritative);
        // a break is refused in a column not in memory
        owner.getLevelFor(player).getChunk(0, 0);
        require(BlockActionHandler::canBreakBlock(owner, player, outsideBase), "Mining range scalar was ignored");
        require(!BlockActionHandler::canBreakBlock(owner, player, outsideScaled),
                "Scaled mining reach exceeded its bound");
        require(!BlockActionHandler::canInteractWithBlock(player, outsideBase),
                "Mining scalar extended placement reach");
        player.setPosition(Vector3f(std::numeric_limits<float>::quiet_NaN(), 250, 0.5f));
        require(!BlockActionHandler::canBreakBlock(owner, player, block), "Nonfinite position passed reach validation");
        player.setPosition(Vector3f(0.5f, 250.0f, 0.5f));
        // setProperties reloads worlds: no Level reference survives a settings change
        const auto level = [&]() -> Level & { return owner.getLevelFor(player); };
        level().setBlockState(block.x, block.y, block.z, BlockState("minecraft:slime"));
        player.startBreakingBlock(block, 0, 1.0, owner.getCurrentTick() - 1);
        BlockActionHandler::continueBreakingBlock(owner, player);
        require(level().getBlockState(block.x, block.y, block.z).mName == "minecraft:air",
                "Authoritative tick did not complete ready mining");
        owner.setProperties(legacy);
        level().setBlockState(block.x, block.y, block.z, BlockState("minecraft:slime"));
        player.startBreakingBlock(block, 0, 1.0, owner.getCurrentTick() - 1);
        BlockActionHandler::continueBreakingBlock(owner, player);
        require(level().getBlockState(block.x, block.y, block.z).mName == "minecraft:slime",
                "Legacy mode completed mining before client confirmation");
        BlockActionHandler::completeBreakingBlock(owner, player, block);
        require(level().getBlockState(block.x, block.y, block.z).mName == "minecraft:air",
                "Legacy mode rejected ready client confirmation");
        for (const auto &config: {legacy, authoritative}) {
            owner.setProperties(config);
            level().setBlockState(block.x, block.y, block.z, BlockState("minecraft:stone"));
            player.startBreakingBlock(block, 0, 0.001, owner.getCurrentTick());
            BlockActionHandler::completeBreakingBlock(owner, player, block);
            require(level().getBlockState(block.x, block.y, block.z).mName == "minecraft:stone",
                    "Configuration bypassed the minimum mining time");
            player.stopBreakingBlock();
            BlockActionHandler::completeBreakingBlock(owner, player, block);
            require(level().getBlockState(block.x, block.y, block.z).mName == "minecraft:stone",
                    "Unstarted mining was accepted");
        }

        checkFinishState(owner, player, block);
        checkPackBlock(owner, player, block);
        checkPackTool(owner, player, block);
        checkSwordMining(owner, player, block);
        checkMiningEffects(owner, player, block);
    }

    // the ore the client lights itself must light here too: sent back dark, the client lights it again and floods the
    // server with uses
    void checkRedstoneOre() {
        ServerNetworkHandler owner("Redstone ore", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3i position(8, 100, 8);
        const NetworkIdentifier id("redstone-ore", 9201);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9201).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.5f, 101.0f, 8.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        const auto blockHere = [&]() -> const Block & {
            const Block *block = VanillaBlocks::fromState(level.getBlockState(position.x, position.y, position.z));
            require(block != nullptr, "the ore has no block");
            return *block;
        };
        const auto isHere = [&](const char *name) {
            return level.getBlockState(position.x, position.y, position.z).mName == name;
        };
        for (const auto &[dark, lit]:
             {std::pair{BlockNames::REDSTONE_ORE, BlockNames::LIT_REDSTONE_ORE},
              std::pair{BlockNames::DEEPSLATE_REDSTONE_ORE, BlockNames::LIT_DEEPSLATE_REDSTONE_ORE}}) {
            const auto darken = [&, dark = dark] {
                level.setBlockState(position.x, position.y, position.z, BlockState(dark));
                require(!blockHere().hasRandomTick(), "a dark ore ticks");
            };
            darken();
            require(blockHere().onTouch(owner, player, position, BlockState(dark)) && isHere(lit),
                    "using an ore did not light it");
            require(blockHere().onTouch(owner, player, position, BlockState(lit)) && isHere(lit),
                    "using a lit ore was not answered");
            require(blockHere().hasRandomTick(), "a lit ore never goes dark");
            blockHere().onRandomTick(owner, level, position, BlockState(lit));
            require(isHere(dark), "a lit ore did not go dark");

            require(!blockHere().onPunch(owner, player, position, BlockState(dark)) && isHere(lit),
                    "hitting an ore did not light it, or kept it from breaking");
            darken();
            player.getFlags().set(ActorFlag::Sneaking, true);
            blockHere().onStepOn(owner, player, position, BlockState(dark));
            require(isHere(dark), "sneaking over an ore lit it");
            player.getFlags().set(ActorFlag::Sneaking, false);
            blockHere().onStepOn(owner, player, position, BlockState(dark));
            require(isHere(lit), "walking on an ore did not light it");
        }
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-block-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        checkSettings(directory);
        checkMining(directory);
        checkMelonBreak(directory, false);
        checkMelonBreak(directory, true);
        checkRedstoneOre();
    } catch (const std::exception &error) {
        std::clog << "Block breaking regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
