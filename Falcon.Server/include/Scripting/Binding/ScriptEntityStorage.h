#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "World/Level/Block/Actor/BlockEntityStorage.h"

#include <cstdint>
#include <functional>
#include <string>

#include <quickjs.h>

class Actor;
class Level;
class ScriptApi;

// what BlockEntityStorageComponent and ItemBlockEntityStorageComponent share, from ScriptBlockBinding: a storage keeps
// saved mobs in one bucket per script module, and the calling module only reaches its own
namespace ScriptEntityStorage {
    // the Error the game throws with the message of a refused operation
    JSValue error(ScriptApi &api, BlockEntityStorage::Result result);

    // a stored id that does not read as a whole number is -1, refused as invalid
    int64_t parseId(const std::string &text);

    // whether the calling module's bucket holds that id
    bool holds(ScriptApi &api, const BlockEntityStorage &storage, int64_t uniqueId);

    // BlockEntityStorageInfo of every entity of the calling module's bucket
    JSValue entities(ScriptApi &api, const BlockEntityStorage &storage);

    int32_t size(ScriptApi &api, const BlockEntityStorage &storage);

    // the storage of the block there, made for a pack block declaring entity_storage; nullptr when it has none
    BlockEntityStorage *blockStorage(Level &level, const Vector3i &position);

    // out of the calling module's bucket and gone: nothing spawns, nothing drops
    JSValue remove(ScriptApi &api, BlockEntityStorage &storage, const std::string &id);

    // the mob's save with its UniqueID and Definition into the calling module's bucket, then the mob leaves the world
    // once the script returns: the stored id, or the error thrown with the mob still in the world
    JSValue store(ScriptApi &api, BlockEntityStorage &storage, Actor &actor);

    // the stored entity leaves the bucket, then spawns at position; a spawn that fails hands the save to putBack
    // and throws. atPosition: placed at position even where its save says otherwise, as a release to a location
    JSValue release(ScriptApi &api, BlockEntityStorage &storage, int64_t uniqueId, Level &level,
                    const Vector3f &position, const std::function<void(Tag)> &putBack, bool atPosition = false);

    // into the destination's bucket of the same module without passing through the world; destination is another
    // storage
    JSValue transfer(ScriptApi &api, BlockEntityStorage &storage, int64_t uniqueId, BlockEntityStorage &destination);
}
