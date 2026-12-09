#pragma once

#include "World/Actor/ActorFlags.h"

#include <memory>

struct ActorMetadataComponent {
    struct State {
        ActorFlags mFlags;
    };

    std::shared_ptr<State> mState;
};
