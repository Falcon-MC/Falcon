#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Falcon/Plugin/PluginTransactions.h"

#include <optional>
#include <string>
#include <string_view>

using namespace PluginApiHelpers;

namespace {
    int registerService(FalconPlugin *handle, const char *name, FalconServiceHandler handler, void *userData) {
        LoadedPlugin *source = plugin(handle);
        if (source == nullptr || name == nullptr)
            return 0;

        return PluginManager::getInstance().getServices().registerService(*source, name, handler, userData) ? 1 : 0;
    }

    void unregisterService(FalconPlugin *handle, const char *name) {
        LoadedPlugin *source = plugin(handle);
        if (source == nullptr || name == nullptr)
            return;

        PluginManager::getInstance().getServices().unregisterService(*source, name);
    }

    int hasService(const char *name) {
        if (name == nullptr)
            return 0;

        return PluginManager::getInstance().getServices().hasService(name) ? 1 : 0;
    }

    const char *serviceProvider(const char *name) {
        if (name == nullptr)
            return nullptr;

        if (std::string_view(name) == PluginTransactions::SERVICE)
            return "Falcon";

        const LoadedPlugin *provider = PluginManager::getInstance().getServices().getProvider(name);
        if (provider == nullptr)
            return nullptr;

        return hold(provider->mDescription.mName);
    }

    const char *callService(const char *name, const char *request, int *found) {
        if (found != nullptr)
            *found = 0;
        if (name == nullptr)
            return nullptr;

        const std::optional<std::string> response = PluginManager::getInstance().getServices().call(
                name, request == nullptr ? "" : request);
        if (!response.has_value())
            return nullptr;

        if (found != nullptr)
            *found = 1;
        return hold(*response);
    }

    uint64_t subscribeCustomEvent(FalconPlugin *handle, const char *name, FalconEventPriority priority,
                                  int ignoreCancelled, FalconEventHandler handler, void *userData) {
        LoadedPlugin *source = plugin(handle);
        if (source == nullptr || name == nullptr)
            return 0;

        return PluginManager::getInstance().subscribeCustom(*source, name, priority, ignoreCancelled != 0, handler,
                                                            userData);
    }

    const char *fireCustomEvent(FalconPlugin *handle, const char *name, const char *data, int cancellable,
                                int *cancelled) {
        if (cancelled != nullptr)
            *cancelled = 0;

        LoadedPlugin *source = plugin(handle);
        if (source == nullptr || name == nullptr)
            return nullptr;

        PluginEvent customEvent;
        customEvent.mType = FALCON_EVENT_CUSTOM;
        customEvent.mCancellable = cancellable != 0;
        customEvent.mCause = source->mDescription.mName;
        customEvent.mCustomName = name;
        customEvent.mCustomData = data == nullptr ? "" : data;
        PluginManager::getInstance().dispatch(customEvent);

        if (cancelled != nullptr)
            *cancelled = customEvent.mCancelled ? 1 : 0;
        return hold(customEvent.mCustomData);
    }

    const char *eventName(FalconEvent *target) {
        return hold(event(target)->mCustomName);
    }

    const char *eventData(FalconEvent *target) {
        return hold(event(target)->mCustomData);
    }

    void eventSetData(FalconEvent *target, const char *data) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mDataReadOnly)
            return;

        source->mCustomData = data == nullptr ? "" : data;
    }
}

void PluginServerApi::fillServices(FalconServerApi &api) {
    api.registerService = FALCON_API_GUARD(registerService);
    api.unregisterService = FALCON_API_GUARD(unregisterService);
    api.hasService = FALCON_API_GUARD(hasService);
    api.serviceProvider = FALCON_API_GUARD(serviceProvider);
    api.callService = FALCON_API_GUARD(callService);
    api.subscribeCustomEvent = FALCON_API_GUARD(subscribeCustomEvent);
    api.fireCustomEvent = FALCON_API_GUARD(fireCustomEvent);
    api.eventName = FALCON_API_GUARD(eventName);
    api.eventData = FALCON_API_GUARD(eventData);
    api.eventSetData = FALCON_API_GUARD(eventSetData);
}
