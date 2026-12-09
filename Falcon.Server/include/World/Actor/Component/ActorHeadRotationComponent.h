#pragma once

struct ActorHeadRotationComponent {
    static constexpr bool in_place_delete = true;

    // the head yaw, in degrees
    float mHeadRot = 0.0f;
};
