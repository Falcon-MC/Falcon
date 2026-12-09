#pragma once

struct MobBodyRotationComponent {
    static constexpr bool in_place_delete = true;

    // the body yaw, in degrees
    float mBodyRot = 0.0f;
};
