#pragma once

#include <falcon/falcon_api.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

struct LoadedPlugin;

class PluginServices {
public:
    bool registerService(LoadedPlugin &plugin, const std::string &name, FalconServiceHandler handler, void *userData);

    bool registerValues(LoadedPlugin &plugin, const std::string &name, FalconServiceValueHandler handler,
                        void *userData);

    void unregisterService(LoadedPlugin &plugin, const std::string &name);

    bool hasService(const std::string &name) const;

    const LoadedPlugin *getProvider(const std::string &name) const;

    std::optional<std::string> call(const std::string &name, const std::string &request);

    // false without an answer; a null reply ignores it
    bool callValues(std::string_view name, const FalconServiceValue *arguments, uint32_t count,
                    FalconServiceReply reply, void *replyData);

    void removePlugin(LoadedPlugin &plugin);

private:
    // one of the two handlers
    struct Service {
        LoadedPlugin *mPlugin;
        FalconServiceHandler mHandler;
        FalconServiceValueHandler mValueHandler;
        void *mUserData;
    };

    struct NameHash {
        using is_transparent = void;

        size_t operator()(std::string_view name) const {
            return std::hash<std::string_view>{}(name);
        }
    };

    bool _register(const std::string &name, const Service &service);

    static bool _run(const Service &service, std::string_view name, const FalconServiceValue *arguments, uint32_t count,
                     FalconServiceReply reply, void *replyData);

    std::unordered_map<std::string, Service, NameHash, std::equal_to<>> mServices;
};
