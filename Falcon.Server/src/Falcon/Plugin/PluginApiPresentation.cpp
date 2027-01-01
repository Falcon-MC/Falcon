#include "Falcon/Plugin/PluginServerApi.h"

#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ToastRequestPacket.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Player/ExperienceManager.h"
#include "World/Actor/Player/FogStack.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/MusicEvents.h"

#include <cmath>
#include <string>
#include <vector>

using namespace PluginApiHelpers;

// what the ScreenDisplay, FogSettings, InputInfo and music calls of scripts do, on the same player state
namespace {
    // the last InputPermissionCategory value; 3 is unused
    constexpr uint32_t LAST_INPUT_PERMISSION = FALCON_INPUT_MOVE_RIGHT;

    bool validCategory(FalconInputPermission category) {
        return category >= FALCON_INPUT_CAMERA && category <= LAST_INPUT_PERMISSION && category != 3;
    }

    int playerSendTitleTimed(FalconPlayer *target, const char *title, const char *subtitle, int32_t fadeIn,
                             int32_t stay, int32_t fadeOut) {
        if (target == nullptr || title == nullptr || fadeIn < 0 || stay < 0 || fadeOut < 0)
            return 0;
        ServerPlayer &value = *player(target);
        value.setTitleTimes(fadeIn, stay, fadeOut);
        if (subtitle != nullptr)
            value.sendSubtitle(subtitle);
        if (*title == '\0')
            value.clearTitle();
        else
            owner().sendTitle(value, title, false);
        return 1;
    }

    int playerSendText(FalconPlayer *target, FalconTextKind kind, const char *message) {
        if (target == nullptr || message == nullptr || kind > FALCON_TEXT_TIP)
            return 0;
        if (kind == FALCON_TEXT_POPUP)
            player(target)->sendPopup(message);
        else
            player(target)->sendTip(message);
        return 1;
    }

    int playerSendToast(FalconPlayer *target, const char *title, const char *message) {
        if (target == nullptr || title == nullptr || message == nullptr)
            return 0;
        ToastRequestPacket packet;
        packet.mTitle = title;
        packet.mContent = message;
        owner().sendPacketTo(player(target)->getNetworkIdentifier(), packet);
        return 1;
    }

    int playerSetHudVisible(FalconPlayer *target, int visible, const FalconHudElement *elements, uint32_t count) {
        if (target == nullptr || (elements == nullptr && count > 0))
            return 0;
        std::vector<int32_t> list;
        for (uint32_t index = 0; elements != nullptr && index < count; ++index) {
            if (elements[index] >= (uint32_t) ServerPlayer::HUD_ELEMENT_COUNT)
                return 0;
            list.push_back((int32_t) elements[index]);
        }
        player(target)->setHudVisibility(visible == 0, elements == nullptr ? nullptr : &list);
        return 1;
    }

    int playerIsHudElementHidden(FalconPlayer *target, FalconHudElement element) {
        return target != nullptr && player(target)->isHudElementHidden((int32_t) element) ? 1 : 0;
    }

    int32_t playerPushFog(FalconPlayer *target, const char *fogId, const char *tag) {
        if (target == nullptr || fogId == nullptr || !FogStack::isValidId(fogId))
            return -1;
        ServerPlayer &value = *player(target);
        FogStack::Entries &stack = value.getFogStack();
        if (!FogStack::push(stack, fogId, tag == nullptr ? FogStack::UNTAGGED : tag))
            return -1;
        FogStack::send(owner(), value);
        return (int32_t) stack.size() - 1;
    }

    const char *playerPopFog(FalconPlayer *target, const char *tag) {
        if (target == nullptr)
            return nullptr;
        ServerPlayer &value = *player(target);
        const std::string wanted = tag == nullptr ? std::string() : std::string(tag);
        const std::string id = FogStack::pop(value.getFogStack(), tag == nullptr ? nullptr : &wanted);
        if (id.empty())
            return nullptr;
        FogStack::send(owner(), value);
        return hold(id);
    }

    int playerRemoveFog(FalconPlayer *target, const char *tag) {
        if (target == nullptr)
            return 0;
        ServerPlayer &value = *player(target);
        const std::string wanted = tag == nullptr ? std::string() : std::string(tag);
        if (!FogStack::remove(value.getFogStack(), tag == nullptr ? nullptr : &wanted))
            return 0;
        FogStack::send(owner(), value);
        return 1;
    }

    // the change event scripts subscribe to fires for a plugin's change too
    int playerSetInputPermission(FalconPlayer *target, FalconInputPermission category, int enabled) {
        if (target == nullptr || !validCategory(category))
            return 0;
        ServerPlayer &value = *player(target);
        if (value.setInputLocked((int32_t) category, enabled == 0))
            owner().getScriptEngine().onPlayerInputPermissionCategoryChange(value, (int32_t) category, enabled != 0);
        return 1;
    }

    int playerInputPermission(FalconPlayer *target, FalconInputPermission category) {
        if (target == nullptr || !validCategory(category))
            return -1;
        return player(target)->isInputLocked((int32_t) category) ? 0 : 1;
    }

    // MusicOptions: neither volume nor fade negative
    int playerPlayMusic(FalconPlayer *target, const char *track, float volume, float fade, int loop, int queue) {
        if (target == nullptr || track == nullptr || !(volume >= 0.0f) || !(fade >= 0.0f) || !std::isfinite(volume)
            || !std::isfinite(fade))
            return 0;
        MusicEvents::send(owner(), player(target), queue != 0 ? MusicEvents::QUEUE : MusicEvents::PLAY,
                          MusicEvents::trackTag(track, volume, fade, loop != 0));
        return 1;
    }

