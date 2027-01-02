#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginConfigText.h"
#include "Falcon/Plugin/PluginServerApi.h"

using namespace PluginApiHelpers;

namespace {
    const char *configRead(FalconConfigFormat format, const char *text) {
        return hold(PluginConfigText::read(format, text == nullptr ? "" : text));
    }

    const char *configWrite(FalconConfigFormat format, const char *json) {
        return hold(PluginConfigText::write(format, json == nullptr ? "" : json));
    }
}

void PluginServerApi::fillConfig(FalconServerApi &api) {
    api.configRead = FALCON_API_ANY_THREAD(configRead);
    api.configWrite = FALCON_API_ANY_THREAD(configWrite);
}
