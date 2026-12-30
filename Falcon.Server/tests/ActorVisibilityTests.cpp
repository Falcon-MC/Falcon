#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Core/Math/Vector3f.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/ChatHandler.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

class ServerTickProbe {
public:
    static bool refreshedVisibility(const ServerNetworkHandler &owner, const ServerPlayer &player) {
        return owner.mPlayerVisibility.at(player.getRuntimeId()).mRefresh;
    }

    static void advance(ServerNetworkHandler &owner) {
        ++owner.mCurrentTick;
    }
};

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // the chunk offsets the game copies into each level
    const std::pair<int32_t, int32_t> GAME_OFFSETS[] = {
            {-1, -4}, {0, -4}, {1, -4}, {-2, -3}, {-1, -3}, {0, -3},  {1, -3},  {2, -3},  {-3, -2}, {-2, -2},
            {-1, -2}, {0, -2}, {1, -2}, {2, -2},  {3, -2},  {-4, -1}, {-3, -1}, {-2, -1}, {-1, -1}, {0, -1},
            {1, -1},  {2, -1}, {3, -1}, {4, -1},  {-4, 0},  {-3, 0},  {-2, 0},  {-1, 0},  {0, 0},   {1, 0},
            {2, 0},   {3, 0},  {4, 0},  {-4, 1},  {-3, 1},  {-2, 1},  {-1, 1},  {0, 1},   {1, 1},   {2, 1},
            {3, 1},   {4, 1},  {-3, 2}, {-2, 2},  {-1, 2},  {0, 2},   {1, 2},   {2, 2},   {3, 2},   {-2, 3},
            {-1, 3},  {0, 3},  {1, 3},  {2, 3},   {-1, 4},  {0, 4},   {1, 4},
    };

    Vector3f inChunk(int32_t chunkX, int32_t chunkZ) {
        return Vector3f((float) chunkX * 16.0f + 8.0f, 64.0f, (float) chunkZ * 16.0f + 8.0f);
    }

    void movementRecipients() {
        ServerNetworkHandler owner("Visibility", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        std::vector<ServerPlayer *> players;
        for (uint64_t i = 0; i < 4; ++i) {
            const NetworkIdentifier id("visibility", 100 + i);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100 + i).first->second;
            player.moveToLevel(level);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setPosition(Vector3f(1.0f + (float) i, 64.0f, 1.0f));
            players.push_back(&player);
        }
        ServerPlayer &mover = *players[0];
        players[1]->getVisiblePlayers().insert(mover.getRuntimeId());
        players[2]->getVisiblePlayers().insert(mover.getRuntimeId());
        std::vector<NetworkIdentifier> recipients;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &data) {
            ReadOnlyBinaryStream stream(data);
            MovePlayerPacket packet;
            packet.readHeader(stream);
            packet.read(stream, owner.getCodecContext());
            require(packet.mRuntimeActorId == (int64_t) mover.getRuntimeId(), "movement actor changed");
            require(packet.mPosition.x == mover.getPosition().x, "movement position changed");
            recipients.push_back(id);
            return false;
        });
        mover.markMoveBroadcast();
        mover.setPosition(Vector3f(2.0f, 64.0f, 1.0f));
        owner.broadcastPlayerMove(mover);
        owner.broadcastPlayerMove(mover);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(recipients.size() == 2, "movement must reach both visible remote viewers once");
        for (const NetworkIdentifier &id: recipients)
            require(id == players[1]->getNetworkIdentifier() || id == players[2]->getNetworkIdentifier(),
                    "hidden player received movement");
        require(recipients[0] != recipients[1], "movement was duplicated for one viewer");

        size_t hooks = 0;
        owner.getNetworkHandler().setSendHook([&](const std::vector<NetworkIdentifier> &ids, MinecraftPacketIds packet) {
            require(ids.size() == 1, "movement hook recipients were grouped");
            require(packet == MinecraftPacketIds::MovePlayer, "unexpected movement hook packet");
            ++hooks;
            return ids[0] == players[1]->getNetworkIdentifier();
        });
        recipients.clear();
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &) {
            recipients.push_back(id);
            return false;
        });
        mover.setPosition(Vector3f(3.0f, 64.0f, 1.0f));
        owner.broadcastPlayerMove(mover);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        owner.getNetworkHandler().setSendHook(nullptr);
        require(hooks == 2, "movement hook did not run once per visible viewer");
        require(recipients.size() == 1 && recipients[0] == players[1]->getNetworkIdentifier(),
                "per-viewer movement cancellation changed");

        const auto checkBroadcast = [&](const std::function<void()> &send, size_t expected) {
            recipients.clear();
            owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &) {
                recipients.push_back(id);
                return false;
            });
            send();
            require(recipients.size() == expected, "broadcast recipients changed");
            hooks = 0;
            owner.getNetworkHandler().setSendHook([&](const std::vector<NetworkIdentifier> &ids,
                                                      MinecraftPacketIds) {
                require(ids.size() == 1, "broadcast hook recipients were grouped");
                ++hooks;
                return ids[0] == players[1]->getNetworkIdentifier();
            });
            recipients.clear();
            send();
            require(hooks == expected && recipients.size() == 1
                            && recipients[0] == players[1]->getNetworkIdentifier(),
                    "per-viewer broadcast cancellation changed");
            owner.getNetworkHandler().setOutboundFilter(nullptr);
            owner.getNetworkHandler().setSendHook(nullptr);
        };
        // the viewers are told of one swing a tick
        checkBroadcast(
                [&]() {
                    ServerTickProbe::advance(owner);
                    mover.attackActor(owner, 0, false);
                },
                2);
        mover.setName("Alex");
        mover.setXuid("1234567890123456");
        TextPacket incoming;
        incoming.mType = TextPacket::Type::Chat;
        incoming.mSourceName = "Other";
        incoming.mXuid = "9999";
        incoming.mMessage = "hello";
        int echoes = 0;
        recipients.clear();
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &data) {
            ReadOnlyBinaryStream stream(data);
            TextPacket delivered;
            delivered.readHeader(stream);
            delivered.read(stream, owner.getCodecContext());
            if (id == mover.getNetworkIdentifier()) {
                ++echoes;
                require(delivered.mType == TextPacket::Type::Translation && delivered.mNeedsTranslation
                                && delivered.mMessage == "chat.type.text"
                                && delivered.mParameters == std::vector<std::string>{"Alex", "hello"},
                        "the author did not receive a formatted echo");
            } else {
                require(delivered.mType == TextPacket::Type::Chat && delivered.mMessage == "hello"
                                && delivered.mSourceName == mover.getName() && delivered.mXuid == mover.getXuid(),
                        "public chat lost the sender's login identity or trusted the incoming packet");
            }
            recipients.push_back(id);
            return false;
        });
        incoming.handle(mover.getNetworkIdentifier(), owner);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(echoes == 1 && recipients.size() == players.size(), "public chat did not reach each player once");
        echoes = 0;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &data) {
            if (id == mover.getNetworkIdentifier()) {
                ++echoes;
                ReadOnlyBinaryStream stream(data);
                TextPacket delivered;
                delivered.readHeader(stream);
                delivered.read(stream, owner.getCodecContext());
                require(delivered.mType == TextPacket::Type::Raw && delivered.mMessage == "<Alex> 100%",
                        "the sender's percent sign was interpreted as a translation");
            }
            return false;
        });
        ChatHandler::broadcastChat(owner, mover, "100%");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(echoes == 1, "the sender got a missing or duplicate literal echo");
        checkBroadcast([&]() { ChatHandler::broadcastChat(owner, mover, "visibility test"); }, 4);
        SetActorMotionPacket motion;
        motion.mRuntimeActorId = mover.getRuntimeId();
        checkBroadcast([&]() { owner.sendToActorViewers(mover, motion, true); }, 3);

        ServerActor knownActor(500, "minecraft:zombie");
        knownActor.moveToLevel(level);
        knownActor.setPosition(Vector3f(2000.0f, 64.0f, 2000.0f));
        players[1]->getVisibleActors().insert(knownActor.getRuntimeId());
        motion.mRuntimeActorId = knownActor.getRuntimeId();
        checkBroadcast([&]() { owner.sendToActorViewers(knownActor, motion, false); }, 1);

        players[1]->rememberSentChunk(0);
        players[2]->rememberSentChunk(0);
        UpdateBlockPacket update;
        checkBroadcast([&]() {
            BlockActionHandler::broadcastToViewers(owner, level, mover.getPosition(), update);
        }, 2);

        const BlockActionHandler::ViewerBatch viewerBatch(owner);
        NetworkHandler &network = owner.getNetworkHandler();
        const size_t before = network.getPendingOutboundCount();
        BlockActionHandler::broadcastToViewers(owner, level, mover.getPosition(), update);
        require(network.getPendingOutboundCount() == before + 2, "cached broadcast lost a chunk viewer");
        players[1]->getChunkStreamState().mInRadius.insert(0);
        ChunkStreamHandler::invalidateChunk(*players[1], 0);
        BlockActionHandler::broadcastToViewers(owner, level, mover.getPosition(), update);
        require(network.getPendingOutboundCount() == before + 3, "invalidated chunk received a cached update");
        const NetworkIdentifier removedViewer = players[2]->getNetworkIdentifier();
        owner.erasePlayer(removedViewer);
        BlockActionHandler::broadcastToViewers(owner, level, mover.getPosition(), update);
        require(network.getPendingOutboundCount() == before + 3, "disconnected player stayed in the viewer batch");
    }

    void selfDeliveryAfterTeleport() {
        ServerNetworkHandler owner("Self delivery", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const NetworkIdentifier moverId("mover", 100);
        const NetworkIdentifier viewerId("viewer", 101);
        ServerPlayer &mover = owner.getPlayers().try_emplace(moverId, moverId, 100).first->second;
        ServerPlayer &viewer = owner.getPlayers().try_emplace(viewerId, viewerId, 101).first->second;
        for (ServerPlayer *player: {&mover, &viewer}) {
            player->moveToLevel(level);
            player->setLoginState(ServerPlayer::LoginState::Spawned);
            player->setPosition(Vector3f(1.5f, 64.0f, 1.5f));
        }
        viewer.getVisiblePlayers().insert(mover.getRuntimeId());

        std::vector<NetworkIdentifier> recipients;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &) {
            recipients.push_back(id);
            return false;
        });
        SetActorMotionPacket motion;
        motion.mRuntimeActorId = mover.getRuntimeId();
        owner.sendToActorViewers(mover, motion, true);
        require(recipients.size() == 2, "player and viewer did not both receive the packet before the teleport");

        // the index stays where the tick built it: the teleport lands far outside the viewer walk
        mover.setPosition(Vector3f(2000.0f, 64.0f, 2000.0f));
        recipients.clear();
        owner.sendToActorViewers(mover, motion, true);
        require(recipients.size() == 1 && recipients[0] == moverId, "teleported player lost its own packet");

        size_t hooks = 0;
        owner.getNetworkHandler().setSendHook([&](const std::vector<NetworkIdentifier> &ids, MinecraftPacketIds) {
            require(ids.size() == 1 && ids[0] == moverId, "self hook reached another player");
            ++hooks;
            return true;
        });
        recipients.clear();
        owner.sendToActorViewers(mover, motion, true);
        require(hooks == 1 && recipients.size() == 1 && recipients[0] == moverId,
                "teleported player lost its own packet behind a send hook");
        owner.getNetworkHandler().setSendHook(nullptr);

        recipients.clear();
        owner.sendToActorViewers(mover, motion, false);
        require(recipients.empty(), "packet without self reached the player");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    // filtered takes the way that asks each player, the other one the viewers kept for the whole explosion pass
    void explosionViewers(bool filtered) {
        ServerNetworkHandler owner("Explosion viewers", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        for (int32_t x = -1; x <= 1; ++x) {
            for (int32_t z = -1; z <= 1; ++z)
                level.insertChunk(LevelChunk(x, z)).setPopulated(true);
        }
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z)
                level.setBlockState(x, 63, z, BlockState("minecraft:dirt"));
        }
        owner.executeConsoleCommand("gamerule tntexplosiondropdecay false");
        // the protected spawn covers this whole chunk
        level.setSpawnPosition(Vector3i(500, 64, 500));

        std::vector<ServerPlayer *> players;
        for (uint64_t i = 0; i < 3; ++i) {
            const NetworkIdentifier id("blast", 100 + i);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100 + i).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(level);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setPosition(Vector3f(-14.0f, 64.0f, -14.0f));
            players.push_back(&player);
        }
        // the last one never received the chunk that explodes
        players[0]->rememberSentChunk(0);
        players[1]->rememberSentChunk(0);
        if (filtered)
            owner.getNetworkHandler().setOutboundFilter([](const NetworkIdentifier &, std::string &) { return true; });

        // the second blast reaches a part of the drops of the first one
        owner.spawnPrimedTnt(level, Vector3f(4.5f, 64.0f, 8.5f), Vector3f(), 1);
        owner.spawnPrimedTnt(level, Vector3f(11.5f, 64.0f, 8.5f), Vector3f(), 1);
        owner.tickActors();
        owner.getNetworkHandler().setOutboundFilter(nullptr);

        size_t drops = 0;
        std::vector<size_t> seen(players.size());
        for (const std::unique_ptr<ItemActor> &item: owner.getItemEntities()) {
            // destroyed by the next explosion
            const bool gone = item->isRemoved();
            drops += gone ? 0 : 1;
            for (size_t i = 0; i < players.size(); ++i) {
                const bool visible = players[i]->getVisibleActors().contains(item->getRuntimeId());
                require(filtered || !gone || !visible, "a drop destroyed in the same tick was shown");
                seen[i] += visible && !gone ? 1 : 0;
            }
        }
        require(drops != 0, "the explosions dropped nothing");
        require(seen[0] == drops && seen[1] == drops, "a viewer of the chunk missed a drop of the explosions");
        require(seen[2] == 0, "a player without the chunk received a drop of the explosions");
    }

    void visibilityTransitions(bool filtered) {
        ServerNetworkHandler owner("Visibility transitions", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        level.insertChunk(LevelChunk(1, 0)).setPopulated(true);
        LevelChunk &farChunk = level.insertChunk(LevelChunk(5, 0));
        farChunk.setPopulated(true);
        const NetworkIdentifier viewerId("viewer", 100);
        const NetworkIdentifier targetId("target", 101);
        ServerPlayer &viewer = owner.getPlayers().try_emplace(viewerId, viewerId, 100).first->second;
        ServerPlayer &target = owner.getPlayers().try_emplace(targetId, targetId, 101).first->second;
        for (ServerPlayer *player: {&viewer, &target}) {
            player->getAttributes() = ActorAttributes::createPlayerDefaults();
            player->moveToLevel(level);
            player->setLoginState(ServerPlayer::LoginState::Spawned);
            player->setPosition(Vector3f(1.5f, 64.0f, 1.5f));
            player->setUuid(std::to_string(player->getRuntimeId()));
        }
        size_t packets = 0;
        if (filtered) {
            owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &) {
                ++packets;
                return false;
            });
        } else {
            owner.getNetworkHandler().addLocalSession(viewerId);
            owner.getNetworkHandler().addLocalSession(targetId);
        }
        const auto visible = [&]() { return viewer.getVisiblePlayers().count(101) != 0; };
        owner.updatePlayerVisibility();
        require(visible(), "nearby player was not spawned");
        const size_t firstPackets = packets;
        owner.updatePlayerVisibility();
        target.setPosition(Vector3f(3.5f, 64.0f, 1.5f));
        owner.updatePlayerVisibility();
        require(visible() && packets == firstPackets, "movement within a chunk changed visibility");

        target.setPosition(Vector3f(80.5f, 64.0f, 1.5f));
        owner.updatePlayerVisibility();
        require(!visible(), "target leaving range remained visible");
        viewer.setPosition(Vector3f(17.5f, 64.0f, 1.5f));
        owner.updatePlayerVisibility();
        require(visible(), "viewer entering range did not spawn the target");
        owner.setPlayerVisibleTo(viewer, target, false);
        owner.updatePlayerVisibility();
        require(!visible(), "hidden target was respawned");
        owner.setPlayerVisibleTo(viewer, target, true);
        owner.updatePlayerVisibility();
        require(visible(), "shown target remained hidden");

        farChunk.setPopulated(false);
        owner.updatePlayerVisibility();
        require(!visible(), "target in unpopulated chunk remained visible");
        farChunk.setPopulated(true);
        owner.updatePlayerVisibility();
        require(visible(), "target in repopulated chunk remained hidden");
        target.setLoginState(ServerPlayer::LoginState::StartGameSent);
        owner.updatePlayerVisibility();
        require(!visible(), "unspawned target remained visible");
        target.setLoginState(ServerPlayer::LoginState::Spawned);
        owner.updatePlayerVisibility();
        require(visible(), "respawned target remained hidden");
        owner.despawnPlayerFrom(viewer, target, true);
        owner.updatePlayerVisibility();
        require(visible(), "explicit despawn prevented the next visibility refresh");

        Level &nether = owner.getWorlds().getDefault().getLevel(DimensionType::Nether);
        nether.insertChunk(LevelChunk(5, 0)).setPopulated(true);
        target.moveToLevel(nether);
        owner.updatePlayerVisibility();
        require(!visible(), "target in another dimension remained visible");
        target.moveToLevel(level);
        owner.updatePlayerVisibility();
        require(visible(), "returning target remained hidden");
        owner.getPlayers().erase(targetId);
        owner.updatePlayerVisibility();
        require(!visible(), "disconnected target remained visible");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    void visibilityOnDeparture() {
        ServerNetworkHandler owner("Visibility on departure", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const auto addPlayer = [&](uint64_t runtimeId) -> ServerPlayer & {
            const NetworkIdentifier id("visibility", runtimeId);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(level);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setPosition(Vector3f(1.5f, 64.0f, 1.5f));
            player.setUuid(std::to_string(runtimeId));
            return player;
        };
        ServerPlayer &viewer = addPlayer(100);
        ServerPlayer &survivor = addPlayer(101);
        ServerPlayer &first = addPlayer(102);
        ServerPlayer &second = addPlayer(103);
        owner.getNetworkHandler().setOutboundFilter([](const NetworkIdentifier &, std::string &) { return false; });
        owner.updatePlayerVisibility();
        auto &visible = viewer.getVisiblePlayers();
        require(visible.size() == 3, "viewer must begin with three visible players");

        const auto disconnect = [&](ServerPlayer &player) {
            const NetworkIdentifier id = player.getNetworkIdentifier();
            owner.despawnPlayerForViewers(player);
            owner.erasePlayer(id);
            owner.updatePlayerVisibility();
        };
        disconnect(first);
        require(visible.size() == 2 && visible.count(102) == 0, "first departing player remained visible");
        require(!ServerTickProbe::refreshedVisibility(owner, viewer), "departure forced a full viewer refresh");

        visible.erase(survivor.getRuntimeId());
        disconnect(second);
        require(visible.size() == 1 && visible.count(survivor.getRuntimeId()) == 1,
                "departure hid an unrelated visibility change");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    void itemVisibilityTransitions() {
        ServerNetworkHandler owner("Item visibility", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        level.insertChunk(LevelChunk(-1, 0)).setPopulated(true);
        const NetworkIdentifier viewerId("item-viewer", 100);
        ServerPlayer &viewer = owner.getPlayers().try_emplace(viewerId, viewerId, 100).first->second;
        viewer.moveToLevel(level);
        viewer.setLoginState(ServerPlayer::LoginState::Spawned);
        viewer.setPosition(inChunk(0, 0));
        const int64_t first = ChunkStreamHandler::packChunk(0, 0);
        const int64_t second = ChunkStreamHandler::packChunk(-1, 0);
        viewer.rememberSentChunk(first);

        ItemActor *item = owner.dropItem(level, inChunk(0, 0), owner.createItemStack("minecraft:diamond", 1),
                                         Vector3f(), 0);
        require(item != nullptr, "item could not be dropped");
        ServerActor *stand = owner.spawnActor(level, "minecraft:armor_stand", inChunk(0, 0));
        require(stand != nullptr, "armor stand could not be spawned");
        const auto visible = [&]() { return viewer.getVisibleActors().contains(item->getRuntimeId()); };
        owner.updateActorVisibility();
        require(viewer.getVisibleActors().contains(stand->getRuntimeId()), "armor stand was not shown");
        stand->setPosition(inChunk(-1, 0));
        owner.updateActorVisibility();
        require(visible(), "item disappeared from an unchanged view");
        require(!viewer.getVisibleActors().contains(stand->getRuntimeId()), "armor stand in an unsent chunk stayed visible");
        item->setPosition(inChunk(-1, 0));
        owner.updateActorVisibility();
        require(!visible(), "moving into an unsent chunk did not hide the item");
        viewer.forgetSentChunk(first);
        viewer.rememberSentChunk(second);
        owner.updateActorVisibility();
        require(visible(), "a newly sent chunk did not reveal its item");
        LevelChunk &destination = level.getChunk(-1, 0);
        destination.setPopulated(false);
        owner.updateActorVisibility();
        require(!visible(), "losing a populated chunk did not hide the item");
        destination.setPopulated(true);
        owner.updateActorVisibility();
        require(visible(), "populating the chunk again did not reveal the item");
        viewer.setPosition(inChunk(4, 0));
        owner.updateActorVisibility();
        require(!visible(), "leaving the actor range did not hide the item");

        require(!ItemActorHandler::viewerNeedsRefresh(owner, viewer), "unchanged item view requested a full refresh");
        const int64_t distant = ChunkStreamHandler::packChunk(10, 10);
        viewer.rememberSentChunk(distant);
        require(!ItemActorHandler::viewerNeedsRefresh(owner, viewer), "an unrelated chunk invalidated the item view");
        viewer.forgetSentChunk(distant);
        viewer.rememberSentChunk(ChunkStreamHandler::packChunk(4, 0));
        require(ItemActorHandler::viewerNeedsRefresh(owner, viewer), "equal-sized chunk changes left a stale item view");
        require(!ItemActorHandler::viewerNeedsRefresh(owner, viewer), "the refreshed view was not reused");
    }

    void gameOffsets() {
        const std::set<std::pair<int32_t, int32_t>> expected(std::begin(GAME_OFFSETS), std::end(GAME_OFFSETS));
        require(expected.size() == 57, "the game table holds 57 distinct chunks");

        for (const auto &centre: {std::make_pair(0, 0), std::make_pair(-3, 7), std::make_pair(1000, -1000)}) {
            for (int32_t dx = -8; dx <= 8; ++dx) {
                for (int32_t dz = -8; dz <= 8; ++dz) {
                    const bool seen = ChunkStreamHandler::isInActorRange(
                            inChunk(centre.first, centre.second), inChunk(centre.first + dx, centre.second + dz));
                    require(seen == (expected.count(std::make_pair(dx, dz)) != 0),
                            "an actor is sent exactly in the chunks of the game table");
                }
            }
        }
    }

    void viewDistanceIgnored() {
        // a mob 6 chunks away stays hidden however far the chunks stream
        require(!ChunkStreamHandler::isInActorRange(inChunk(0, 0), inChunk(6, 0)),
                "six chunks out is past the actor range");
        require(!ChunkStreamHandler::isInActorRange(inChunk(0, 0), inChunk(3, 3)),
                "the corner at 3, 3 is past the actor range");
        require(ChunkStreamHandler::isInActorRange(inChunk(0, 0), inChunk(4, 1)), "4, 1 is inside the actor range");
    }

    void negativeCoordinates() {
        // chunks come from floored positions: -0.5 is chunk -1, not 0
        require(ChunkStreamHandler::isInActorRange(Vector3f(-0.5f, 64.0f, 0.0f), Vector3f(-64.5f, 64.0f, 0.0f)),
                "-0.5 and -64.5 are four chunks apart");
        require(!ChunkStreamHandler::isInActorRange(Vector3f(0.5f, 64.0f, 0.0f), Vector3f(-64.5f, 64.0f, 0.0f)),
                "0.5 and -64.5 are five chunks apart");
        require(ChunkStreamHandler::isInActorRange(Vector3f(15.9f, 64.0f, -0.1f), Vector3f(-48.0f, 64.0f, -16.0f)),
                "the actor chunk is taken from its floored position");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));

    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-visibility-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    ServerPaths::setRoot(directory);
    int failures = 0;
    const auto check = [&failures](const char *name, const std::function<void()> &run) {
        try {
            run();
            LOG_INFO(LogAreaID::Server, "PASS: %s", name);
        } catch (const std::exception &error) {
            ++failures;
            LOG_ERROR(LogAreaID::Server, "FAIL: %s: %s", name, error.what());
        }
    };

    check("actor range matches the game table", gameOffsets);
    check("actor range ignores the view distance", viewDistanceIgnored);
    check("actor range floors negative positions", negativeCoordinates);

    check("movement batching preserves remote recipients and per-viewer hooks", movementRecipients);
    check("visibility follows chunk, login, dimension and hide transitions", [] { visibilityTransitions(false); });
    check("visibility with outbound callbacks follows the same transitions", [] { visibilityTransitions(true); });
    check("explosions reach the viewers of their chunk only", [] { explosionViewers(false); });
    check("explosions with outbound callbacks reach the same viewers", [] { explosionViewers(true); });
    check("a departure preserves cached visibility and pending refreshes", visibilityOnDeparture);
    check("item visibility follows item movement and changes to a stationary viewer's chunks", itemVisibilityTransitions);
    check("a player keeps its own packets after a same-tick teleport", selfDeliveryAfterTeleport);
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    BedrockLog::flush();
    return failures == 0 ? 0 : 1;
}
