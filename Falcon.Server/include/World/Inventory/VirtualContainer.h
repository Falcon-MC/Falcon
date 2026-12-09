#pragma once

#include "World/Level/Block/Inventory/SimpleContainerInventory.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

// why the game refuses to show a virtual container, in the order it checks
enum class VirtualContainerOpenResult : uint8_t {
    Opened,
    PlayerNotReady,
    PlayerDead,
    PlayerSleeping,
    PlayerSpectating,
    PreviousScreenClosing,
    ContainerScreenOpen,
};

enum class VirtualContainerCloseReason : uint8_t {
    PlayerClosed,
    PlayerDied,
    PlayerLeft,
    PlayerSpectating,
    ServerClosed,
    UserBusy,
};

// a script's container that only lives in memory: each player sees it through a chest style screen of their own
class VirtualContainer final : public SimpleContainerInventory {
public:
    static constexpr int MIN_SIZE = 1;
    static constexpr int MAX_SIZE = 54;
    // in bytes; a localization key counts, not the text it names
    static constexpr size_t MAX_TITLE_LENGTH = 256;

    // owner: the scripts that made it, the only ones its events reach
    VirtualContainer(int size, std::string title, const void *owner)
        : SimpleContainerInventory(size), mTitle(std::move(title)), mOwner(owner) {}

    const std::string &getTitle() const {
        return mTitle;
    }

    const void *getOwner() const {
        return mOwner;
    }

    // its scripts unloaded: its screens close without events
    void clearOwner() {
        mOwner = nullptr;
    }

private:
    std::string mTitle;
    const void *mOwner;
};
