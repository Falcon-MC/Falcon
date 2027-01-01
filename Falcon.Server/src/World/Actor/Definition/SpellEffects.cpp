#include "World/Actor/Definition/SpellEffects.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/OnScreenTextureAnimationPacket.h"
#include "World/Actor/Actor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace {
    const float TICKS_PER_SECOND = 20.0f;

    float numberIn(const json::Value &addition, const char *key) {
        const json::Value *value = addition.get(key);
        return value == nullptr ? 0.0f : (float) value->number(0.0);
    }

    bool flagIn(const json::Value &addition, const char *key, bool fallback) {
        const json::Value *value = addition.get(key);
        return value == nullptr ? fallback : value->boolean(fallback);
    }

    void removeNamed(Actor &actor, const json::Value &name) {
        MobEffectId effect;
        if (parseDefinitionMobEffect(name.string(), effect))
            actor.removeEffect(effect);
    }
}

void SpellEffects::tick(ServerNetworkHandler &owner, Actor &actor, DefinitionState &state, const json::Value *active) {
    if (active == state.mSpellEffects)
        return;

    state.mSpellEffects = active;
    if (active != nullptr)
        _apply(owner, actor, *active);
}

bool SpellEffects::hasEndless(const json::Value *component) {
    const json::Value *additions = component == nullptr ? nullptr : component->get("add_effects");
    if (additions == nullptr || !additions->isArray())
        return false;
    return std::any_of(additions->mArray.begin(), additions->mArray.end(), [](const auto &addition) {
        const json::Value *duration = addition->get("duration");
        return duration != nullptr && duration->string() == "infinite";
    });
}

void SpellEffects::_apply(ServerNetworkHandler &owner, Actor &actor, const json::Value &component) {
    if (const json::Value *removals = component.get("remove_effects")) {
        if (removals->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: removals->mArray)
                removeNamed(actor, *entry);
        } else {
            removeNamed(actor, *removals);
        }
    }

    const json::Value *additions = component.get("add_effects");
    if (additions == nullptr || !additions->isArray())
        return;

    for (const std::unique_ptr<json::Value> &addition: additions->mArray) {
        const json::Value *name = addition->get("effect");
        MobEffectInstance instance;
        if (name == nullptr || !parseDefinitionMobEffect(name->string(), instance.mId))
            continue;

        const json::Value *duration = addition->get("duration");
        instance.mInfinite = duration != nullptr && duration->string() == "infinite";
        instance.mDuration = instance.mInfinite
                                     ? -1
                                     : (int32_t) std::lround(numberIn(*addition, "duration") * TICKS_PER_SECOND);
        instance.mAmplifier = (int32_t) numberIn(*addition, "amplifier");
        instance.mAmbient = flagIn(*addition, "ambient", false);
        instance.mParticles = flagIn(*addition, "visible", true);
        owner.addEffect(actor, instance);

        if (actor.isPlayer() && flagIn(*addition, "display_on_screen_animation", false)) {
            OnScreenTextureAnimationPacket animation;
            animation.mEffectId = (uint32_t) instance.mId;
            owner.sendPacketTo(static_cast<ServerPlayer &>(actor).getNetworkIdentifier(), animation);
        }
    }
}
