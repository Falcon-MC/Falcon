#pragma once

#include <falcon/falcon_api.h>

#include <string>

// the text of a plugin's configuration files as the json of falcon_api.h, and back; no game state, any thread
namespace PluginConfigText {
    // {"value":...,"lines":[...]} or {"error":...,"line":...}
    std::string read(FalconConfigFormat format, const std::string &text);

    // {"text":...} or {"error":...,"path":...}
    std::string write(FalconConfigFormat format, const std::string &json);
}
