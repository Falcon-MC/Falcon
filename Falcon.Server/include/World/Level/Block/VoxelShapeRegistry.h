#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Protocol/Packets/VoxelShapesPacket.h"

#include <string>
#include <vector>

class VoxelShapeRegistry {
public:
    // the Voxel Shapes experiment's level.dat toggle
    static constexpr const char *EXPERIMENT = "voxel_shapes";

    static const VoxelShapesPacket &getPacket();

    // a named shape's boxes in local 0..1 coordinates, empty for one with none; null for a name the game lacks
    static const std::vector<AxisAlignedBB> *findBoxes(const std::string &identifier);
};
