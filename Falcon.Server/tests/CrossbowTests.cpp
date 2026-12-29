#include "Core/Event/EventBus.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/EntityDataMap.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner, int64_t ticks) {
        owner.mCurrentTick += ticks;
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    const Tag *chargedItemOf(const ItemStack &crossbow) {
        return crossbow.mTag.getType() == Tag::Type::Compound ? crossbow.mTag.get("chargedItem") : nullptr;
    }

    ServerPlayer &crossbowman(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 3002).first->second;
        player.setName("Crossbowman");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(8.5f, 100.0f, 8.5f));
        player.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        player.setGameType((int32_t) GameType::Survival);

        PlayerInventory &inventory = player.getInventory();
        inventory.setItem(0, owner.createItemStack("minecraft:crossbow", 1));
        inventory.setSelectedSlot(0);
        return player;
    }

    // a full charge loads one arrow and ends the use: shooting must not reload on its own
    void arrowShot() {
        ServerNetworkHandler owner("Crossbow", "", 1);
        ServerPlayer &player = crossbowman(owner);
        PlayerInventory &inventory = player.getInventory();
        ItemStack arrows = owner.createItemStack("minecraft:arrow", 2);
        arrows.mDamage = 6;
        inventory.setItem(9, std::move(arrows));

        int completions = 0;
        int uses = 0;
        auto &events = owner.getEventBus().after();
        const auto completed = events.mItemCompleteUse.subscribe([&](ItemCompleteUseAfterEvent &event) {
            require(event.mItemIdentifier == "minecraft:crossbow" && event.mUseDuration == 25
                            && chargedItemOf(inventory.getItemInHand()) != nullptr && inventory.getItem(9).mCount == 1,
                    "the completion callback preceded loading or lost the charge duration");
            ++completions;
        });
        const auto used = events.mItemUse.subscribe([&](ItemUseAfterEvent &) { ++uses; });

        owner._useHeldItem(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the crossbow did not start loading");
        ServerTickProbe::advance(owner, 25);
        owner._tickItemUse(player);

        const Tag *charged = chargedItemOf(inventory.getItemInHand());
        require(charged != nullptr, "a full charge did not load the crossbow");
        const ItemStack arrow = ItemStackNbt::read(*charged, owner.getCodecContext());
        require(!arrow.isAir() && arrow.mCount == 1, "the loaded arrow is not saved as a one arrow stack");
        require(arrow.mDamage == 6 && inventory.getItemInHand().mDamage == 0,
                "loading lost the tipped arrow effect or wore the crossbow");
        require(!player.getFlags().get(ActorFlag::UsingItem), "the use outlived the charge");
        require(inventory.getItem(9).mCount == 1, "loading did not take one arrow");
        require(completions == 1 && uses == 1, "the charge did not complete exactly once");
        owner._useHeldItem(player);
        require(owner.getActors().empty() && uses == 1, "a click during the fire delay reported an extra use");

        ServerTickProbe::advance(owner, 6);
        owner._useHeldItem(player);
        require(owner.getActors().size() == 1, "the loaded crossbow did not shoot one arrow");
        const ProjectileData &projectile = owner.getActors().begin()->second->getProjectileData();
        const ItemStack &pickup = projectile.mPickupItem;
        require(!pickup.isAir() && pickup.mCount == 1 && pickup.mDamage == 6 && projectile.mPotionId == 5,
                "the tipped arrow lost its effect or cannot be picked up");
        require(chargedItemOf(inventory.getItemInHand()) == nullptr, "the shot left the crossbow loaded");
        require(inventory.getItemInHand().mDamage == 1, "one arrow shot did not wear the crossbow once");

        ServerTickProbe::advance(owner, 1);
        owner._tickItemUse(player);
        require(chargedItemOf(inventory.getItemInHand()) == nullptr, "the crossbow reloaded without a new charge");
        require(inventory.getItem(9).mCount == 1, "an arrow was taken without a new charge");
        require(completions == 1 && uses == 2, "firing did not report exactly one use");
        events.mItemCompleteUse.unsubscribe(completed);
        events.mItemUse.unsubscribe(used);
    }

    void rocketShot(bool multishot) {
        ServerNetworkHandler owner("Crossbow fireworks", "", 1);
        ServerPlayer &player = crossbowman(owner);
        Level &level = owner.getLevelFor(player);
        PlayerInventory &inventory = player.getInventory();

        ItemStack rockets = owner.createItemStack("minecraft:firework_rocket", multishot ? 2 : 1);
        Tag stars = Tag::ofList(Tag::Type::Compound);
        if (multishot) {
            Tag star = Tag::ofCompound();
            star.putByte("FireworkType", 4);
            star.put("FireworkColor", Tag::ofByteArray({1, 4}));
            star.put("FireworkFade", Tag::ofByteArray({3}));
            star.putBool("FireworkTrail", true);
            star.putBool("FireworkFlicker", false);
            stars.addToList(std::move(star));
        }
        Tag fireworks = Tag::ofCompound();
        const int8_t flight = multishot ? 3 : 1;
        fireworks.putByte("Flight", flight);
        fireworks.put("Explosions", std::move(stars));
        rockets.mTag = Tag::ofCompound();
        rockets.mTag.put("Fireworks", std::move(fireworks));

        inventory.setItem(9, rockets);
        owner._useHeldItem(player);
        require(!player.getFlags().get(ActorFlag::UsingItem), "a rocket in the inventory armed the crossbow");
        inventory.setItem(9, ItemStack::air());
        inventory.setOffhand(rockets);
        if (multishot) {
            ItemStack crossbow = inventory.getItemInHand();
            ItemEnchantments::write(crossbow, {{EnchantmentIds::MULTISHOT, 1}});
            inventory.setItemInHand(std::move(crossbow));
            inventory.setItem(9, owner.createItemStack("minecraft:arrow", 2));
        }

        owner._useHeldItem(player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the crossbow ignored the offhand rocket");
        ServerTickProbe::advance(owner, 25);
        owner._tickItemUse(player);
        const Tag *charged = chargedItemOf(inventory.getItemInHand());
        require(charged != nullptr && charged->getString("Name") == "minecraft:firework_rocket",
                "the crossbow loaded different ammunition");
        const ItemStack loaded = ItemStackNbt::read(*charged, owner.getCodecContext());
        const int count = multishot ? 3 : 1;
        require(loaded.mCount == count && loaded.mTag == rockets.mTag, "the loaded stack lost firework metadata");
        require(multishot ? inventory.getOffhand().mCount == 1 && inventory.getItem(9).mCount == 2
                          : inventory.getOffhand().isAir(),
                "charging did not consume exactly one offhand rocket");
        require(inventory.getItemInHand().mDamage == 0, "loading a rocket damaged the crossbow");

        const Tag saved = ItemStackNbt::write(inventory.getItemInHand());
        inventory.setItemInHand(ItemStackNbt::read(saved, owner.getCodecContext()));
        if (multishot)
            ServerTickProbe::advance(owner, -owner.getCurrentTick());
        else
            ServerTickProbe::advance(owner, 6);
        auto &launches = owner.getEventBus().before().mProjectileLaunch;
        const auto cancelled = launches.subscribe([](ProjectileLaunchBeforeEvent &event) { event.cancel(); });
        owner._useHeldItem(player);
        require(owner.getActorMap().empty() && chargedItemOf(inventory.getItemInHand()) != nullptr
                        && inventory.getItemInHand().mDamage == 0,
                "a cancelled launch used up the loaded rocket or damaged the crossbow");
        launches.unsubscribe(cancelled);

        owner._useHeldItem(player);
        require(owner.getActorMap().size() == (size_t) count, "the crossbow launched the wrong number of rockets");
        require(chargedItemOf(inventory.getItemInHand()) == nullptr && inventory.getItemInHand().mDamage == 3,
                "a rocket shot did not unload the crossbow and wear it by three");

        float minDirectionX = 0.0f;
        float maxDirectionX = 0.0f;
        for (const auto &entry: owner.getActorMap()) {
            const auto &actor = entry.second;
            require(actor->hasKind<FireworksRocketFlagComponent>() && actor->getOwnerUniqueId() == player.getUniqueId(),
                    "the shot did not spawn a firework owned by the shooter");
            ProjectileData &data = actor->getProjectileData();
            const int32_t baseLifetime = 10 + flight * 10;
            require(!data.mFireworkAttached && data.mPickupItem.isAir() && data.mFireworkData == rockets.mTag
                            && data.mFireworkLifetime >= baseLifetime && data.mFireworkLifetime <= baseLifetime + 11,
                    "a fired rocket lost its metadata, lifetime or projectile behavior");

            EntityDataMap metadata;
            actor->fillSpawnMetadata(metadata);
            bool hasFireworkData = false;
            bool hasDirection = false;
            for (const EntityDataEntry &entry: metadata.mEntries) {
                if (entry.mId == FireworksRocketActor::ITEM_DATA_ID)
                    hasFireworkData = entry.mFormat == EntityDataFormat::Nbt && entry.mNbtValue == rockets.mTag;
                if (entry.mId == 17 && entry.mFormat == EntityDataFormat::Vector3f) {
                    const Vector3f &direction = entry.mVector3fValue;
                    hasDirection = std::fabs(direction.y) < 0.001f && direction.z > 0.98f;
                    minDirectionX = std::min(minDirectionX, direction.x);
                    maxDirectionX = std::max(maxDirectionX, direction.x);
                }
            }
            require(hasFireworkData && hasDirection, "the rocket lacked spawn metadata for its firework or aim");
        }
        require(!multishot || (minDirectionX < -0.17f && maxDirectionX > 0.17f),
                "the two side rockets did not spread away from the middle shot");

        ServerActor *exposed = owner.spawnActor(level, "minecraft:pig", Vector3f(8.5f, 101.0f, 8.95f));
        ServerActor *covered = owner.spawnActor(level, "minecraft:pig", Vector3f(10.5f, 100.0f, 9.5f));
        require(exposed != nullptr && covered != nullptr, "could not spawn the blast targets");
        level.setBlock(Vector3i(9, 100, 8), BlockState("minecraft:stone"), false);
        level.setBlock(Vector3i(9, 101, 8), BlockState("minecraft:stone"), false);
        level.setBlock(Vector3i(9, 100, 9), BlockState("minecraft:stone"), false);
        level.setBlock(Vector3i(9, 101, 9), BlockState("minecraft:stone"), false);
        const float health = exposed->getHealth();
        const float coveredHealth = covered->getHealth();
        owner.tickActors();
        require(exposed->getHealth() == health, "a firework hurt a mob before its fuse expired");
        for (const auto &entry: owner.getActorMap()) {
            const auto &actor = entry.second;
            if (!actor->hasKind<FireworksRocketFlagComponent>())
                continue;
            require(actor->getPosition().z > player.getPosition().z, "the rocket rose instead of following the aim");
            actor->getProjectileData().mFireworkAge = actor->getProjectileData().mFireworkLifetime;
        }
        owner.tickActors();
        require(owner.getActorMap().size() == 2, "a rocket survived its fuse");
        require(multishot ? exposed->getHealth() < health : exposed->getHealth() == health,
                "the blast did not distinguish a star from a plain rocket");
        require(covered->getHealth() == coveredHealth, "the blast went through the wall");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-crossbow-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        arrowShot();
        rocketShot(false);
        rocketShot(true);
    } catch (const std::exception &error) {
        std::clog << "Crossbow regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
