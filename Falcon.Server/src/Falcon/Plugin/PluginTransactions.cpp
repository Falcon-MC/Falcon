#include "Falcon/Plugin/PluginTransactions.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Level.h"
#include "World/Level/Storage/SaveJournal.h"

#include <exception>
#include <optional>
#include <utility>

namespace {
    bool validKey(const json::Value *key) {
        return key != nullptr && key->isString() && !key->mString.empty() && key->mString.size() <= 256;
    }

    bool readValue(const json::Value *value, std::optional<std::string> &result) {
        if (value == nullptr)
            return false;
        if (value->mType == json::Value::Type::Null)
            return true;
        if (!value->isString())
            return false;
        result = value->mString;
        return true;
    }
}

std::string PluginTransactions::call(ServerNetworkHandler &owner, const std::string &plugin,
                                     const std::string &request) {
    constexpr const char *invalid = R"({"status":"invalid"})";
    if (plugin.empty() || request.size() > 1024 * 1024)
        return invalid;
    if (!owner.getLevel().isStorageOpen())
        return R"({"status":"unavailable"})";

    const auto root = json::parse(request);
    if (!root || !root->isObject())
        return invalid;
    const auto *operation = root->get("op");
    if (operation == nullptr || !operation->isString())
        return invalid;

    const std::string prefix = std::to_string(plugin.size()) + ":" + plugin;
    SaveJournal &journal = owner.getSaveJournal();
    try {
        if (operation->mString == "get") {
            const auto *key = root->get("key");
            if (!validKey(key))
                return invalid;
            const auto value = journal.read(prefix + key->mString);
            return R"({"status":"ok","value":)" + (value ? json::quote(*value) : std::string("null")) + "}";
        }

        const auto *changes = root->get("changes");
        if (operation->mString != "commit" || changes == nullptr || !changes->isArray() || changes->mArray.empty()
            || changes->mArray.size() > 256)
            return invalid;

        SaveTransaction transaction;
        for (const auto &change: changes->mArray) {
            const auto *key = change->get("key");
            std::optional<std::string> expected;
            std::optional<std::string> value;
            if (!validKey(key) || !readValue(change->get("expected"), expected)
                || !readValue(change->get("value"), value))
                return invalid;
            const std::string name = prefix + key->mString;
            if (!transaction.mPluginChanges.emplace(name, std::move(value)).second)
                return invalid;
            if (journal.read(name) != expected)
                return R"({"status":"conflict"})";
        }
        owner.saveCheckpoint(std::move(transaction), true);
        return R"({"status":"ok"})";
    } catch (const std::exception &error) {
        LOG_ERROR(LogAreaID::Server, "[%s] Transaction failure: %s", plugin.c_str(), error.what());
        // the journal may already be durable: callers must reconcile before retrying
        return R"({"status":"unknown"})";
    }
}
