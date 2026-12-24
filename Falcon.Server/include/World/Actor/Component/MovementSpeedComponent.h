#pragma once

struct MovementSpeedComponent {
    static constexpr bool in_place_delete = true;

    // the speed a mob's control asked for, read by its travel
    float mSpeed = 0.0f;
};
