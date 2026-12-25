#include "Scripting/Binding/ScriptApi.h"

#include "Network/ServerNetworkHandler.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/VirtualContainer.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace ScriptValues;

namespace {
    // VirtualContainerOpenErrorReason and the game's message, by VirtualContainerOpenResult
    const char *const OPEN_ERRORS[][2] = {
            {"", ""},
            {"PlayerNotReady",
             "Cannot open the virtual container: the player is still loading into the world or changing dimension."},
            {"PlayerDead", "Cannot open the virtual container: the player is dead."},
            {"PlayerSleeping", "Cannot open the virtual container: the player is sleeping."},
            {"PlayerSpectating", "Cannot open the virtual container: the player is in spectator mode."},
            {"PreviousScreenClosing",
             "Cannot open the virtual container: the player's previous container screen is still closing."},
            {"ContainerScreenOpen",
             "Cannot open the virtual container: the player already has a container screen open."},
    };

    JSValue typeError(JSContext *ctx) {
        return JS_ThrowTypeError(ctx, "Native type conversion failed.");
    }

    JSValue outOfBounds(ScriptApi &api, const char *property, double value, double minValue, double maxValue) {
        JSContext *ctx = api.context();
        JSValue fields = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, fields, "minValue", JS_NewFloat64(ctx, minValue));
        JS_SetPropertyStr(ctx, fields, "maxValue", JS_NewFloat64(ctx, maxValue));
        JS_SetPropertyStr(ctx, fields, "value", JS_NewFloat64(ctx, value));
        const auto text = [](double number) {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%g", number);
            return std::string(buffer);
        };
        return api.throwError("PropertyOutOfBoundsError",
                              std::string("Unsupported or out of bounds value set on Property: ") + property
                                      + ", Value: " + text(value) + ", Property bounds: [" + text(minValue) + ", "
                                      + text(maxValue) + "]",
                              fields);
    }

    std::shared_ptr<VirtualContainer> virtualOf(JSContext *ctx, JSValueConst value) {
        const ScriptContainerRef *ref = ScriptApi::fromContext(ctx)->native<ScriptContainerRef>(value);
        return ref != nullptr && ref->mKind == ScriptContainerRef::Kind::Virtual ? ref->mVirtual : nullptr;
    }

    // a Player argument: null with InvalidEntityError thrown once it left, or a TypeError for anything else
    ServerPlayer *playerArgument(ScriptApi &api, JSValueConst value, const char *member) {
        ServerPlayer *player = api.resolvePlayer(value);
        if (player != nullptr && player->getLoginState() == ServerPlayer::LoginState::Spawned)
            return player;
        const ScriptEntityRef *ref = api.native<ScriptEntityRef>(value);
        if (ref == nullptr || ref->mKind != ScriptEntityRef::Kind::Player)
            typeError(api.context());
        else
            api.throwInvalidEntity("call function", member, *ref);
        return nullptr;
    }

    JSValue worldGetVirtualContainerManager(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return JS_DupValue(ctx, ScriptApi::fromContext(ctx)->virtualContainerManager());
    }

    JSValue managerCreate(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1 || !JS_IsObject(argv[0]))
            return typeError(ctx);
        // the size is read as an int, the fraction dropped
        JSValue sizeValue = JS_GetPropertyStr(ctx, argv[0], "size");
        int32_t size = 0;
        const bool sized = JS_IsNumber(sizeValue) && JS_ToInt32(ctx, &size, sizeValue) == 0;
        JS_FreeValue(ctx, sizeValue);
        JSValue titleValue = JS_GetPropertyStr(ctx, argv[0], "title");
        const bool titled = JS_IsString(titleValue);
        const bool badTitle = !titled && !JS_IsUndefined(titleValue);
        const std::string title = titled ? toString(ctx, titleValue) : std::string();
        JS_FreeValue(ctx, titleValue);
        if (!sized || badTitle)
            return typeError(ctx);
        if (size < VirtualContainer::MIN_SIZE || size > VirtualContainer::MAX_SIZE)
            return outOfBounds(*api, "size", size, VirtualContainer::MIN_SIZE, VirtualContainer::MAX_SIZE);
        if (title.size() > VirtualContainer::MAX_TITLE_LENGTH)
            return outOfBounds(*api, "title length", (double) title.size(), 0,
                               (double) VirtualContainer::MAX_TITLE_LENGTH);

        auto ref = std::make_unique<ScriptContainerRef>();
        ref->mKind = ScriptContainerRef::Kind::Virtual;
        ref->mIsContainer = true;
        ref->mVirtual = std::make_shared<VirtualContainer>(size, title, api);
        return api->makeInstance("VirtualContainer", std::move(ref));
    }

    JSValue containerGetTitle(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const std::shared_ptr<VirtualContainer> container = virtualOf(ctx, thisVal);
        return container == nullptr ? typeError(ctx) : string(ctx, container->getTitle());
    }

    JSValue containerGetViewers(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const std::shared_ptr<VirtualContainer> container = virtualOf(ctx, thisVal);
        if (container == nullptr)
            return typeError(ctx);
        JSValue viewers = JS_NewArray(ctx);
        uint32_t index = 0;
        for (ServerPlayer *player: api->host().getVirtualContainerViewers(*container))
            JS_SetPropertyUint32(ctx, viewers, index++, api->makePlayer(*player));
        return viewers;
    }

    JSValue containerOpen(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const std::shared_ptr<VirtualContainer> container = virtualOf(ctx, thisVal);
        if (container == nullptr || argc < 1)
            return typeError(ctx);
        ServerPlayer *player = playerArgument(*api, argv[0], "open");
        if (player == nullptr)
            return JS_EXCEPTION;

        ServerNetworkHandler &host = api->host();
        const VirtualContainerOpenResult result = player->getInventoryManager().openVirtualContainer(
                container, [&host, player, container](VirtualContainerCloseReason reason) {
                    host.getScriptEngine().onVirtualContainerClose(*player, container, reason);
                });
        if (result != VirtualContainerOpenResult::Opened) {
            const auto &error = OPEN_ERRORS[(size_t) result];
            JSValue fields = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, fields, "reason", JS_NewString(ctx, error[0]));
            return api->throwError("VirtualContainerOpenError", error[1], fields);
        }
        api->rememberVirtualContainer(container.get(), thisVal);
        return JS_UNDEFINED;
    }

    // a screen already closing is not asked again
    JSValue containerClose(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const std::shared_ptr<VirtualContainer> container = virtualOf(ctx, thisVal);
        if (container == nullptr)
            return typeError(ctx);
        std::vector<ServerPlayer *> players;
        if (argc >= 1 && !JS_IsUndefined(argv[0])) {
            ServerPlayer *player = playerArgument(*api, argv[0], "close");
            if (player == nullptr)
                return JS_EXCEPTION;
            players.push_back(player);
        } else {
            players = api->host().getVirtualContainerViewers(*container);
        }
        int32_t asked = 0;
        for (ServerPlayer *player: players) {
            InventoryManager &manager = player->getInventoryManager();
            if (manager.getVirtualContainer() == container.get()
                && manager.closeVirtualContainer(VirtualContainerCloseReason::ServerClosed))
                ++asked;
        }
        return JS_NewInt32(ctx, asked);
    }
}

