#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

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
        require(!finish(5, 1.0, true, false), "A break finished before its fastest time was accepted");
    }

    void checkThrowAfterBreak(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Throw after mining", "", 1);
        owner.setProperties(settings(directory, "spawn-protection=0\n"));
        NetworkIdentifier id("thrower", 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, owner.allocateRuntimeId()).first->second;
        Level &level = owner.getLevelFor(player);
        const Vector3i block(4, 245, 4);
        level.getChunk(0, 0).setPopulated(true);
        player.moveToLevel(level);
        level.setBlockState(block.x, block.y - 3, block.z, BlockState("minecraft:stone"));
        level.setBlockState(block.x, block.y, block.z, BlockState("minecraft:dirt"));
        player.setPosition(Vector3f(4.5f, 246.0f, 4.5f));
        player.setRotation(Vector3f(90.0f, 0.0f, 0.0f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.rememberSentChunk(0);

        bool sentAir = false;
        bool sentFall = false;
        bool sentSpawn = false;
        const uint32_t airHash = (uint32_t) BlockState("minecraft:air").getHash();
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream stream(bytes);
            unsigned char sender = 0, recipient = 0;
            switch (Packet::peekId(stream, sender, recipient)) {
                case UpdateBlockPacket::ID: {
                    ReadOnlyBinaryStream payload(bytes);
                    UpdateBlockPacket update;
                    update.readHeader(payload);
                    update.read(payload, owner.getCodecContext());
                    if (update.mBlockPosition == block && update.mRuntimeId == airHash)
                        sentAir = true;
                    break;
                }
                case MinecraftPacketIds::AddItemActor:
                    sentSpawn = sentAir;
                    break;
                case MoveActorAbsolutePacket::ID: {
                    ReadOnlyBinaryStream payload(bytes);
                    MoveActorAbsolutePacket move;
                    move.readHeader(payload);
                    move.read(payload, owner.getCodecContext());
                    if (sentSpawn && !move.mOnGround && move.mPosition.y < (float) block.y)
                        sentFall = true;
                    break;
                }
                default:
                    break;
            }
            return false;
        });

        const auto suppressDrop = owner.getEventBus().before().mPlayerDestroyBlock.subscribe(
                [](PlayerDestroyBlockBeforeEvent &event) { event.mDrops.clear(); });
        player.startBreakingBlock(block, 1, 1.0 / 15.0, owner.getCurrentTick() - 15);
        player.addBreakProgress(1.0);
        BlockActionHandler::completeBreakingBlock(owner, player, block);
        owner.getEventBus().before().mPlayerDestroyBlock.unsubscribe(suppressDrop);
        require(level.getBlockState(block.x, block.y, block.z).mName == "minecraft:air",
                "The server retained the block after the player broke it");

        owner._throwItem(player, owner.createItemStack("minecraft:diamond", 1));
        require(owner.getItemEntities().size() == 1, "The throw did not spawn exactly one item");
        for (int tick = 0; tick < 20; ++tick)
            ItemActorHandler::tickItemActors(owner);
        owner.getNetworkHandler().setOutboundFilter(nullptr);

        const ItemActor &item = *owner.getItemEntities().front();
        require(item.isOnGround() && item.getPosition().y == 243.0f,
                "The thrown item did not land under the broken block");
        require(sentAir && sentSpawn && sentFall,
                "The client did not receive the air update followed by the item spawn and fall");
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
        checkThrowAfterBreak(directory);
    } catch (const std::exception &error) {
        std::clog << "Block breaking regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
