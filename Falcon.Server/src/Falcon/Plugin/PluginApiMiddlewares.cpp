#include "Core/Debug/BedrockLog.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/PacketMiddlewares.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <memory>
#include <string>

using namespace PluginApiHelpers;

namespace {
    // shared by the middleware and the call in progress: released once neither uses it
    class PluginMiddleware {
    public:
        PluginMiddleware(LoadedPlugin &plugin, const FalconMiddlewareDescriptor &descriptor)
                : mPlugin(plugin), mName(descriptor.name), mHandler(descriptor.handler),
                  mRelease(descriptor.release), mUserData(descriptor.userData) {}

        PluginMiddleware(const PluginMiddleware &) = delete;

        PluginMiddleware &operator=(const PluginMiddleware &) = delete;

        ~PluginMiddleware() {
            if (mRelease == nullptr)
                return;
            try {
                const PluginApiGuard::CallScope scope(&mPlugin);
                mRelease(mUserData);
            } catch (...) {
                LOG_ERROR(LogAreaID::Server, "[%s] Releasing the middleware %s threw an exception",
                          mPlugin.mDescription.mName.c_str(), mName.c_str());
            }
        }

        void run(const PacketMiddlewares::Call &call) const {
            // not the index by runtime id: it lags behind a login that goes on inside a walk over the players
            ServerPlayer *waiting = nullptr;
            for (auto &entry: owner().getPlayers()) {
                if (entry.second.getRuntimeId() == call.mSession)
                    waiting = &entry.second;
            }
            const FalconMiddlewareCall given{call.mToken,
                                             toHandle(waiting),
                                             (FalconMiddlewareStep) call.mStep,
                                             (uint32_t) call.mPacketId,
                                             reinterpret_cast<const uint8_t *>(call.mData.data()),
                                             (uint32_t) call.mData.size()};
            try {
                const PluginApiGuard::CallScope scope(&mPlugin);
                mHandler(&given, mUserData);
            } catch (...) {
                LOG_ERROR(LogAreaID::Server, "[%s] The middleware %s threw an exception",
                          mPlugin.mDescription.mName.c_str(), mName.c_str());
                owner().getMiddlewares().settle(call.mToken, &mPlugin, PacketMiddlewares::Answer::Drop, "");
            }
        }

    private:
        LoadedPlugin &mPlugin;
        const std::string mName;
        const FalconMiddlewareHandler mHandler;
        const FalconMiddlewareRelease mRelease;
        void *const mUserData;
    };

    // null for a descriptor the server can follow
    const char *problemOf(const FalconMiddlewareDescriptor &descriptor) {
        if (descriptor.step > FALCON_MIDDLEWARE_PACKET)
            return "it has no such step";
        if (descriptor.priority > FALCON_PRIORITY_MONITOR)
            return "it has no such priority";
        if ((descriptor.states & ~(FALCON_MIDDLEWARE_WHILE_LOADING | FALCON_MIDDLEWARE_WHILE_SPAWNED)) != 0)
            return "it has no such state";
        if ((descriptor.step == FALCON_MIDDLEWARE_PACKET) != (descriptor.packetCount != 0))
            return "packets go with the packet step, and only with it";
        if (descriptor.packetCount != 0 && descriptor.packets == nullptr)
            return "its packets are missing";
        for (uint32_t index = 0; index < descriptor.packetCount; ++index) {
            if (!ServerNetworkHandler::canHoldPacket((MinecraftPacketIds) descriptor.packets[index]))
                return "one of its packets cannot wait";
        }
        return nullptr;
    }

    uint64_t add(FalconPlugin *source, uint64_t session, const FalconMiddlewareDescriptor *descriptor) {
        LoadedPlugin *target = plugin(source);
        if (target->mStopping || descriptor == nullptr || descriptor->name == nullptr
            || descriptor->handler == nullptr)
            return 0;
        if (const char *problem = problemOf(*descriptor)) {
            LOG_WARN(LogAreaID::Server, "[%s] The middleware %s was refused: %s", target->mDescription.mName.c_str(),
                     descriptor->name, problem);
            return 0;
        }

        PacketMiddlewares::Middleware middleware;
        middleware.mOwner = target;
        middleware.mName = descriptor->name;
        middleware.mStep = (PacketMiddlewares::Step) descriptor->step;
        for (uint32_t index = 0; index < descriptor->packetCount; ++index)
            middleware.mPackets.push_back((MinecraftPacketIds) descriptor->packets[index]);
        middleware.mPriority = (PacketMiddlewares::Priority) descriptor->priority;
        middleware.mOnce = descriptor->once != 0;
        if (descriptor->states != 0) {
            middleware.mWhileLoading = (descriptor->states & FALCON_MIDDLEWARE_WHILE_LOADING) != 0;
            middleware.mWhileSpawned = (descriptor->states & FALCON_MIDDLEWARE_WHILE_SPAWNED) != 0;
        }
        middleware.mSession = session;
        const auto handler = std::make_shared<const PluginMiddleware>(*target, *descriptor);
        middleware.mHandler = [handler](const PacketMiddlewares::Call &call) { handler->run(call); };
        return owner().getMiddlewares().add(std::move(middleware));
    }

    uint64_t registerMiddleware(FalconPlugin *source, const FalconMiddlewareDescriptor *descriptor) {
        return add(source, 0, descriptor);
    }

    uint64_t playerRegisterMiddleware(FalconPlugin *source, FalconPlayer *target,
                                      const FalconMiddlewareDescriptor *descriptor) {
        return add(source, player(target)->getRuntimeId(), descriptor);
    }

    int removeMiddleware(FalconPlugin *source, uint64_t middleware) {
        return owner().getMiddlewares().remove(middleware, plugin(source)) ? 1 : 0;
    }

    int middlewareSettle(FalconPlugin *source, uint64_t token, FalconMiddlewareResult result, const char *reason) {
        // an unknown result is no yes
        PacketMiddlewares::Answer answer = PacketMiddlewares::Answer::Drop;
        if (result == FALCON_MIDDLEWARE_NEXT)
            answer = PacketMiddlewares::Answer::Next;
        else if (result == FALCON_MIDDLEWARE_DISCONNECT)
            answer = PacketMiddlewares::Answer::Disconnect;
        return owner().getMiddlewares().settle(token, plugin(source), answer, reason == nullptr ? "" : reason) ? 1 : 0;
    }
}

void PluginServerApi::fillMiddlewares(FalconServerApi &api) {
    api.registerMiddleware = FALCON_API_GUARD(registerMiddleware);
    api.playerRegisterMiddleware = FALCON_API_GUARD(playerRegisterMiddleware);
    api.removeMiddleware = FALCON_API_GUARD(removeMiddleware);
    api.middlewareSettle = FALCON_API_GUARD(middlewareSettle);
}
