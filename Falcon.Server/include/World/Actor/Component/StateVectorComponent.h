#pragma once

#include "Core/Math/Vector3f.h"

#include <memory>

namespace ActorComponents {
    struct StateVectorComponent {
        struct State {
            Vector3f mPosition;
            Vector3f mMotion;
        };

        // facade references can outlive a registry transfer
        std::shared_ptr<State> mState;
    };
}