    int playerStopMusic(FalconPlayer *target, float fade) {
        if (target == nullptr || !(fade >= 0.0f) || !std::isfinite(fade))
            return 0;
        Tag tag = Tag::ofCompound();
        tag.putFloat("fadeSeconds", fade);
        MusicEvents::send(owner(), player(target), MusicEvents::STOP, tag);
        return 1;
    }

    FalconInputMode playerInputMode(FalconPlayer *target) {
        if (target == nullptr)
            return FALCON_INPUT_MODE_UNKNOWN;
        const int32_t mode = player(target)->getInputState().mInputMode;
        return mode >= 1 && mode <= 4 ? (FalconInputMode) mode : FALCON_INPUT_MODE_UNKNOWN;
    }

    int playerButtonPressed(FalconPlayer *target, FalconInputButton button) {
        if (target == nullptr || button > FALCON_BUTTON_SNEAK)
            return 0;
        const ServerPlayer::InputState &state = player(target)->getInputState();
        return (button == FALCON_BUTTON_JUMP ? state.mJumpHeld : state.mSneakHeld) ? 1 : 0;
    }

    int playerMovementVector(FalconPlayer *target, float *x, float *y) {
        if (target == nullptr || x == nullptr || y == nullptr)
            return 0;
        const ServerPlayer::InputState &state = player(target)->getInputState();
        *x = state.mMoveX;
        *y = state.mMoveY;
        return 1;
    }

    int32_t playerExperience(FalconPlayer *target, FalconExperience which) {
        if (target == nullptr)
            return 0;
        const ExperienceManager &experience = player(target)->getExperience();
        switch (which) {
            case FALCON_XP_TOTAL:
                return experience.getCurrentTotalXp();
            case FALCON_XP_AT_LEVEL:
                return experience.getRemainderXp();
            case FALCON_XP_FOR_NEXT_LEVEL:
                return ExperienceManager::getXpToCompleteLevel(experience.getXpLevel());
            default:
                return 0;
        }
    }

    int32_t playerAddExperience(FalconPlayer *target, int32_t amount) {
        if (target == nullptr)
            return 0;
        ServerPlayer &value = *player(target);
        value.getExperience().addXp(amount);
        owner().syncPlayerAttributes(value);
        return value.getExperience().getCurrentTotalXp();
    }

    int32_t playerAddLevels(FalconPlayer *target, int32_t levels) {
        if (target == nullptr)
            return 0;
        ServerPlayer &value = *player(target);
        value.getExperience().addXpLevels(levels);
        owner().syncPlayerAttributes(value);
        return value.getExperience().getXpLevel();
    }

    std::string *chatField(FalconPlayer *target, FalconChatStyle field) {
        if (target == nullptr)
            return nullptr;
        ServerPlayer::ChatStyle &style = player(target)->getChatStyle();
        switch (field) {
            case FALCON_CHAT_NAME_PREFIX:
                return &style.mNamePrefix;
            case FALCON_CHAT_NAME_SUFFIX:
                return &style.mNameSuffix;
            case FALCON_CHAT_MESSAGE_PREFIX:
                return &style.mMessagePrefix;
            default:
                return nullptr;
        }
    }

    const char *playerChatStyle(FalconPlayer *target, FalconChatStyle field) {
        const std::string *value = chatField(target, field);
        return value == nullptr ? nullptr : hold(*value);
    }

    int playerSetChatStyle(FalconPlayer *target, FalconChatStyle field, const char *value) {
        std::string *stored = chatField(target, field);
        if (stored == nullptr)
            return 0;
        *stored = value == nullptr ? std::string() : std::string(value);
        return 1;
    }
}

void PluginServerApi::fillPresentation(FalconServerApi &api) {
    api.playerSendTitleTimed = FALCON_API_GUARD(playerSendTitleTimed);
    api.playerSendText = FALCON_API_GUARD(playerSendText);
    api.playerSendToast = FALCON_API_GUARD(playerSendToast);
    api.playerSetHudVisible = FALCON_API_GUARD(playerSetHudVisible);
    api.playerIsHudElementHidden = FALCON_API_GUARD(playerIsHudElementHidden);
    api.playerPushFog = FALCON_API_GUARD_OR(playerPushFog, -1);
    api.playerPopFog = FALCON_API_GUARD(playerPopFog);
    api.playerRemoveFog = FALCON_API_GUARD(playerRemoveFog);
    api.playerSetInputPermission = FALCON_API_GUARD(playerSetInputPermission);
    api.playerInputPermission = FALCON_API_GUARD_OR(playerInputPermission, -1);
    api.playerPlayMusic = FALCON_API_GUARD(playerPlayMusic);
    api.playerStopMusic = FALCON_API_GUARD(playerStopMusic);
    api.playerInputMode = FALCON_API_GUARD(playerInputMode);
    api.playerButtonPressed = FALCON_API_GUARD(playerButtonPressed);
    api.playerMovementVector = FALCON_API_GUARD(playerMovementVector);
    api.playerExperience = FALCON_API_GUARD(playerExperience);
    api.playerAddExperience = FALCON_API_GUARD(playerAddExperience);
    api.playerAddLevels = FALCON_API_GUARD(playerAddLevels);
    api.playerChatStyle = FALCON_API_GUARD(playerChatStyle);
    api.playerSetChatStyle = FALCON_API_GUARD(playerSetChatStyle);
}
