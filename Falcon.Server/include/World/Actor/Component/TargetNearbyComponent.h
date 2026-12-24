#pragma once

// what minecraft:target_nearby_sensor measured on its previous tick, present while the mob has a target
struct TargetNearbyComponent {
    bool mInsideRange = false;
    bool mOutsideRange = false;
    bool mSeen = false;
};
