#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Falcon/Plugin/PluginTransactions.h"

#include "Core/Json/Json.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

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

    int registerServiceValues(FalconPlugin *handle, const char *name, FalconServiceValueHandler handler,
                              void *userData) {
        LoadedPlugin *source = plugin(handle);
        if (source == nullptr || name == nullptr)
            return 0;

        return PluginManager::getInstance().getServices().registerValues(*source, name, handler, userData) ? 1 : 0;
    }

    int callServiceValues(const char *name, const FalconServiceValue *arguments, uint32_t count,
                          FalconServiceReply reply, void *replyData) {
        return name != nullptr && PluginManager::getInstance().getServices().callValues(name, arguments, count, reply,
                                                                                       replyData) ? 1 : 0;
    }

    uint64_t subscribeCustomEventWithName(FalconPlugin *handle, std::string_view name, FalconEventPriority priority,
                                          int ignoreCancelled, FalconEventHandler handler, void *userData) {
        LoadedPlugin *source = plugin(handle);
        if (source == nullptr)
            return 0;

        return PluginManager::getInstance().subscribeCustom(*source, std::string(name), priority, ignoreCancelled != 0,
                                                            handler, userData);
    }

    uint64_t subscribeCustomEvent(FalconPlugin *handle, const char *name, FalconEventPriority priority,
                                  int ignoreCancelled, FalconEventHandler handler, void *userData) {
        return name == nullptr ? 0 : subscribeCustomEventWithName(handle, name, priority, ignoreCancelled, handler,
                                                                  userData);
    }

    std::optional<PluginServerApi::CustomEventResult> dispatchCustomEvent(FalconPlugin *handle, std::string_view name,
                                                                         std::string_view data, bool cancellable) {
        LoadedPlugin *source = plugin(handle);
        if (source == nullptr)
            return std::nullopt;

        PluginEvent customEvent;
        customEvent.mType = FALCON_EVENT_CUSTOM;
        customEvent.mCancellable = cancellable;
        customEvent.mCause = source->mDescription.mName;
        customEvent.mCustomName = name;
        customEvent.mCustomData = data;
        PluginManager::getInstance().dispatch(customEvent);

        return PluginServerApi::CustomEventResult{std::move(customEvent.mCustomData), customEvent.mCancelled};
    }

    const char *fireCustomEvent(FalconPlugin *handle, const char *name, const char *data, int cancellable,
                                int *cancelled) {
        if (cancelled != nullptr)
            *cancelled = 0;
        if (name == nullptr)
            return nullptr;

        auto result = dispatchCustomEvent(handle, name, data == nullptr ? "" : data, cancellable != 0);
        if (!result)
            return nullptr;
        if (cancelled != nullptr)
            *cancelled = result->mCancelled ? 1 : 0;
        return hold(std::move(result->mData));
    }

    const char *eventName(FalconEvent *target) {
        return hold(event(target)->mCustomName);
    }

    const char *eventData(FalconEvent *target) {
        return hold(event(target)->mCustomData);
    }

    void assignEventData(FalconEvent *target, std::string_view data) {
        PluginEvent *source = event(target);
        if (source->mMonitor || source->mDataReadOnly)
            return;

        if (source->mType == FALCON_EVENT_PLAYER_CHANGE_SKIN) {
            // readers always see [current, proposed], including after a replacement
            const auto pair = json::parse(source->mCustomData);
            const auto proposed = json::parse(std::string(data));
            if (pair && pair->isArray() && pair->mArray.size() == 2 && proposed && proposed->isArray()) {
                const auto &skin = proposed->mArray.size() == 2 ? *proposed->mArray[1] : *proposed;
                source->mCustomData = "[" + json::stringify(*pair->mArray[0]) + "," + json::stringify(skin) + "]";
                return;
            }
        }
        source->mCustomData = data;
        if (source->mType == FALCON_EVENT_ENTITY_PRE_EXPLODE) {
            const auto options = json::parse(source->mCustomData);
            if (!options || !options->isObject())
                return;
            if (const auto *blocks = options->get("breakBlocks"))
                source->mState = blocks->boolean(source->mState);
            if (const auto *fire = options->get("fireChance")) {
                const double chance = fire->number(source->mPreviousAmount);
                if (std::isfinite(chance))
                    source->mPreviousAmount = std::clamp(chance, 0.0, 1.0);
            }
        }
    }

    void eventSetData(FalconEvent *target, const char *data) {
        assignEventData(target, data == nullptr ? "" : data);
    }
}

uint64_t PluginServerApi::subscribeCustomEventText(FalconPlugin *plugin, std::string_view name,
                                                  FalconEventPriority priority, int ignoreCancelled,
                                                  FalconEventHandler handler, void *userData) {
    static const auto subscribe = FALCON_API_GUARD(subscribeCustomEventWithName);
    return subscribe(plugin, name, priority, ignoreCancelled, handler, userData);
}

std::optional<PluginServerApi::CustomEventResult> PluginServerApi::fireCustomEventText(
        FalconPlugin *plugin, std::string_view name, std::string_view data, bool cancellable) {
    static const auto dispatch = FALCON_API_GUARD(dispatchCustomEvent);
    return dispatch(plugin, name, data, cancellable);
}

void PluginServerApi::setEventDataText(FalconEvent *event, std::string_view data) {
    static const auto setData = FALCON_API_GUARD(assignEventData);
    setData(event, data);
}

void PluginServerApi::fillServices(FalconServerApi &api) {
    api.registerService = FALCON_API_GUARD(registerService);
    api.unregisterService = FALCON_API_GUARD(unregisterService);
    api.hasService = FALCON_API_GUARD(hasService);
    api.serviceProvider = FALCON_API_GUARD(serviceProvider);
    api.callService = FALCON_API_GUARD(callService);
    api.registerServiceValues = FALCON_API_GUARD(registerServiceValues);
    api.callServiceValues = FALCON_API_GUARD(callServiceValues);
    api.subscribeCustomEvent = FALCON_API_GUARD(subscribeCustomEvent);
    api.fireCustomEvent = FALCON_API_GUARD(fireCustomEvent);
    api.eventName = FALCON_API_GUARD(eventName);
    api.eventData = FALCON_API_GUARD(eventData);
    api.eventSetData = FALCON_API_GUARD(eventSetData);
}
