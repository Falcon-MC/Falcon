#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/NBT/Tag.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Types/ItemStack.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class Actor;
class ActorDamageSource;
class Level;
class MobActor;
class ServerNetworkHandler;
class ServerPlayer;

class MobEquipment {
public:
    static const int MAINHAND = 0;
    static const int OFFHAND = 1;
    static const int HEAD = 2;
    static const int CHEST = 3;
    static const int LEGS = 4;
    static const int FEET = 5;
    static const int BODY = 6;
    static const int SLOT_COUNT = 7;

    static int slotIndexOf(const std::string &slotName);

    const ItemStack &getSlot(int slot) const;

    void setSlot(int slot, ItemStack item);

    const ItemStack &getInventoryItem(int slot) const;

    void setInventoryItem(int slot, ItemStack item);

    int getInventorySize() const {
        return (int) mInventory.size();
    }

    void ensureInventorySize(int size);

    int getArmorCount() const;

    void equipFromTable(ServerNetworkHandler &owner, const MobActor &mob);

    bool equipFromTable(ServerNetworkHandler &owner, const MobActor &mob, const std::string &path);
    void setDropChanceOverride(float chance) {
        mDropChanceOverride = chance;
    }

    void sendTo(ServerNetworkHandler &owner, const ServerPlayer &player, const Actor &actor) const;

    // empty slots included: the client drops what it still shows
    void sendAllTo(ServerNetworkHandler &owner, const ServerPlayer &player, const Actor &actor) const;

    void broadcast(ServerNetworkHandler &owner, const Actor &actor) const;

    void dropOnDeath(ServerNetworkHandler &owner, Level &level, const MobActor &mob, bool killedByPlayer,
                     int32_t lootingLevel);

    void dropAll(ServerNetworkHandler &owner, Level &level, Vector3f position);

    void dropInventory(ServerNetworkHandler &owner, Level &level, Vector3f position);

    bool addInventoryItem(const ItemStack &item, int capacity);

    bool dropSlot(ServerNetworkHandler &owner, Level &level, const Vector3f &position, const std::string &slotName);

    // the body slot included
    float absorbDamage(float amount, const ActorDamageSource &source) const;

    // a quarter of the hit, at least one point, off every worn armor piece
    // static: item events can move the mob to another world, which moves its equipment
    static void hurtArmor(ServerNetworkHandler &owner, MobActor &mob, float amount, const ActorDamageSource &source);

    // minecraft:damage_absorption over the armor and body slots: true when a worn item took the whole hit
    static bool absorbHit(ServerNetworkHandler &owner, MobActor &mob, float amount, const ActorDamageSource &source);

    // the durability one item of a slot gets back; false when the slot holds nothing damaged
    bool repairSlot(int slot, int32_t amount);

    void saveNbt(Tag &data) const;

    void loadNbt(const Tag &data, const PacketCodecContext &context);

private:
    bool _isEmpty() const;

    int _slotFor(const ItemStack &item) const;

    static float _dropChance(const MobActor &mob, int slot);

    static bool _wearsOnHit(const ItemStack &item);

    static void _damageForDrop(ItemStack &item);

    std::optional<float> mDropChanceOverride;
    std::array<ItemStack, SLOT_COUNT> mSlots;
    std::vector<ItemStack> mInventory;
};