JSValue ScriptApi::virtualContainerObject(const std::shared_ptr<VirtualContainer> &container) {
    const auto found = mVirtualContainerObjects.find(container.get());
    if (found != mVirtualContainerObjects.end())
        return JS_DupValue(mContext, found->second);
    auto ref = std::make_unique<ScriptContainerRef>();
    ref->mKind = ScriptContainerRef::Kind::Virtual;
    ref->mIsContainer = true;
    ref->mVirtual = container;
    return makeInstance("VirtualContainer", std::move(ref));
}

void ScriptApi::rememberVirtualContainer(const VirtualContainer *container, JSValueConst object) {
    if (mVirtualContainerObjects.find(container) == mVirtualContainerObjects.end())
        mVirtualContainerObjects.emplace(container, JS_DupValue(mContext, object));
}

void ScriptApi::forgetVirtualContainer(const VirtualContainer *container) {
    const auto found = mVirtualContainerObjects.find(container);
    if (found == mVirtualContainerObjects.end())
        return;
    JSValue object = found->second;
    mVirtualContainerObjects.erase(found);
    JS_FreeValue(mContext, object);
}

bool ScriptApi::acceptsVirtualContainer(JSValueConst options, const VirtualContainer &container) {
    if (!JS_IsObject(options))
        return true;
    JSValue containers = JS_GetPropertyStr(mContext, options, "containers");
    bool accepted = !JS_IsArray(containers);
    uint32_t length = 0;
    if (!accepted) {
        JSValue lengthValue = JS_GetPropertyStr(mContext, containers, "length");
        JS_ToUint32(mContext, &length, lengthValue);
        JS_FreeValue(mContext, lengthValue);
    }
    for (uint32_t index = 0; index < length && !accepted; ++index) {
        JSValue entry = JS_GetPropertyUint32(mContext, containers, index);
        const ScriptContainerRef *ref = native<ScriptContainerRef>(entry);
        accepted = ref != nullptr && ref->mKind == ScriptContainerRef::Kind::Virtual
                   && ref->mVirtual.get() == &container;
        JS_FreeValue(mContext, entry);
    }
    JS_FreeValue(mContext, containers);
    return accepted;
}

void ScriptApi::_bindVirtualContainers() {
    if (!mSurface.has("VirtualContainerManager"))
        return;

    JSValue manager = defineClass("VirtualContainerManager");
    method(manager, "VirtualContainerManager", "create", managerCreate, 1);
    mVirtualContainerManager = makeInstance("VirtualContainerManager", std::make_unique<ScriptNative>());
    property(prototypeOf("World"), "World", "virtualContainerManager", worldGetVirtualContainerManager);

    JSValue container = defineClass("VirtualContainer");
    property(container, "VirtualContainer", "title", containerGetTitle);
    method(container, "VirtualContainer", "getViewers", containerGetViewers, 0);
    method(container, "VirtualContainer", "open", containerOpen, 1);
    method(container, "VirtualContainer", "close", containerClose, 1);
}
