#include "Falcon/Plugin/PluginApiGuard.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Threading/LiveSet.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Protocol/Types/ItemStack.h"
#include "Server/Commands/CommandOrigin.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
    std::atomic<std::thread::id> gMainThread{};
    thread_local bool gOffMain = false;
    thread_local LoadedPlugin *gCurrent = nullptr;
    thread_local const PluginApiGuard::EventScope *gEventScope = nullptr;

    // never freed, like the actor and level sets: a static may hold an event or a plugin past them
    LiveSet<PluginEvent> &events() {
        static auto *set = new LiveSet<PluginEvent>();
        return *set;
    }

    LiveSet<LoadedPlugin> &plugins() {
        static auto *set = new LiveSet<LoadedPlugin>();
        return *set;
    }

    LiveSet<ItemStack> &ownedItems() {
        static auto *set = new LiveSet<ItemStack>();
        return *set;
    }

    LiveSet<ItemStack> &lentItems() {
        static auto *set = new LiveSet<ItemStack>();
        return *set;
    }

    // items a plugin destroyed off the main thread: deleting them at once would free memory a main-thread
    // caller may still be reading, so release() parks them here and the plugin tick drains the queue
    std::mutex gRetiredItemsMutex;
    std::vector<ItemStack *> gRetiredItems;

    LiveSet<CommandOrigin> &senders() {
        static auto *set = new LiveSet<CommandOrigin>();
        return *set;
    }

    const char *reasonText(PluginApiGuard::Refusal reason) {
        switch (reason) {
            case PluginApiGuard::Refusal::OffMainThread:
                return "called off the main thread";
            case PluginApiGuard::Refusal::NullHandle:
                return "given a null handle";
            case PluginApiGuard::Refusal::StaleHandle:
                return "given a handle to something that no longer exists";
            case PluginApiGuard::Refusal::NotOwner:
                return "given something that belongs to another plugin or to the server";
        }
        return "refused";
    }

    // main thread only: emptied at the start of each plugin tick
    std::deque<std::string> gHeld;
}

namespace PluginApiGuard {
    void markMainThread() {
        gMainThread.store(std::this_thread::get_id(), std::memory_order_relaxed);
    }

    OffMainScope::OffMainScope() : mPrevious(std::exchange(gOffMain, true)) {}

    OffMainScope::~OffMainScope() {
        gOffMain = mPrevious;
    }

    bool onMainThread() {
        if (gOffMain)
            return false;
        const std::thread::id main = gMainThread.load(std::memory_order_relaxed);
        return main == std::thread::id() || main == std::this_thread::get_id();
    }

    bool isLive(FalconPlugin *plugin) {
        const LoadedPlugin *value = PluginApiHelpers::plugin(plugin);
        return LoadedPlugin::exists(value) && !value->mStopped;
    }

    bool isLive(FalconPlayer *player) {
        ServerPlayer *value = PluginApiHelpers::player(player);
        const Actor *actor = value;
        return Actor::exists(actor) && dynamic_cast<const ServerPlayer *>(actor) == value;
    }

    bool isLive(FalconEntity *entity) {
        return Actor::exists(PluginApiHelpers::entity(entity));
    }

    bool isLive(FalconLevel *level) {
        return Level::exists(PluginApiHelpers::level(level));
    }

    bool isLive(FalconEvent *event) {
        return PluginEvent::exists(PluginApiHelpers::event(event));
    }

    bool isLive(FalconItem *item) {
        const ItemStack *value = PluginApiHelpers::item(item);
        if (ownedItems().contains(value) || lentItems().contains(value))
            return true;
        return events().any([value](const PluginEvent &event) { return event.lends(value); });
    }

    bool isLive(FalconCommandSender *sender) {
        return senders().contains(PluginApiHelpers::sender(sender));
    }

    void refuse(const char *function, Refusal reason) {
        static std::mutex mutex;
        static std::unordered_map<std::string, uint64_t> counts;
        const std::string plugin = gCurrent != nullptr ? gCurrent->mDescription.mName : std::string("a plugin");
        uint64_t count;
        {
            std::lock_guard<std::mutex> lock(mutex);
            count = ++counts[plugin + ":" + function + ":" + reasonText(reason)];
        }
        // 1, 10, 100...: a call refused every tick must not flood the log
        uint64_t power = 1;
        while (power < count && power <= UINT64_MAX / 10)
            power *= 10;
        if (power != count)
            return;
        LOG_WARN(LogAreaID::Server, "[%s] %s was %s and did nothing (%llu times)", plugin.c_str(), function,
                 reasonText(reason), (unsigned long long) count);
    }

    LoadedPlugin *current() {
        return gCurrent;
    }

    CallScope::CallScope(LoadedPlugin *plugin) : mPrevious(gCurrent) {
        gCurrent = plugin;
    }

    CallScope::~CallScope() {
        gCurrent = mPrevious;
    }

