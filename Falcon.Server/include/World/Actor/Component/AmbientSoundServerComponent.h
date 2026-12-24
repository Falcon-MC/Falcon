#pragma once

#include <cstdint>
#include <string>

namespace json {
    struct Value;
}

// present while minecraft:ambient_sound_interval is active: the client plays the sounds, the server names them
struct AmbientSoundServerComponent {
    const json::Value *mSource = nullptr;
    // the event the viewers play now
    std::string mEvent;
    // since the event was picked
    int32_t mTicks = 0;
};
