#pragma once

#include <falcon/falcon_api.h>

#include <type_traits>

struct LoadedPlugin;
struct PluginEvent;
class CommandOrigin;
class ItemStack;

// every function of the plugin api table goes through Guard: game state belongs to the main thread, and a
// handle is a raw pointer a plugin may keep after its object is gone, or get as null from an event
namespace PluginApiGuard {
    enum class Refusal {
        OffMainThread,
        NullHandle,
        StaleHandle,
        NotOwner,
    };

    // the thread that runs the tick
    void markMainThread();

    bool onMainThread();

    bool isLive(FalconPlugin *plugin);

    bool isLive(FalconPlayer *player);

    bool isLive(FalconEntity *entity);

    bool isLive(FalconLevel *level);

    bool isLive(FalconEvent *event);

    // owned by the plugin, or lent by a live event or a running callback
    bool isLive(FalconItem *item);

    // a sender exists only while its command runs
    bool isLive(FalconCommandSender *sender);

    // logged with the function and the plugin whose code made the call, fewer as it repeats
    void refuse(const char *function, Refusal reason);

    // the plugin whose code runs on this thread; null when the call comes from elsewhere
    LoadedPlugin *current();

    class CallScope {
    public:
        explicit CallScope(LoadedPlugin *plugin);

        ~CallScope();

        CallScope(const CallScope &) = delete;

        CallScope &operator=(const CallScope &) = delete;

    private:
        LoadedPlugin *mPrevious;
    };

    // a world generator runs here: the api takes this thread for a worker, even the main one
    class OffMainScope {
    public:
        OffMainScope();

        ~OffMainScope();

        OffMainScope(const OffMainScope &) = delete;

        OffMainScope &operator=(const OffMainScope &) = delete;

    private:
        bool mPrevious;
    };

    class EventScope {
    public:
        EventScope(PluginEvent &event, bool monitor);

        ~EventScope();

        EventScope(const EventScope &) = delete;

        EventScope &operator=(const EventScope &) = delete;

    private:
        friend ItemStack *writableItem(FalconItem *item);
        friend bool canReplaceDrops(const PluginEvent &event);

        PluginEvent &mEvent;
        const EventScope *mPrevious;
        bool mMonitor;
        bool mPreviousMonitor;
    };

    // the API guard has already validated the handle
    ItemStack *writableItem(FalconItem *item);

    bool canReplaceDrops(const PluginEvent &event);

    class SenderScope {
    public:
        explicit SenderScope(const CommandOrigin &sender);

        ~SenderScope();

        SenderScope(const SenderScope &) = delete;

        SenderScope &operator=(const SenderScope &) = delete;

    private:
        const CommandOrigin &mSender;
    };

    // an item a callback lends the plugin besides the ones of an event
    class LentItem {
    public:
        explicit LentItem(const ItemStack &item);

        ~LentItem();

        LentItem(const LentItem &) = delete;

        LentItem &operator=(const LentItem &) = delete;

    private:
        const ItemStack &mItem;
    };

    // an item the plugin owns until it destroys it
    FalconItem *adopt(ItemStack *item);

    // false for an item the plugin does not own: it is not freed
    bool release(FalconItem *item);

    enum class HandleKind {
        None,
        // a player, entity or level: the first one is the call's subject and must be given, later ones may be null
        Subject,
        // never null
        Required,
        // null means air or none
        Optional,
    };

    template <typename T>
    struct HandleOf {
        static constexpr HandleKind kind = HandleKind::None;
    };

    template <>
    struct HandleOf<FalconPlayer *> {
        static constexpr HandleKind kind = HandleKind::Subject;
    };

    template <>
    struct HandleOf<FalconEntity *> {
        static constexpr HandleKind kind = HandleKind::Subject;
    };

    template <>
    struct HandleOf<FalconLevel *> {
        static constexpr HandleKind kind = HandleKind::Subject;
    };

    template <>
    struct HandleOf<FalconPlugin *> {
        static constexpr HandleKind kind = HandleKind::Required;
    };

    template <>
    struct HandleOf<FalconEvent *> {
        static constexpr HandleKind kind = HandleKind::Required;
    };

    template <>
    struct HandleOf<FalconCommandSender *> {
        static constexpr HandleKind kind = HandleKind::Required;
    };

    template <>
    struct HandleOf<FalconItem *> {
        static constexpr HandleKind kind = HandleKind::Optional;
    };

    template <typename... Args>
    bool checkHandles(const char *function, Args... args) {
        bool subjectSeen = false;
        bool valid = true;
        const auto check = [&](auto handle) {
            constexpr HandleKind kind = HandleOf<decltype(handle)>::kind;
            if constexpr (kind != HandleKind::None) {
                if (!valid)
                    return;
                const bool required =
                        kind == HandleKind::Required || (kind == HandleKind::Subject && !subjectSeen);
                if constexpr (kind == HandleKind::Subject)
                    subjectSeen = true;
                if (handle == nullptr) {
                    if (required) {
                        refuse(function, Refusal::NullHandle);
                        valid = false;
                    }
                    return;
                }
                if (!isLive(handle)) {
                    refuse(function, Refusal::StaleHandle);
                    valid = false;
                }
            }
        };
        (check(args), ...);
        return valid;
    }

    template <auto Function, bool AnyThread>
    struct Guard;

    template <typename R, typename... Args, R (*Function)(Args...), bool AnyThread>
    struct Guard<Function, AnyThread> {
        using Failure = std::conditional_t<std::is_void_v<R>, int, R>;

        static inline const char *sName = "";
        static inline Failure sFailure{};

        static R call(Args... args) {
            if (!AnyThread && !onMainThread()) {
                refuse(sName, Refusal::OffMainThread);
                return fail();
            }
            if (!checkHandles(sName, args...))
                return fail();
            return Function(args...);
        }

        static R fail() {
            if constexpr (std::is_void_v<R>)
                return;
            else
                return sFailure;
        }
    };

    template <auto Function, bool AnyThread = false>
    auto wrap(const char *name) {
        Guard<Function, AnyThread>::sName = name;
        return &Guard<Function, AnyThread>::call;
    }

    template <auto Function, typename Failure>
    auto wrap(const char *name, Failure failure) {
        Guard<Function, false>::sFailure = failure;
        return wrap<Function>(name);
    }
}

#define FALCON_API_GUARD(function) PluginApiGuard::wrap<&function>(#function)
// the value a refused call returns when zero means success or a real value
#define FALCON_API_GUARD_OR(function, failure) PluginApiGuard::wrap<&function>(#function, failure)
// touches no game state: callable from any thread
#define FALCON_API_ANY_THREAD(function) PluginApiGuard::wrap<&function, true>(#function)
