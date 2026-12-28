#include "Network/Connector.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ResourcePackChunkDataPacket.h"
#include "Protocol/Packets/ResourcePackChunkRequestPacket.h"
#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Protocol/Packets/ResourcePackDataInfoPacket.h"
#include "Resources/ResourcePackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
    const std::string PACK_ID = "3f1e2d4c-5b6a-4978-8f0e-1a2b3c4d5e6f";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class RecordingPeer : public NetworkPeer {
    public:
        void sendPacket(const std::string &data, Reliability, Compressibility) override {
            std::lock_guard<std::mutex> lock(mMutex);
            mMessages.push_back(data);
        }

        DataStatus receivePacket(std::string &) override {
            return DataStatus::NoData;
        }

        NetworkStatus getNetworkStatus() const override {
            return NetworkStatus();
        }

        bool usesGamePacketId() const override {
            return false;
        }

        std::vector<std::string> messages() {
            std::lock_guard<std::mutex> lock(mMutex);
            return mMessages;
        }

    private:
        std::mutex mMutex;
        std::vector<std::string> mMessages;
    };

    class JoiningConnector : public Connector {
    public:
        JoiningConnector(NetworkIdentifier id, std::shared_ptr<NetworkPeer> peer)
                : mId(std::move(id)), mPeer(std::move(peer)) {}

        bool host(const ConnectionDefinition &) override {
            return true;
        }

        void disconnect() override {}

        void runEvents() override {
            if (mPeer != nullptr)
                mCallbacks->onNewIncomingConnection(mId, std::move(mPeer));
            mPeer = nullptr;
        }

        std::shared_ptr<NetworkPeer> getPeerForUser(const NetworkIdentifier &) override {
            return nullptr;
        }

        TransportLayer getNetworkType() const override {
            return TransportLayer::NetherNet;
        }

        bool isIPv4Supported() const override {
            return true;
        }

        bool isIPv6Supported() const override {
            return false;
        }

    private:
        NetworkIdentifier mId;
        std::shared_ptr<NetworkPeer> mPeer;
    };

    std::vector<std::string> packetsOf(const std::string &message) {
        std::vector<std::string> packets;
        ReadOnlyBinaryStream stream(message);
        while (!stream.feof())
            packets.push_back(stream.get(stream.getUnsignedVarInt()));
        return packets;
    }

    template <typename PacketType>
    PacketType decode(const std::string &payload, const PacketCodecContext &context) {
        ReadOnlyBinaryStream stream(payload);
        PacketType packet;
        packet.readHeader(stream);
        packet.read(stream, context);
        return packet;
    }

    std::vector<std::string> waitForMessages(RecordingPeer &peer, size_t count) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (peer.messages().size() < count && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return peer.messages();
    }

    // the client moves its bar when a message arrives: chunks sharing one move it once
    void eachChunkMovesTheBar(ServerNetworkHandler &server) {
        const NetworkIdentifier id("downloading", 4320);
        const auto peer = std::make_shared<RecordingPeer>();
        NetworkHandler &network = server.getNetworkHandler();
        network.addConnector(std::make_unique<JoiningConnector>(id, peer));
        network.startIoThread();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (network.getConnectionCount() == 0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        require(network.getConnectionCount() == 1, "the client did not connect");

        ResourcePack pack;
        pack.mUuid = Uuid::fromString(PACK_ID);
        pack.mUuidString = PACK_ID;
        pack.mVersion = "1.0.0";
        for (size_t i = 0; i < 1000 * 1000; ++i)
            pack.mData.push_back((char) (i * 31 + i / 251));
        pack.mSize = pack.mData.size();
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4320).first->second;
        player.setResourcePackOffer(std::make_shared<ResourcePackOffer>(ResourcePackOffer{{pack}, false}));
        player.setLoginState(ServerPlayer::LoginState::ResourcePacksSent);

        ResourcePackClientResponsePacket response;
        response.mStatus = ResourcePackClientResponsePacket::Status::SendPacks;
        response.mPackIds = {PACK_ID + "_1.0.0"};
        response.handle(id, server);
        const std::vector<std::string> announced = waitForMessages(*peer, 1);
        require(announced.size() == 1, "the pack was not announced");
        const auto info = decode<ResourcePackDataInfoPacket>(packetsOf(announced.front()).front(),
                                                             server.getCodecContext());
        require(info.mChunkCount >= 5, "a one megabyte pack goes out in " + std::to_string(info.mChunkCount)
                                               + " chunks: the bar jumps");

        for (int32_t index = 0; index < info.mChunkCount; ++index) {
            ResourcePackChunkRequestPacket request;
            request.mPackId = pack.mUuid;
            request.mPackVersion = pack.mVersion;
            request.mChunkIndex = index;
            request.handle(id, server);
        }
        const std::vector<std::string> messages = waitForMessages(*peer, 1 + (size_t) info.mChunkCount);
        require(messages.size() == 1 + (size_t) info.mChunkCount,
                std::to_string(info.mChunkCount) + " chunks went out in " + std::to_string(messages.size() - 1)
                        + " messages");

        std::string received;
        for (size_t i = 1; i < messages.size(); ++i) {
            const std::vector<std::string> packets = packetsOf(messages[i]);
            require(packets.size() == 1, "two chunks share a message");
            const auto chunk = decode<ResourcePackChunkDataPacket>(packets.front(), server.getCodecContext());
            require(chunk.mProgress == (int64_t) received.size(), "a chunk is out of place");
            received += chunk.mData;
        }
        require(received == pack.mData, "the chunks do not make the pack");
        server.erasePlayer(id);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-pack-download-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        ServerNetworkHandler server("Resource pack download", "", 1);
        eachChunkMovesTheBar(server);
        std::cout << "resource pack download checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
