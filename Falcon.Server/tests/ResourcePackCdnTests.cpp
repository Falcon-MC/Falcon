#include "Core/Archive/ZipArchive.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ResourcePackChunkRequestPacket.h"
#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Resources/ResourcePackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const std::string CDN_PACK = "3f1e2d4c-5b6a-4978-8f0e-1a2b3c4d5e6f";
    const std::string LOCAL_PACK = "7a9c0b1d-2e3f-4a5b-9c6d-0e1f2a3b4c5d";
    const std::string CDN_URL = "https://cdn.example.com/hosted.zip";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void write(const std::filesystem::path &path, const std::string &data) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << data;
    }

    std::string packArchive(const std::string &name, const std::string &uuid) {
        ZipWriter writer;
        writer.addFile("manifest.json", "{\"format_version\":2,\"header\":{\"name\":\"" + name + "\",\"uuid\":\"" + uuid
                                                + "\",\"version\":[1,0,0]}}");
        return writer.finish();
    }

    std::vector<MinecraftPacketIds> answersTo(ServerNetworkHandler &server, const NetworkIdentifier &id,
                                              const Packet &packet) {
        std::vector<MinecraftPacketIds> sent;
        server.getNetworkHandler().setSendHook([&](const std::vector<NetworkIdentifier> &, MinecraftPacketIds packetId) {
            sent.push_back(packetId);
            return false;
        });
        packet.handle(id, server);
        server.getNetworkHandler().setSendHook({});
        return sent;
    }

    ResourcePackChunkRequestPacket chunkOf(const std::string &pack) {
        ResourcePackChunkRequestPacket request;
        request.mPackId = Uuid::fromString(pack);
        request.mPackVersion = "1.0.0";
        return request;
    }

    // the client asks for hosted packs too when the CDN fails or when another pack has no url
    void serverStillAnswersForHostedPacks(ServerNetworkHandler &server) {
        const NetworkIdentifier id("cdn", 4330);
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4330).first->second;
        player.setResourcePackOffer(server.getResourcePacks().getOffer(false));
        player.setLoginState(ServerPlayer::LoginState::ResourcePacksSent);

        const ResourcePack *hosted = player.getResourcePackOffer()->findById(CDN_PACK);
        const ResourcePack *local = player.getResourcePackOffer()->findById(LOCAL_PACK);
        require(hosted != nullptr && hosted->mCdnUrl == CDN_URL, "the hosted pack is offered without its url");
        require(local != nullptr && local->mCdnUrl.empty(), "the local pack is offered with a url");

        ResourcePackClientResponsePacket response;
        response.mStatus = ResourcePackClientResponsePacket::Status::SendPacks;
        response.mPackIds = {CDN_PACK + "_1.0.0"};
        require(answersTo(server, id, response) == std::vector{MinecraftPacketIds::ResourcePackDataInfo},
                "a client the cdn failed was not told about the pack");
        require(answersTo(server, id, chunkOf(CDN_PACK)) == std::vector{MinecraftPacketIds::ResourcePackChunkData},
                "a client the cdn failed did not get the pack");

        response.mPackIds = {CDN_PACK + "_1.0.0", LOCAL_PACK + "_1.0.0"};
        require(answersTo(server, id, response)
                        == std::vector(2, MinecraftPacketIds::ResourcePackDataInfo),
                "one of the two kinds of packs was not announced");
        require(answersTo(server, id, chunkOf(LOCAL_PACK)) == std::vector{MinecraftPacketIds::ResourcePackChunkData},
                "the local pack is no longer sent");

        response.mStatus = ResourcePackClientResponsePacket::Status::HaveAllPacks;
        require(answersTo(server, id, response) == std::vector{MinecraftPacketIds::ResourcePackStack},
                "a client done with the cdn cannot go on");
        server.erasePlayer(id);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-pack-cdn-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        write(directory / "resource_packs" / "hosted.zip", packArchive("Hosted", CDN_PACK));
        write(directory / "resource_packs" / "local.zip", packArchive("Local", LOCAL_PACK));
        write(directory / "cdn_config.json",
              "{\"resource_packs\":[{\"pack_id\":\"" + CDN_PACK + "\",\"url\":\"" + CDN_URL + "\"}]}");
        ServerPaths::setRoot(directory);
        ServerNetworkHandler server("Resource pack cdn", "", 1);
        serverStillAnswersForHostedPacks(server);
        std::cout << "resource pack cdn checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
