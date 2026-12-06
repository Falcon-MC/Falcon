#pragma once

#include <memory>

class ActorAttributes;

struct ActorAttributesComponent {
    std::shared_ptr<ActorAttributes> mAttributes;
};
