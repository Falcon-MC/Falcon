#include "World/Item/MobBucket.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Level.h"

#include <string>

namespace {
    struct Catch {
        const char *mMob;
        const char *mItem;
    };

    const Catch CATCHES[] = {{"minecraft:cod", "minecraft:cod_bucket"},
                             {"minecraft:salmon", "minecraft:salmon_bucket"},
                             {"minecraft:tropicalfish", "minecraft:tropical_fish_bucket"},
                             {"minecraft:pufferfish", "minecraft:pufferfish_bucket"},
                             {"minecraft:axolotl", "minecraft:axolotl_bucket"},
                             {"minecraft:tadpole", "minecraft:tadpole_bucket"}};

    // of the place it was caught at: the mob comes out of the bucket somewhere else, as a new actor
    const char *const PLACE_TAGS[] = {"UniqueID", "Pos", "Motion", "Rotation", "LinksTag", "LeasherID"};
    const char *const TAG_DEFINITIONS = "definitions";

    const Catch *catchOf(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return nullptr;
        for (const Catch &entry: CATCHES) {
            if (item.mDefinition->getIdentifier() == entry.mItem)
                return &entry;
        }
        return nullptr;
    }
}

const char *MobBucket::itemFor(std::string_view mobType) {
    for (const Catch &entry: CATCHES) {
        if (mobType == entry.mMob)
            return entry.mItem;
    }
    return nullptr;
}

bool MobBucket::holdsMob(const ItemStack &item) {
    return catchOf(item) != nullptr;
}

ItemStack MobBucket::fill(ServerNetworkHandler &owner, const MobActor &mob) {
    const char *item = itemFor(mob.getTypeId());
    if (item == nullptr)
        return ItemStack::air();

    ItemStack bucket = owner.createItemStack(item, 1);
    if (bucket.isAir())
        return bucket;
    bucket.mTag = mob.saveNbt();
    for (const char *tag: PLACE_TAGS)
        bucket.mTag.remove(tag);
    return bucket;
}

void MobBucket::release(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const ItemStack &bucket) {
    const Catch *entry = catchOf(bucket);
    if (entry == nullptr)
        return;

    const Vector3f place((float) position.x + 0.5f, (float) position.y, (float) position.z + 0.5f);
    owner.spawnActor(level, entry->mMob, place, [&bucket](ServerActor &actor) {
        // a bucket from the creative menu holds no data: the mob spawns as a new one
        if (bucket.mTag.isCompound() && bucket.mTag.contains(TAG_DEFINITIONS))
            actor.loadNbt(bucket.mTag);
        actor.setPersistent(true);
    });
}
