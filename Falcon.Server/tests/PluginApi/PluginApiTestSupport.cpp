#include "PluginApiTestSupport.h"

#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Falcon/Plugin/PluginContainers.h"
#include "Falcon/Plugin/PluginContentRegistry.h"
#include "Falcon/Plugin/PluginGenerators.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Protocol/Packet.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

namespace PluginApiTests {
    namespace {
        // no mobs of the game's own and nothing saved while a case runs
        Level &prepareWorld(ServerNetworkHandler &owner) {
            PropertiesSettings settings;
            settings.setProperty("enable-natural-spawning", "false");
            settings.setProperty("allow-unofficial-clients", "true");
            settings.setProperty("online-mode", "false");
            settings.setProperty("network-encryption", "false");
            settings.setProperty("autosave-interval", "0");
            owner.setProperties(settings);
            Level &level = owner.getWorlds().getDefault().getOverworld();
            level.setOwner(&owner);
            // far away: the land around the spawn is protected
            level.setSpawnPosition(Vector3i(500, 64, 500));
            for (int32_t x = -2; x <= 2; ++x) {
                for (int32_t z = -2; z <= 2; ++z) {
                    // the search for a spawn may have made it
                    level.dropChunk(x, z);
                    level.insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
            const BlockState stone("minecraft:stone");
            for (int32_t x = -16; x < 32; ++x) {
                for (int32_t z = -16; z < 32; ++z)
                    level.setBlockState(x, Server::FLOOR, z, stone);
            }
            return level;
        }

        void record(FalconEvent *event, void *userData) {
            const FalconServerApi &api = PluginServerApi::get();
            SentPacket packet;
            if (FalconPlayer *player = api.eventPlayer(event))
                packet.mPlayer = api.playerName(player);
            packet.mId = api.eventPacketId(event);
            uint32_t length = 0;
            const uint8_t *data = api.eventPacketData(event, &length);
            packet.mBody.assign(reinterpret_cast<const char *>(data), length);
            static_cast<std::vector<SentPacket> *>(userData)->push_back(std::move(packet));
        }
    }

    Server::Server()
            : mLevel(prepareWorld(mOwner)), mPlayer(join("Tester", 7001, Vector3f(2.5f, 100.0f, 2.5f))),
              mScope(&mLoaded) {
        mLoaded.mDescription.mName = "Surface";
        mLoaded.mDescription.mVersion = "1.2.3";
        mLoaded.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(mLoaded);
        require(falcon::detail::entry<SurfacePlugin>(&PluginApiCoverage::table(), handle, &mLoaded.mCallbacks) == 1,
                "the plugin under test did not start");
        mPackets = PluginServerApi::get().subscribe(handle, FALCON_EVENT_DATA_PACKET_SEND, FALCON_PRIORITY_LOWEST, 0,
                                                    &record, &mSent);
        require(mPackets != 0, "the packets cannot be watched");
    }

    Server::~Server() {
        PluginServerApi::get().unsubscribe(mPackets);
        falcon::detail::clearEventCallbacks();
        PluginContainers::getInstance().removePlugin(mLoaded);
        PluginGenerators::getInstance().close(mLoaded);
        PluginGenerators::getInstance().removePlugin(mLoaded);
        PluginContentRegistry::getInstance().removePlugin(mLoaded);
        PluginServerApi::releasePlugin(mLoaded);
        falcon::detail::gInstance.reset();
        falcon::detail::gTasks.clear();
    }

    ServerPlayer &Server::join(const std::string &name, uint64_t runtimeId, const Vector3f &position) {
        const NetworkIdentifier id(name, runtimeId);
        ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, runtimeId, &mOwner).first->second;
        player.setName(name);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(mLevel);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(position);
        player.setOnGround(true);
        player.setLastChunkPosition((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4);
        player.getInventoryManager().attach(&player, &mOwner);
        for (int32_t x = -2; x <= 2; ++x) {
            for (int32_t z = -2; z <= 2; ++z)
                player.rememberSentChunk(ChunkStreamHandler::packChunk(x, z));
        }
        return player;
    }

    falcon::Entity Server::spawn(const std::string &type, const falcon::Vec3 &position) {
        const std::optional<falcon::Entity> spawned = world().spawnEntity(type, position);
        require(spawned.has_value(), "no " + type + " spawned");
        return *spawned;
    }

    void Server::tick(int count) {
        ServerTickProbe::listen(mOwner, true);
        for (int index = 0; index < count; ++index)
            mOwner.tick();
        ServerTickProbe::listen(mOwner, false);
    }

    void Server::setBlock(const Vector3i &position, const std::string &name, const std::string &states) {
        require(world().setBlock({position.x, position.y, position.z}, name, states),
                name + " was not placed over " + blockAt(position));
    }

    void Server::receive(ServerPlayer &from, Packet &packet) {
        BinaryStream stream;
        packet.writeWithHeader(stream, mOwner.getCodecContext());
        static_cast<NetworkHandler::Listener &>(mOwner).onDataReceived(from.getNetworkIdentifier(), stream.getBuffer());
    }

    void Server::clickBlock(ServerPlayer &from, const Vector3i &position, int32_t face) {
        InventoryTransactionPacket packet;
        packet.mTransactionType = InventoryTransactionType::ItemUse;
        packet.mBlockPosition = position;
        packet.mBlockFace = face;
        packet.mHotbarSlot = from.getInventory().getSelectedSlot();
        packet.mItemInHand = from.getInventory().getItemInHand();
        packet.mPlayerPosition = from.getEyePosition();
        // never the same place twice: the server takes that for the last click sent again
        packet.mClickPosition = Vector3f(0.5f + (float) (++mClicks % 20) * 0.01f, face == 1 ? 1.0f : 0.5f, 0.5f);
        packet.mTriggerType = ItemUseTriggerType::PlayerInput;
        packet.mClientInteractPrediction = ItemUsePredictedResult::Success;
        packet.handle(from.getNetworkIdentifier(), mOwner);
    }

    void Server::clickEntity(ServerPlayer &from, const falcon::Entity &entity, bool attack) {
        InventoryTransactionPacket packet;
        packet.mTransactionType = InventoryTransactionType::ItemUseOnEntity;
        packet.mRuntimeActorId = (int64_t) entity.runtimeId();
        packet.mActionType = attack ? 1 : 0;
        packet.mHotbarSlot = from.getInventory().getSelectedSlot();
        packet.mItemInHand = from.getInventory().getItemInHand();
        packet.mPlayerPosition = from.getEyePosition();
        packet.mClickPosition = actorOf(entity).getPosition();
        packet.handle(from.getNetworkIdentifier(), mOwner);
    }

    void Server::hold(const std::string &item, uint32_t count) {
        player().inventory().setItem(player().inventory().selectedSlot(), *falcon::Item::create(item, count));
    }

    size_t Server::sentCount(uint32_t packetId, const std::string &player) const {
        size_t count = 0;
        for (const SentPacket &packet: mSent)
            count += packet.mId == packetId && packet.mPlayer == player ? 1 : 0;
        return count;
    }

    const SentPacket &Server::lastSent(uint32_t packetId, const std::string &player) const {
        for (auto it = mSent.rbegin(); it != mSent.rend(); ++it) {
            if (it->mId == packetId && it->mPlayer == player)
                return *it;
        }
        throw std::runtime_error(player + " was not sent packet " + std::to_string(packetId));
    }

    void decode(ServerNetworkHandler &owner, const SentPacket &sent, Packet &packet) {
        ReadOnlyBinaryStream stream(sent.mBody);
        owner.getCodecContext().getCodec().read(packet, stream, owner.getCodecContext());
    }
}
