#include "World/Actor/AI/Goal/TargetWhenPushedGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Component/PushedByComponent.h"
#include "World/Actor/Mob/MobActor.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <random>
#include <utility>

namespace {
    std::mt19937 &pushRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

TargetWhenPushedGoal::TargetWhenPushedGoal(float percentChance, std::vector<CompiledEntityFilter> filters)
        : Goal(Category::Target), mPercentChance(percentChance), mFilters(std::move(filters)) {}

bool TargetWhenPushedGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const entt::handle entity = mob.getLevelEntity();
    const auto *pushed = entity ? entity.try_get<PushedByComponent>() : nullptr;
    const Actor *pusher = pushed == nullptr ? nullptr : owner.getEntity(pushed->mPusherId);
    if (pusher == nullptr || !mob.canTarget(*pusher))
        return false;

    for (const CompiledEntityFilter &filters: mFilters) {
        if (filters != nullptr && !EntityFilter::test(*filters, owner, mob, pusher))
            return false;
    }
    if (std::uniform_real_distribution<float>(0.0f, 100.0f)(pushRandom()) < mPercentChance)
        mob.setTarget(owner, pusher->getRuntimeId());
    return false;
}
