#pragma once

#include "World/Actor/Mob/MobEquipment.h"

#include <array>
#include <memory>
#include <optional>
#include <string>

struct OnEquipmentChangedComponent {
    using SlotItems = std::array<std::optional<std::string>, MobEquipment::SLOT_COUNT>;

    std::shared_ptr<SlotItems> mItems;
};
