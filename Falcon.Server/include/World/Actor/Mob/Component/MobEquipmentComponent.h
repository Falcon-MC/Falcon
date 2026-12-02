#pragma once

#include <memory>

class MobEquipment;

struct MobEquipmentComponent {
    std::shared_ptr<MobEquipment> mEquipment;
};
