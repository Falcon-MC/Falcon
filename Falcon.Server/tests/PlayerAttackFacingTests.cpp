#include "Network/Handler/BadPacketHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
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

    void meleeImpaling() {
        ServerNetworkHandler owner("Melee Impaling", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.dropChunk(0, 0);
        LevelChunk &chunk = level.insertChunk(LevelChunk(0, 0));
        chunk.setPopulated(true);
        chunk.setBiome(BiomeIds::PLAINS);
        level.setRainingState(false);

        const NetworkIdentifier id("impaling", 100);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(5.5f, 100.0f, 5.5f));
        player.setOnGround(true);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventoryManager().attach(&player, &owner);

        const auto damage = [&](int32_t x, int32_t enchantment, bool spin = false) {
            ServerActor *cow = owner.spawnActor(level, "minecraft:cow", Vector3f((float) x + 0.5f, 100.0f, 6.5f));
            require(cow != nullptr, "impaling target did not spawn");
            cow->setMaxHealth(30.0f);
            cow->setHealth(30.0f);
            ItemStack trident = owner.createItemStack("minecraft:trident", 1);
            if (enchantment > 0)
                ItemEnchantments::write(trident, {{EnchantmentIds::IMPALING, enchantment}, {EnchantmentIds::RIPTIDE, 1}});
            player.getInventory().setItemInHand(trident);

            if (spin) {
                player.setPosition(Vector3f((float) x + 0.5f, 100.0f, 5.9f));
                player.startSpinAttack(owner);
                player.tickSpinAttack(owner);
            } else {
                require(player.attackActor(owner, cow->getRuntimeId(), false), "trident attack did not land");
            }
            return 30.0f - cow->getHealth();
        };

        level.setBlock(Vector3i(7, 100, 6), BlockState("minecraft:water"), true);
        level.setBlock(Vector3i(8, 100, 6), BlockState("minecraft:water"), true);
        level.setBlock(Vector3i(11, 100, 6), BlockState("minecraft:water"), true);
        const float base = damage(7, 0);
        require(damage(8, 2) == base + 5.0f, "Impaling II did not add five in melee against a target in water");
        require(damage(9, 2) == base, "Impaling gave a bonus against a dry target");

        level.setRainingState(true);
        require(damage(10, 2) == base + 5.0f, "Impaling II did not add five in rain");
        level.setRainingState(false);
        require(damage(11, 2, true) == base + 5.0f, "the Riptide hit lost the Impaling bonus");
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

    void chargeInput() {
        ServerNetworkHandler owner("Charge input", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const NetworkIdentifier id("input", 100);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 100).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.5f, 64.0f, 6.5f));
        player.keepPreviousPosition();
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:iron_spear", 1));
        ServerActor *cow = owner.spawnActor(level, "minecraft:cow", Vector3f(8.5f, 64.0f, 10.0f));
        require(cow != nullptr, "cow did not spawn");

        InventoryTransactionPacket click;
        click.mTransactionType = InventoryTransactionType::ItemUseOnEntity;
        click.mRuntimeActorId = cow->getRuntimeId();
        click.mHotbarSlot = player.getInventory().getSelectedSlot();
        InventoryHandler::handleTransaction(owner, player, click);
        require(player.getFlags().get(ActorFlag::UsingItem) && player.getClientFlags().get(ActorFlag::UsingItem),
                "an ignored cow interaction did not start a client charge");
        const int64_t start = player.getItemUseStartTick();
        MovementInputProbe::step(owner, player, start + 1);
        click.mTransactionType = InventoryTransactionType::ItemUse;
        click.mActionType = 1;
        InventoryHandler::handleTransaction(owner, player, click);
        require(player.getFlags().get(ActorFlag::UsingItem) && player.getItemUseStartTick() == start,
                "a second use reset the charge");

        player.setRotation(Vector3f(10.0f, 0.0f, 0.0f));
        const auto runAlongside = [&](int32_t elapsed) {
            player.keepPreviousPosition();
            cow->keepPreviousPosition();
            player.setPosition(Vector3f(8.5f, 64.0f, player.getPosition().z + 0.28f));
            cow->setPosition(Vector3f(8.5f, 64.0f, cow->getPosition().z + 0.28f));
            cow->setMotion(Vector3f());
            MovementInputProbe::step(owner, player, start + elapsed);
            return cow->getMotion().z > 0.0f;
        };
        const float health = cow->getHealth();
        require(runAlongside(12), "a fast holder did not push a fleeing cow");
        require(!runAlongside(22), "the same charge pushed again within ten ticks");
        require(runAlongside(23), "the charge could not push again after eleven ticks");
        require(cow->getHealth() == health, "matching speeds should cause no damage");

        ServerActor *rider = owner.spawnActor(level, "minecraft:pig", cow->getPosition());
        require(rider != nullptr && RideSystem::mount(owner, *rider, *cow, false), "could not mount the rider");
        player.keepPreviousPosition();
        cow->keepPreviousPosition();
        player.setPosition(Vector3f(8.5f, 64.0f, player.getPosition().z + 0.6f));
        cow->setPosition(Vector3f(8.5f, 64.0f, cow->getPosition().z + 0.6f));
        rider->setPosition(Vector3f(8.5f, 65.0f, cow->getPosition().z));
        player.setRotation(Vector3f());
        const float riderHealth = rider->getHealth();
        MovementInputProbe::step(owner, player, start + 24);
        require(!rider->isRiding() && rider->getHealth() == riderHealth,
                "a fast charge should dismount but not damage a rider matching its speed");

        click.mTransactionType = InventoryTransactionType::ItemRelease;
        click.mActionType = 0;
        InventoryHandler::handleTransaction(owner, player, click);
        require(!player.getFlags().get(ActorFlag::UsingItem) && !player.getClientFlags().get(ActorFlag::UsingItem),
                "releasing left the spear charged");

        PlayerAuthInputPacket input;
        input.mPosition = player.getEyePosition();
        input.mInputData = {(int32_t) PlayerAuthInputData::StartUsingItem};
        MovementHandler::handlePlayerAuthInput(owner, id, player, input);
        require(!player.getFlags().get(ActorFlag::UsingItem), "the start flag alone started a charge");
        input.mHasItemUseTransaction = true;
        input.mItemUseTransaction.mActionType = 1;
        MovementHandler::handlePlayerAuthInput(owner, id, player, input);
        require(player.getFlags().get(ActorFlag::UsingItem) && player.getItemUseStartTick() == start + 24,
                "a click did not start a fresh charge");
    }

    struct Strike {
        float mDamage;
        bool mPushed;
    };

    Strike charge(float pigDistance, float step, int32_t elapsedTicks, float pigStep = 0.0f,
                  bool creative = false, float edge = 0.0f) {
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
        if (creative)
            player.setGameType((int32_t) GameType::Creative);
        player.setRotation(Vector3f(creative ? 12.0f : 17.5f, 0.0f, 0.0f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        const ItemStack spear = owner.createItemStack("minecraft:iron_spear", 1);
        player.getInventory().setItemInHand(spear);
        player.setPosition(Vector3f(8.5f, 64.0f, z));
        player.keepPreviousPosition();
        player.setPosition(Vector3f(8.5f, 64.0f, z + step));

        const float health = pig->getHealth();
        Vector3f end = pig->getPosition();
        if (edge > 0.0f)
            end.x += pig->getSize().mWidth * pig->getCollisionScale() * 0.5f + edge;
        pig->setPosition(Vector3f(end.x, end.y, end.z - pigStep));
        pig->keepPreviousPosition();
        pig->setPosition(end);
        pig->setMotion(Vector3f());
        // a whole tick: the speed is lost when something before the charge forgets where the player came from
        const int64_t tick = 1000;
        owner.startItemUse(player, spear, 0);
        player.setItemUseStartTick(tick - elapsedTicks);
        MovementInputProbe::step(owner, player, tick);
        return {health - pig->getHealth(), pig->getMotion().z > 0.0f};
    }

    // the iron spear charges after 12 ticks, for 225, from 2 to 4.5 blocks, at 4.6 blocks a second or more
    void chargeWithSpear() {
        const float sprint = 0.28f;
        const Strike first = charge(3.7f, sprint, 12);
        require(first.mDamage == 6.0f && first.mPushed, "expected one base damage and five from the sprint");
        require(charge(6.0f, sprint, 20).mDamage == 0.0f, "a charge reached past 4.5 blocks");
        require(charge(6.0f, sprint, 20, 0.0f, true).mDamage > 0.0f, "creative lost its longer reach");
        require(charge(3.7f, sprint, 20, 0.0f, false, 0.1f).mDamage > 0.0f, "the hitbox margin was lost");
        require(charge(3.7f, sprint, 20, 0.0f, false, 0.2f).mDamage == 0.0f, "the margin doubled on each side");
        require(charge(0.6f, sprint, 20).mDamage == 0.0f, "a charge hit closer than 2 blocks");
        require(charge(3.7f, 0.21f, 20).mDamage == 0.0f, "a walking player charged");
        require(charge(3.7f, sprint, 11).mDamage == 0.0f, "a charge hurt before its delay");
        require(charge(3.7f, sprint, 146).mPushed, "the push ended a tick early");
        const Strike late = charge(3.7f, sprint, 147);
        require(late.mDamage > 0.0f && !late.mPushed, "the push lasted into the damage-only window");
        require(charge(3.7f, sprint, 236).mDamage > 0.0f, "damage ended a tick early");
        require(charge(3.7f, sprint, 237).mDamage == 0.0f, "a charge hurt past its time");
        const Strike fleeing = charge(3.7f, sprint, 20, 0.2f);
        require(fleeing.mDamage == 0.0f && fleeing.mPushed, "a fleeing target should only be pushed");
        const Strike approaching = charge(3.7f, 0.0f, 20, -sprint);
        require(approaching.mDamage > 0.0f && !approaching.mPushed, "the target's approach should only hurt");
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
        meleeImpaling();
        jabWithSpear();
        lungeFollowsTheLook();
        chargeInput();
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
