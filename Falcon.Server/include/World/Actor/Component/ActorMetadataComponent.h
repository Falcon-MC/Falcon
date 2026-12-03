#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Actor/ActorFlags.h"

#include <memory>

struct ActorMetadataComponent {
    struct State {
        Vector3f mRotation;
        ActorFlags mFlags;
    };

    std::shared_ptr<State> mState;
};
