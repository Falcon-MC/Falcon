#pragma once

#include <string>

struct ActorDefinitionIdentifierComponent {
    static constexpr bool in_place_delete = true;

    // namespace and name together, as the definition files write it
    std::string mIdentifier;
    // the event the entity starts with; empty fires the default spawned or born event
    std::string mInitEvent;
};
