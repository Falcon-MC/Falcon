#include "PluginApiCoverage.h"

#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginServerApi.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

namespace {
    std::string gOnly;

    bool counts() {
        const LoadedPlugin *caller = PluginApiGuard::current();
        return gOnly.empty() || (caller != nullptr && caller->mDescription.mName == gOnly);
    }

    std::map<std::string, uint64_t> gCalls;
    std::set<std::pair<FalconEventType, std::string>> gEventCalls;

    template <auto Member>
    struct Counted;

    template <typename R, typename... Args, R (*FalconServerApi::*Member)(Args...)>
    struct Counted<Member> {
        static inline const char *sName = "";

        static R call(Args... args) {
            const FalconServerApi &real = PluginServerApi::get();
            // the work of runAsync calls log from its own thread: the count is the main thread's
            if (real.onlinePlayerCount != nullptr && PluginApiGuard::onMainThread() && counts()) {
                ++gCalls[sName];
                noteEvent(real, args...);
            }
            return (real.*Member)(args...);
        }

        template <typename First, typename... Rest>
        static void noteEvent(const FalconServerApi &real, First first, Rest...) {
            if constexpr (std::is_same_v<First, FalconEvent *>)
                gEventCalls.emplace(real.eventType(first), sName);
        }

        static void noteEvent(const FalconServerApi &) {}
    };

    std::string withoutComments(const std::string &source) {
        std::string result;
        for (size_t index = 0; index < source.size();) {
            if (source.compare(index, 2, "/*") == 0)
                index = source.find("*/", index) + 2;
            else if (source.compare(index, 2, "//") == 0)
                index = source.find('\n', index);
            else
                result += source[index++];
        }
        return result;
    }

    struct EventClass {
        std::string mBase;
        std::string mType;
        std::set<std::string> mFunctions;
    };

    // what each event class of the C++ headers offers, by the event* functions its methods call
    std::map<std::string, EventClass> eventClasses(const std::string &headers) {
        std::map<std::string, EventClass> classes;
        for (const auto &entry: std::filesystem::directory_iterator(headers)) {
            if (entry.path().extension() != ".hpp")
                continue;
            std::ifstream file(entry.path());
            const std::string source = withoutComments(
                    {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()});
            size_t at = 0;
            while ((at = source.find("    class ", at)) != std::string::npos) {
                const size_t open = source.find('{', at);
                const size_t end = source.find("\n    };", at);
                const std::string head = source.substr(at + 10, open - at - 10);
                at += 10;
                const std::string name = head.substr(0, head.find_first_of(" :;"));
                if (open == std::string::npos || end == std::string::npos || open > end
                    || name.find("Event") == std::string::npos)
                    continue;
                const std::string body = source.substr(open, end - open);
                EventClass found;
                const size_t base = head.find("public ");
                if (base != std::string::npos)
                    found.mBase = head.substr(base + 7, head.find_first_of(" \n{", base + 7) - base - 7);
                std::smatch match;
                if (std::regex_search(body, match, std::regex("TYPE\\s*=\\s*FALCON_EVENT_(\\w+)")))
                    found.mType = match[1];
                const std::regex call("api\\(\\)\\s*\\.\\s*(event\\w+)\\s*\\(");
                for (std::sregex_iterator it(body.begin(), body.end(), call), last; it != last; ++it)
                    found.mFunctions.insert((*it)[1]);
                classes[name] = std::move(found);
            }
        }
        return classes;
    }
}

const FalconServerApi &PluginApiCoverage::table() {
    static const FalconServerApi counted = [] {
        FalconServerApi api = PluginServerApi::get();
#define PLUGIN_API_FUNCTION(name)                                                                                      \
    Counted<&FalconServerApi::name>::sName = #name;                                                                    \
    api.name = &Counted<&FalconServerApi::name>::call;
#define PLUGIN_API_EVENT(name)
#include "PluginApiInventory.inc"
#undef PLUGIN_API_FUNCTION
#undef PLUGIN_API_EVENT
        return api;
    }();
    return counted;
}

void PluginApiCoverage::countOnly(const std::string &plugin) {
    gOnly = plugin;
}

int PluginApiCoverage::report(const std::string &headers, const std::vector<Exception> &exceptions) {
    std::vector<std::string> functions;
    std::map<std::string, FalconEventType> events;
#define PLUGIN_API_FUNCTION(name) functions.emplace_back(#name);
#define PLUGIN_API_EVENT(name) events.emplace(#name, FALCON_EVENT_##name);
#include "PluginApiInventory.inc"
#undef PLUGIN_API_FUNCTION
#undef PLUGIN_API_EVENT

    std::vector<std::string> missing;
    size_t coveredFunctions = 0;
    for (const std::string &name: functions) {
        if (gCalls.count(name) != 0)
            ++coveredFunctions;
        else
            missing.push_back(name);
    }

    const std::map<std::string, EventClass> classes = eventClasses(headers);
    std::map<std::string, std::set<std::string>> offered;
    for (const auto &[name, found]: classes) {
        if (found.mType.empty())
            continue;
        std::set<std::string> &list = offered[found.mType];
        for (const EventClass *current = &found; current != nullptr;) {
            list.insert(current->mFunctions.begin(), current->mFunctions.end());
            const auto base = classes.find(current->mBase);
            // the functions of Event itself hold for every type
            current = base == classes.end() || current->mBase == "Event" ? nullptr : &base->second;
        }
    }

    size_t coveredEvents = 0;
    size_t fields = 0;
    size_t coveredFields = 0;
    for (const auto &[name, type]: events) {
        const auto heard = [type = type](const std::string &function) {
            return gEventCalls.count({type, function}) != 0;
        };
        if (heard("eventType"))
            ++coveredEvents;
        else
            missing.push_back(name);
        const auto known = offered.find(name);
        if (known == offered.end()) {
            missing.push_back(name + " (no class in the C++ headers)");
            continue;
        }
        for (const std::string &function: known->second) {
            ++fields;
            if (heard(function))
                ++coveredFields;
            else
                missing.push_back(name + "." + function);
        }
    }

    int problems = 0;
    std::set<std::string> excused;
    for (const Exception &exception: exceptions) {
        if (std::find(missing.begin(), missing.end(), exception.mName) == missing.end()) {
            std::clog << "no longer an exception, take it off the list: " << exception.mName << '\n';
            ++problems;
        }
        excused.insert(exception.mName);
    }
    for (const std::string &name: missing) {
        if (excused.count(name) != 0)
            continue;
        std::clog << "no test covers " << name << '\n';
        ++problems;
    }
    std::cout << "plugin api coverage: " << coveredFunctions << "/" << functions.size() << " functions, "
              << coveredEvents << "/" << events.size() << " events, " << coveredFields << "/" << fields
              << " event values, " << exceptions.size() << " exceptions\n";
    return problems;
}
