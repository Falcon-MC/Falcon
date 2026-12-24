#pragma once

#include "World/Actor/Definition/DefinitionState.h"

#include <memory>
#include <string>
#include <unordered_map>

struct MobDefinitionState : DefinitionState {
    std::unordered_map<std::string, const json::Value *> mComponents;
};

struct MobDefinitionComponent {
    std::shared_ptr<MobDefinitionState> mState;
};
