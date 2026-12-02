#pragma once

#include <memory>

class MobEffectManager;

struct ActorEffectsComponent {
    std::shared_ptr<MobEffectManager> mEffects;
};
