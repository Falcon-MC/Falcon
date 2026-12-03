#pragma once

#include "World/Actor/Mob/MobEquipment.h"

#include <array>
#include <memory>
#include <optional>
#include <string>

class MobActor;
class ServerNetworkHandler;

struct MobEquipmentChangedComponent {
    using SlotItems = std::array<std::optional<std::string>, MobEquipment::SLOT_COUNT>;

    std::shared_ptr<SlotItems> mItems;
};

class MobEquipmentChanged {
public:
    static void tick(ServerNetworkHandler &owner, MobActor &mob);
};
