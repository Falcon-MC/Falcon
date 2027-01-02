#include "Falcon/Plugin/PluginServices.h"

#include "Core/Debug/BedrockLog.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServiceText.h"
#include "Falcon/Plugin/PluginTransactions.h"

#include <algorithm>

namespace {
    constexpr int MAX_CALL_DEPTH = 16;
    constexpr uint32_t MAX_ARGUMENTS = 255;

    thread_local int gDepth = 0;

    struct DepthScope {
        DepthScope() {
            ++gDepth;
        }

        ~DepthScope() {
            --gDepth;
        }

        DepthScope(const DepthScope &) = delete;

        DepthScope &operator=(const DepthScope &) = delete;
    };

    // between the provider and the caller: one answer, read as the caller's own code
    struct PendingReply {
        LoadedPlugin *mCaller;
        FalconServiceReply mReply;
        void *mReplyData;
        bool mAnswered = false;

        static void answer(const FalconServiceValue *value, void *userData) {
            auto &pending = *static_cast<PendingReply *>(userData);
            if (pending.mAnswered || value == nullptr || !PluginServiceText::isValid(*value))
                return;
            pending.mAnswered = true;
            if (pending.mReply == nullptr)
                return;
            const PluginApiGuard::CallScope scope(pending.mCaller);
            pending.mReply(value, pending.mReplyData);
        }
    };
}

bool PluginServices::_register(const std::string &name, const Service &service) {
    if (name.empty() || name == PluginTransactions::SERVICE)
        return false;

    const auto existing = mServices.find(name);
    if (existing != mServices.end() && existing->second.mPlugin != service.mPlugin)
        return false;

    mServices[name] = service;
    return true;
}

bool PluginServices::registerService(LoadedPlugin &plugin, const std::string &name, FalconServiceHandler handler,
                                     void *userData) {
    return handler != nullptr && _register(name, Service{&plugin, handler, nullptr, userData});
}

bool PluginServices::registerValues(LoadedPlugin &plugin, const std::string &name, FalconServiceValueHandler handler,
                                    void *userData) {
    return handler != nullptr && _register(name, Service{&plugin, nullptr, handler, userData});
}

void PluginServices::unregisterService(LoadedPlugin &plugin, const std::string &name) {
    const auto it = mServices.find(name);
    if (it != mServices.end() && it->second.mPlugin == &plugin)
        mServices.erase(it);
}

bool PluginServices::hasService(const std::string &name) const {
    if (name == PluginTransactions::SERVICE)
        return true;
    const auto it = mServices.find(name);
    return it != mServices.end() && it->second.mPlugin->mEnabled;
}

const LoadedPlugin *PluginServices::getProvider(const std::string &name) const {
    const auto it = mServices.find(name);
    if (it == mServices.end())
        return nullptr;

    return it->second.mPlugin;
}

std::optional<std::string> PluginServices::call(const std::string &name, const std::string &request) {
    if (name == PluginTransactions::SERVICE) {
        const LoadedPlugin *caller = PluginApiGuard::current();
        if (caller == nullptr || !PluginApiGuard::onMainThread())
            return std::nullopt;
        return PluginTransactions::call(PluginManager::getInstance().getOwner(), caller->mDescription.mName, request);
    }

    const auto it = mServices.find(name);
    if (it == mServices.end() || !it->second.mPlugin->mEnabled || gDepth >= MAX_CALL_DEPTH)
        return std::nullopt;

    // the handler may withdraw its own service
    const Service service = it->second;
    std::string response;
    if (service.mValueHandler != nullptr) {
        if (request.size() > UINT32_MAX)
            return std::nullopt;
        const FalconServiceValue argument{FALCON_SERVICE_VALUE_TEXT, (uint32_t) request.size(), 0, 0, request.data()};
        const auto keep = [](const FalconServiceValue *value, void *userData) {
            *static_cast<std::string *>(userData) = PluginServiceText::ofAnswer(*value).value_or(std::string());
        };
        _run(service, name, &argument, 1, keep, &response);
        return response;
    }

    const DepthScope depth;
    try {
        const PluginApiGuard::CallScope scope(service.mPlugin);
        const char *result = service.mHandler(request.c_str(), service.mUserData);
        if (result != nullptr)
            response = result;
    } catch (...) {
        LOG_ERROR(LogAreaID::Server, "[%s] Service %s threw an exception", service.mPlugin->mDescription.mName.c_str(),
                  name.c_str());
    }
    return response;
}

bool PluginServices::callValues(std::string_view name, const FalconServiceValue *arguments, uint32_t count,
                                FalconServiceReply reply, void *replyData) {
    if (count > MAX_ARGUMENTS || (count != 0 && arguments == nullptr)
        || !std::all_of(arguments, arguments + count, &PluginServiceText::isValid))
        return false;

    const auto it = mServices.find(name);
    if (it != mServices.end() && it->second.mValueHandler != nullptr) {
        if (!it->second.mPlugin->mEnabled || gDepth >= MAX_CALL_DEPTH)
            return false;
        const Service service = it->second;
        return _run(service, name, arguments, count, reply, replyData);
    }

    if (it == mServices.end() && name != PluginTransactions::SERVICE)
        return false;
    const std::optional<std::string> request = PluginServiceText::ofArguments(arguments, count);
    const std::optional<std::string> response = request ? call(std::string(name), *request) : std::nullopt;
    if (!response || response->size() > UINT32_MAX)
        return false;
    if (reply != nullptr) {
        const FalconServiceValue value{FALCON_SERVICE_VALUE_TEXT, (uint32_t) response->size(), 0, 0, response->data()};
        reply(&value, replyData);
    }
    return true;
}

bool PluginServices::_run(const Service &service, std::string_view name, const FalconServiceValue *arguments,
                          uint32_t count, FalconServiceReply reply, void *replyData) {
    PendingReply pending{PluginApiGuard::current(), reply, replyData};
    const DepthScope depth;
    try {
        const PluginApiGuard::CallScope scope(service.mPlugin);
        service.mValueHandler(arguments, count, &PendingReply::answer, &pending, service.mUserData);
    } catch (...) {
        LOG_ERROR(LogAreaID::Server, "[%s] Service %.*s threw an exception",
                  service.mPlugin->mDescription.mName.c_str(), (int) name.size(), name.data());
    }
    return pending.mAnswered;
}

void PluginServices::removePlugin(LoadedPlugin &plugin) {
    for (auto it = mServices.begin(); it != mServices.end();) {
        if (it->second.mPlugin == &plugin) {
            it = mServices.erase(it);
        } else {
            ++it;
        }
    }
}
