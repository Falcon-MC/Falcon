#pragma once

#include "Core/Math/Vector3i.h"

#include <vector>

struct OpenDoorAnnotationComponent {
    // the doors the mob went through on its path, the oldest first: each is swung back once the mob is past it
    std::vector<Vector3i> mDoors;
};
