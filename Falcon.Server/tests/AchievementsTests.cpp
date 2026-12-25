#include "Network/Handler/LoginHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AwardAchievementPacket.h"
#include "Protocol/Packets/LegacyTelemetryEventPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // the StartGame a joining player receives, read back from the wire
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

    // the achievements the client is told of while the action runs, by the packet it takes them from
    struct Told {
        std::vector<int32_t> mByTelemetry;
        std::vector<int32_t> mByAward;

        bool operator==(const Told &) const = default;
    };

    template <typename Received>
    Received readAs(const std::string &bytes, ServerNetworkHandler &owner) {
        ReadOnlyBinaryStream body(bytes);
        Received packet;
        packet.readHeader(body);
        packet.read(body, owner.getCodecContext());
        return packet;
    }

    template <typename Action>
    Told toldBy(ServerNetworkHandler &owner, Action &&action) {
        Told told;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const MinecraftPacketIds id = Packet::peekId(header, sender, recipient);
            if (id == MinecraftPacketIds::LegacyTelemetryEvent)
                told.mByTelemetry.push_back(readAs<LegacyTelemetryEventPacket>(bytes, owner).mEventData.mAchievementId);
            else if (id == MinecraftPacketIds::AwardAchievement)
                told.mByAward.push_back(readAs<AwardAchievementPacket>(bytes, owner).mAchievementId);
            return false;
        });
        action();
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        return told;
    }

    void checkAwards(ServerNetworkHandler &owner, ServerPlayer &player) {
        const auto award = [&](AchievementId id) {
            return toldBy(owner, [&] { PlayerAchievements::award(owner, player, id); });
        };

        owner.setCommandsEnabled(true);
        require(award(AchievementId::Beaconator) == Told{} && !player.getAchievements().has(AchievementId::Beaconator),
                "a world with commands awarded an achievement");

        owner.setCommandsEnabled(false);
        require(award(AchievementId::Beaconator) == Told{{63}, {}}, "the client was not told of the achievement");
        require(award(AchievementId::Beaconator) == Told{}, "an achievement was awarded twice");
        require(award(AchievementId::CraftersCraftingCrafters) == Told{{}, {110}},
                "the newest achievement did not go by its own packet");

        Tag saved = Tag::ofCompound();
        player.getAchievements().save(saved);
        PlayerAchievements loaded;
        loaded.load(saved);
        require(loaded.has(AchievementId::Beaconator) && loaded.has(AchievementId::CraftersCraftingCrafters)
                        && !loaded.has(AchievementId::Inception),
                "the save lost or made up achievements");
    }

    void checkArmor(ServerNetworkHandler &owner, ServerPlayer &player) {
        const char *const pieces[] = {"minecraft:netherite_helmet", "minecraft:netherite_chestplate",
                                      "minecraft:netherite_leggings", "minecraft:netherite_boots"};
        for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot) {
            const Told before = toldBy(owner, [&] { PlayerAchievements::onArmorChanged(owner, player); });
            require(before == Told{}, "an armour with a piece missing was enough");
            const ItemStack piece = owner.createItemStack(pieces[slot], 1);
            require(!piece.isAir(), pieces[slot]);
            player.getInventory().setArmor(slot, piece);
        }
        const Told whole = toldBy(owner, [&] { PlayerAchievements::onArmorChanged(owner, player); });
        require(whole == Told{{94}, {}}, "a whole netherite armour gave nothing");
    }

    // the client only reports achievements to Xbox Live in a world that keeps them, and the game keeps them for
    // worlds without commands
    void run() {
        ServerNetworkHandler owner("Achievements", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4301).first->second;
        player.setName("Achiever");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(2.5f, 100.0f, 2.5f));

        owner.setCommandsEnabled(false);
        const std::optional<StartGamePacket> withoutCommands = startGameFor(owner, player);
        require(withoutCommands.has_value(), "no StartGame was sent");
        require(!withoutCommands->mCommandsEnabled && !withoutCommands->mAchievementsDisabled,
                "a world without commands told the client its achievements are off");

        owner.setCommandsEnabled(true);
        const std::optional<StartGamePacket> withCommands = startGameFor(owner, player);
        require(withCommands.has_value() && withCommands->mCommandsEnabled && withCommands->mAchievementsDisabled,
                "a world with commands kept its achievements");

        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &owner);
        checkAwards(owner, player);
        checkArmor(owner, player);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-achievements-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
    } catch (const std::exception &error) {
        std::clog << "Achievements regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    if (result == 0)
        std::cout << "Achievements checks passed\n";
    return result;
}
