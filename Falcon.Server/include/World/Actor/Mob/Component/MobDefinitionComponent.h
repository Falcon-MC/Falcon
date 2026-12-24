#pragma once

#include "World/Actor/Definition/DefinitionState.h"
#include "World/Actor/Mob/Component/MobAmbientSounds.h"

#include <memory>
#include <string>
#include <unordered_map>

struct MobDefinitionState : DefinitionState {
    std::unordered_map<std::string, const json::Value *> mComponents;
    MobAmbientSounds mAmbientSounds;
};

struct MobDefinitionComponent {
    std::shared_ptr<MobDefinitionState> mState;
};
