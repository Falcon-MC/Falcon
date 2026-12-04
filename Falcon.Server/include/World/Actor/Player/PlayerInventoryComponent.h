#pragma once

#include <memory>

class PlayerInventory;

struct PlayerInventoryComponent {
    std::shared_ptr<PlayerInventory> mInventory;
};
