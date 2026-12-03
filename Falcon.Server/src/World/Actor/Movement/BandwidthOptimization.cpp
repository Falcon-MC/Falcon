#include "World/Actor/Movement/BandwidthOptimization.h"

#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"

#include <algorithm>

namespace {
    // the game keeps three quarters of max_dropped_ticks as the widest gap
    const float GAP_SCALE = 0.75f;
}

bool BandwidthOptimization::valuesOf(ServerNetworkHandler &owner, const ServerActor &actor, Values &values) {
    using Settings = EntityDefinitions::BandwidthSettings;
    const Settings *settings;
    if (const auto *mob = dynamic_cast<const MobActor *>(&actor)) {
        settings = mob->_fields<Settings>(EntityDefinitions::ComponentId::BandwidthOptimization);
        if (settings == nullptr)
            return false;
    } else {
        const auto *definition = EntityDefinitions::findCompiled(EntityDefinitions::find(actor.getIdentifier()));
        if (definition == nullptr || !definition->mBaseBandwidthIndex)
            return false;
        settings = &std::get<Settings>(definition->mBase[*definition->mBaseBandwidthIndex].mFields);
    }

    // The first entry whose filters hold for the actor replaces the defaults.
    for (const auto &rule: settings->mRules) {
        if (rule.mFilter == nullptr || EntityFilter::test(*rule.mFilter, owner, actor)) {
            values = rule.mValues;
            return true;
        }
    }
    values = settings->mDefaults;
    return true;
}

int64_t BandwidthOptimization::allowedGap(const Values &values, float distance) {
    const float maxDistance = std::max(0.0f, values.mMaxOptimizedDistance);
    // the game divides 0 by 0 here: a viewer standing on a zero-distance actor gets no gap
    if (maxDistance <= 0.0f && distance <= 0.0f)
        return 0;
    const float ratio = maxDistance >= distance ? distance / maxDistance : 1.0f;
    return (int64_t) ((float) values.mMaxDroppedTicks * GAP_SCALE * ratio);
}
