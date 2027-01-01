#include "World/Level/Block/Systems/BlockOccupants.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Level.h"

namespace {
    const float ITEM_WIDTH = 0.25f;
    const float ITEM_HEIGHT = 0.25f;

    AxisAlignedBB standing(const Vector3f &feet, float width, float height) {
        const float half = width * 0.5f;
        return AxisAlignedBB(feet.x - half, feet.y, feet.z - half, feet.x + half, feet.y + height, feet.z + half);
    }
}

AxisAlignedBB BlockOccupants::boxOf(const Actor &actor) {
    if (actor.isPlayer()) {
        const auto &player = static_cast<const ServerPlayer &>(actor);
        return standing(player.getPosition(), player.getBodyWidth(), player.getPoseHeight());
    }
    if (dynamic_cast<const ItemActor *>(&actor) != nullptr)
        return standing(actor.getPosition(), ITEM_WIDTH, ITEM_HEIGHT);
    return ActorPushSystem::boundingBoxOf(static_cast<const ServerActor &>(actor));
}

void BlockOccupants::forEachActor(ServerNetworkHandler &owner, Level &level,
                                  const std::function<void(Actor &)> &visit) {
    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (player.isSpawned() && !player.isDead() && !player.isSpectator() && player.isIn(level))
            visit(player);
    }
    for (auto &entry: owner.getActorMap()) {
        ServerActor *actor = entry.second.get();
        if (actor != nullptr && !actor->isDead() && actor->isIn(level))
            visit(*actor);
    }
    // by index: what a plate sets off can drop items
    const std::vector<std::unique_ptr<ItemActor>> &items = owner.getItemEntities();
    for (size_t index = 0; index < items.size(); ++index) {
        ItemActor *item = items[index].get();
        if (item != nullptr && !item->isRemoved() && item->isIn(level))
            visit(*item);
    }
}

std::vector<Actor *> BlockOccupants::within(ServerNetworkHandler &owner, Level &level, const AxisAlignedBB &box) {
    std::vector<Actor *> found;
    forEachActor(owner, level, [&](Actor &actor) {
        if (boxOf(actor).intersectsWith(box, 0.0f))
            found.push_back(&actor);
    });
    return found;
}
