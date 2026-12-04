#pragma once

#include <cstdint>
#include <memory>

class MobEquipment;

struct MobEquipmentComponent {
    std::shared_ptr<MobEquipment> mEquipment;
    int32_t mLoadedStrength = -1;
};