    EventScope::EventScope(PluginEvent &event, bool monitor)
            : mEvent(event), mPrevious(gEventScope), mMonitor(monitor), mPreviousMonitor(event.mMonitor) {
        gEventScope = this;
        mEvent.mMonitor = monitor;
    }

    EventScope::~EventScope() {
        mEvent.mMonitor = mPreviousMonitor;
        gEventScope = mPrevious;
    }

    ItemStack *writableItem(FalconItem *item) {
        ItemStack *value = PluginApiHelpers::item(item);
        if (value == nullptr || gEventScope == nullptr)
            return value;
        if (gEventScope->mMonitor && !ownedItems().contains(value))
            return nullptr;

        // a nested handler can still hold an alias of a payload already active when the monitor ran
        bool observed = false;
        for (const EventScope *scope = gEventScope; scope != nullptr; scope = scope->mPrevious) {
            observed = observed || scope->mMonitor;
            // Direct setters on borrowed handles must obey the same rules as eventSetResult.
            if (scope->mEvent.mResultReadOnly && scope->mEvent.mResult == value)
                return nullptr;
            if ((scope->mEvent.mType == FALCON_EVENT_CRAFT_ITEM || scope->mEvent.mType == FALCON_EVENT_BLOCK_BREAK_AFTER)
                && scope->mEvent.lends(value))
                return nullptr;
            if (observed && scope->mEvent.lends(value))
                return nullptr;
        }
        return value;
    }

    bool canReplaceDrops(const PluginEvent &event) {
        if (event.mMonitor || (gEventScope != nullptr && gEventScope->mMonitor))
            return false;

        bool observed = false;
        for (const EventScope *scope = gEventScope; scope != nullptr; scope = scope->mPrevious) {
            observed = observed || scope->mMonitor;
            if (!observed)
                continue;
            const PluginEvent &protectedEvent = scope->mEvent;
            if (event.mDrops == protectedEvent.mDrops || event.lendsDrop(protectedEvent.mItem)
                || event.lendsDrop(protectedEvent.mResult))
                return false;
        }
        return true;
    }

    SenderScope::SenderScope(const CommandOrigin &sender) : mSender(sender) {
        senders().add(&mSender);
    }

    SenderScope::~SenderScope() {
        senders().remove(&mSender);
    }

    LentItem::LentItem(const ItemStack &item) : mItem(item) {
        lentItems().add(&mItem);
    }

    LentItem::~LentItem() {
        lentItems().remove(&mItem);
    }

    FalconItem *adopt(ItemStack *item) {
        ownedItems().add(item);
        return PluginApiHelpers::toHandle(item);
    }

    bool release(FalconItem *item) {
        ItemStack *value = PluginApiHelpers::item(item);
        if (!ownedItems().take(value))
            return false;
        std::lock_guard<std::mutex> lock(gRetiredItemsMutex);
        gRetiredItems.push_back(value);
        return true;
    }
}

namespace PluginApiHelpers {
    const char *hold(std::string value) {
        if (PluginApiGuard::onMainThread()) {
            gHeld.push_back(std::move(value));
            return gHeld.back().c_str();
        }

        thread_local std::array<std::string, 256> buffers;
        thread_local size_t next = 0;
        std::string &slot = buffers[next];
        next = (next + 1) % buffers.size();
        slot = std::move(value);
        return slot.c_str();
    }

    const char *intern(const std::string &value) {
        static std::mutex mutex;
        static auto *names = new std::unordered_set<std::string>();
        std::lock_guard<std::mutex> lock(mutex);
        return names->insert(value).first->c_str();
    }

    void releaseHeld() {
        std::vector<ItemStack *> retired;
        {
            std::lock_guard<std::mutex> lock(gRetiredItemsMutex);
            retired.swap(gRetiredItems);
        }
        for (ItemStack *item: retired)
            delete item;
        gHeld.clear();
    }
}

PluginEvent::PluginEvent() {
    events().add(this);
}

PluginEvent::~PluginEvent() {
    events().remove(this);
}

bool PluginEvent::exists(const PluginEvent *event) {
    return events().contains(event);
}

bool PluginEvent::lends(const ItemStack *item) const {
    return item != nullptr && (item == mItem || item == mResult || lendsDrop(item));
}

bool PluginEvent::lendsDrop(const ItemStack *item) const {
    if (item == nullptr || mDrops == nullptr || mDrops->empty())
        return false;
    const std::less_equal<const ItemStack *> notAfter;
    return notAfter(mDrops->data(), item) && notAfter(item, mDrops->data() + mDrops->size() - 1);
}

LoadedPlugin::LoadedPlugin() {
    plugins().add(this);
}

LoadedPlugin::~LoadedPlugin() {
    plugins().remove(this);
}

bool LoadedPlugin::exists(const LoadedPlugin *plugin) {
    return plugins().contains(plugin);
}
