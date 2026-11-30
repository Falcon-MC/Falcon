#include "Core/NBT/NbtIo.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a level.dat as the game writes it: version 10, the body's size, then little endian NBT
    void writeLevelDat(const std::filesystem::path &root, bool education) {
        Tag data = Tag::ofCompound();
        data.putString("LevelName", "Education");
        data.putByte("educationFeaturesEnabled", education ? 1 : 0);
        data.putInt("eduOffer", education ? 1 : 0);
        BinaryStream body;
        NbtIo::writeTag(body, data, NbtVariant::LittleEndian);
        BinaryStream file;
        file.putLInt(10);
        file.putLInt((uint32_t) body.getBuffer().size());
        file.put(body.getBuffer());
        std::filesystem::create_directories(root);
        std::ofstream(root / "level.dat", std::ios::binary) << file.getBuffer();
    }

    std::optional<StartGamePacket> startGameFor(ServerNetworkHandler &owner, ServerPlayer &player) {
        std::optional<StartGamePacket> captured;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::StartGame)
                return false;
            ReadOnlyBinaryStream body(bytes);
            StartGamePacket packet;
            packet.readHeader(body);
            packet.read(body, owner.getCodecContext());
            captured = packet;
            return false;
        });
        LoginHandler::sendStartGame(owner, player);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        return captured;
    }

    // the world's toggle reaches the client and stays in level.dat once the server rewrites it
    void check(const std::filesystem::path &worlds, bool education) {
        ServerNetworkHandler owner("Education", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const std::filesystem::path root = worlds / level.getName();
        writeLevelDat(root, education);
        require(level.openStorage(worlds.string()), "the world did not open");
        require(level.isEducationFeaturesEnabled() == education, "the level read the wrong education toggle");

        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4302).first->second;
        player.setName("Student");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(2.5f, 100.0f, 2.5f));
        const std::optional<StartGamePacket> start = startGameFor(owner, player);
        require(start.has_value() && start->mEduFeaturesEnabled == education
                        && start->mEduEditionOffers == (education ? 1u : 0u),
                "StartGame did not carry the world's education toggle and offer");

        Tag saved;
        std::ifstream in(root / "level.dat", std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ReadOnlyBinaryStream stream(bytes.substr(8));
        saved = NbtIo::readTag(stream, NbtVariant::LittleEndian);
        require(saved.getByte("educationFeaturesEnabled", -1) == (education ? 1 : 0)
                        && saved.getInt("eduOffer", -1) == (education ? 1 : 0),
                "the rewritten level.dat lost the education toggle or offer");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-education-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        check(directory / "on", true);
        check(directory / "off", false);
    } catch (const std::exception &error) {
        std::clog << "Education features regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    if (result == 0)
        std::cout << "Education features checks passed\n";
    return result;
}
