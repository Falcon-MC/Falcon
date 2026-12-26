#include "Network/Handler/BadPacketHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

class MovementInputProbe {
public:
    static void step(ServerNetworkHandler &owner, ServerPlayer &player, int64_t tick) {
        owner.mCurrentTick = tick;
        player.setLastChunkPosition((int32_t) std::floor(player.getPosition().x) >> 4,
                                    (int32_t) std::floor(player.getPosition().z) >> 4);
        owner._tickPlayer(player);
    }
};

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a player standing in a pig's box, eye above it, at its back edge
    void attackFromInsideBox() {
        ServerNetworkHandler owner("Facing", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        auto *pig = dynamic_cast<MobActor *>(owner.spawnActor(level, "minecraft:pig", Vector3f(0.5f, 64.0f, 0.5f)));
        require(pig != nullptr, "pig did not spawn");

        const NetworkIdentifier id("facing", 100);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(0.5f, 64.0f, 0.1f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.rememberSentChunk(0);

        std::vector<std::string> attackSounds;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::LevelSoundEvent)
                return false;
            ReadOnlyBinaryStream body(bytes);
            LevelSoundEventPacket packet;
            packet.readHeader(body);
            packet.read(body, owner.getCodecContext());
            // the game has these sounds for a player only
            if (packet.mSound.rfind("attack.", 0) == 0 && packet.mActorType == "minecraft:player")
                attackSounds.push_back(packet.mSound);
            return false;
        });

        const float health = pig->getHealth();
        // looking straight ahead passes over the pig
        player.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        require(!player.attackActor(owner, pig->getRuntimeId(), true), "hit a pig the player looks over");
        require(pig->getHealth() == health, "pig hurt by a missed look");

        // 45 degrees down hits the pig's top, though its nearest point is straight below
        player.setRotation(Vector3f(45.0f, 0.0f, 0.0f));
        require(player.attackActor(owner, pig->getRuntimeId(), true), "looked at pig not attacked");
        require(pig->getHealth() < health, "looked at pig not hurt");
        require(attackSounds == std::vector<std::string>{"attack.strong"}, "the hit made no sound");

        // the same hit again, within the pig's half second: it does nothing
        player.attackActor(owner, pig->getRuntimeId(), true);
        require(attackSounds.size() == 2 && attackSounds.back() == "attack.nodamage",
                "a hit without damage sounds like one that lands");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    // the attack button with a spear: a jab that hurts standing still, and the push and sound of Lunge
    void jabWithSpear() {
        ServerNetworkHandler owner("Jab", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        auto *pig = dynamic_cast<MobActor *>(owner.spawnActor(level, "minecraft:pig", Vector3f(8.5f, 64.0f, 8.5f)));
        require(pig != nullptr, "pig did not spawn");

        const NetworkIdentifier id("jab", 100);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.5f, 64.0f, 6.5f));
        player.setRotation(Vector3f(34.0f, 0.0f, 0.0f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        ItemStack spear = owner.createItemStack("minecraft:iron_spear", 1);
        ItemEnchantments::write(spear, {{EnchantmentIds::LUNGE, 3}});
        player.getInventory().setItemInHand(spear);

        InventoryTransactionPacket attack;
        attack.mTransactionType = InventoryTransactionType::ItemUse;
        attack.mActionType = 3;
        attack.mBlockFace = 255;
        attack.mHotbarSlot = player.getInventory().getSelectedSlot();
        std::string reason;
        require(!BadPacketHandler::inspect(player, attack, reason), "a jab in the air is a bad packet");

        const float health = pig->getHealth();
        InventoryHandler::handleTransaction(owner, player, attack);
        require(pig->getHealth() < health, "the jab did not hurt");
        // 0.458 a level, less for a look 34 degrees down
        require(std::fabs(player.getMotion().z - 1.374f * std::cos(34.0f * 3.14159265f / 180.0f)) < 0.01f,
                "lunge did not push the player");

        // the spear is still cooling down
        player.setMotion(Vector3f());
        InventoryHandler::handleTransaction(owner, player, attack);
        require(player.getMotion().z == 0.0f, "lunge pushed again during the cooldown");
    }

    // the speed a jab in the air gives with that level of Lunge
    float lungeSpeed(int32_t lungeLevel, float pitch, float food) {
        ServerNetworkHandler owner("Lunge", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        const NetworkIdentifier id("lunge", 100);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setFood(food);
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.5f, 64.0f, 6.5f));
        player.setRotation(Vector3f(pitch, 0.0f, 0.0f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        ItemStack spear = owner.createItemStack("minecraft:iron_spear", 1);
        ItemEnchantments::write(spear, {{EnchantmentIds::LUNGE, lungeLevel}});
        player.getInventory().setItemInHand(spear);

        VanillaItems::fromIdentifier("minecraft:iron_spear")->onUseAsAttack(owner, player, spear);
        require(player.getMotion().y == 0.0f, "lunge lifted the player");
        return std::hypot(player.getMotion().x, player.getMotion().z);
    }

    void lungeFollowsTheLook() {
        require(std::fabs(lungeSpeed(1, 0.0f, 20.0f) - 0.458f) < 0.01f, "wrong push of Lunge I");
        require(std::fabs(lungeSpeed(3, 0.0f, 20.0f) - 1.374f) < 0.01f, "wrong push of Lunge III");
        require(std::fabs(lungeSpeed(3, 60.0f, 20.0f) - 0.687f) < 0.01f, "a steep look did not weaken the push");
        require(lungeSpeed(3, 90.0f, 20.0f) < 0.01f, "lunge pushed a player looking straight down");
        require(lungeSpeed(3, -90.0f, 20.0f) < 0.01f, "lunge pushed a player looking straight up");
        require(lungeSpeed(3, 0.0f, 6.0f) == 0.0f, "a hungry player lunged");
        require(lungeSpeed(3, 0.0f, 7.0f) > 1.0f, "a player with enough food did not lunge");
    }

    // whether a sprinting player holding the charge hurts a pig that far ahead, after that many ticks of use
    bool chargeHurts(float pigDistance, float step, int32_t elapsedTicks) {
        ServerNetworkHandler owner("Charge", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        const float z = 6.5f;
        auto *pig = dynamic_cast<MobActor *>(
                owner.spawnActor(level, "minecraft:pig", Vector3f(8.5f, 64.0f, z + step + pigDistance)));
        require(pig != nullptr, "pig did not spawn");

        const NetworkIdentifier id("charge", 100);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setRotation(Vector3f(17.5f, 0.0f, 0.0f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        const ItemStack spear = owner.createItemStack("minecraft:iron_spear", 1);
        player.getInventory().setItemInHand(spear);
        player.setPosition(Vector3f(8.5f, 64.0f, z));
        player.keepPreviousPosition();
        player.setPosition(Vector3f(8.5f, 64.0f, z + step));

        const float health = pig->getHealth();
        // a whole tick: the speed is lost when something before the charge forgets where the player came from
        const int64_t tick = 1000;
        owner.startItemUse(player, spear, 0);
        player.setItemUseStartTick(tick - elapsedTicks);
        MovementInputProbe::step(owner, player, tick);
        return pig->getHealth() < health;
    }

    // the iron spear charges after 12 ticks, for 225, from 2 to 4.5 blocks, at 4.6 blocks a second or more
    void chargeWithSpear() {
        const float sprint = 0.28f;
        require(chargeHurts(3.7f, sprint, 20), "a charge missed a pig in its reach");
        require(!chargeHurts(6.0f, sprint, 20), "a charge reached past 4.5 blocks");
        require(!chargeHurts(0.6f, sprint, 20), "a charge hit closer than 2 blocks");
        require(!chargeHurts(3.7f, 0.21f, 20), "a walking player charged");
        require(!chargeHurts(3.7f, sprint, 5), "a charge hurt before its delay");
        require(!chargeHurts(3.7f, sprint, 300), "a charge hurt past its time");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-facing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        attackFromInsideBox();
        jabWithSpear();
        lungeFollowsTheLook();
        chargeWithSpear();
        std::cout << "player attack facing checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
