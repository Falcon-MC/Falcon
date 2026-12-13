#include "Protocol/CameraCodec.h"

#include "Core/Utility/BinaryDataException.h"

#include <array>

namespace {
    struct GameEase {
        CameraEase mEase;
        const char *mName;
    };

    // indexed by the game's easing id
    const std::array<GameEase, 32> GAME_EASES = {{
            {CameraEase::Linear, "linear"},
            {CameraEase::Spring, "spring"},
            {CameraEase::EaseInQuad, "in_quad"},
            {CameraEase::EaseOutQuad, "out_quad"},
            {CameraEase::EaseInOutQuad, "in_out_quad"},
            {CameraEase::EaseInCubic, "in_cubic"},
            {CameraEase::EaseOutCubic, "out_cubic"},
            {CameraEase::EaseInOutCubic, "in_out_cubic"},
            {CameraEase::EaseInQuart, "in_quart"},
            {CameraEase::EaseOutQuart, "out_quart"},
            {CameraEase::EaseInOutQuart, "in_out_quart"},
            {CameraEase::EaseInQuint, "in_quint"},
            {CameraEase::EaseOutQuint, "out_quint"},
            {CameraEase::EaseInOutQuint, "in_out_quint"},
            {CameraEase::EaseInSine, "in_sine"},
            {CameraEase::EaseOutSine, "out_sine"},
            {CameraEase::EaseInOutSine, "in_out_sine"},
            {CameraEase::EaseInExpo, "in_expo"},
            {CameraEase::EaseOutExpo, "out_expo"},
            {CameraEase::EaseInOutExpo, "in_out_expo"},
            {CameraEase::EaseInCirc, "in_circ"},
            {CameraEase::EaseOutCirc, "out_circ"},
            {CameraEase::EaseInOutCirc, "in_out_circ"},
            {CameraEase::EaseInBounce, "in_bounce"},
            {CameraEase::EaseOutBounce, "out_bounce"},
            {CameraEase::EaseInOutBounce, "in_out_bounce"},
            {CameraEase::EaseInBack, "in_back"},
            {CameraEase::EaseOutBack, "out_back"},
            {CameraEase::EaseInOutBack, "in_out_back"},
            {CameraEase::EaseInElastic, "in_elastic"},
            {CameraEase::EaseOutElastic, "out_elastic"},
            {CameraEase::EaseInOutElastic, "in_out_elastic"},
    }};
}

uint8_t CameraCodec::easeId(CameraEase ease) {
    for (size_t id = 0; id < GAME_EASES.size(); id++) {
        if (GAME_EASES[id].mEase == ease)
            return (uint8_t) id;
    }
    return 0;
}

CameraEase CameraCodec::easeFromId(uint32_t id) {
    if (id >= GAME_EASES.size())
        throw BinaryDataException("Unknown camera easing " + std::to_string(id));
    return GAME_EASES[id].mEase;
}

const char *CameraCodec::easeName(CameraEase ease) {
    return GAME_EASES[easeId(ease)].mName;
}

CameraEase CameraCodec::easeFromName(const std::string &name) {
    for (const GameEase &ease: GAME_EASES) {
        if (name == ease.mName)
            return ease.mEase;
    }
    throw BinaryDataException("Unknown camera easing \"" + name + "\"");
}

void CameraCodec::writeEase(BinaryStream &stream, const CameraEaseData &ease) {
    stream.putOptionalPresent(ease.mHasValue);
    if (ease.mHasValue) {
        stream.putByte(easeId(ease.mEaseType));
        stream.putLFloat(ease.mTime);
    }
}

CameraEaseData CameraCodec::readEase(ReadOnlyBinaryStream &stream) {
    CameraEaseData ease;
    ease.mHasValue = stream.getOptionalPresent();
    if (ease.mHasValue) {
        ease.mEaseType = easeFromId(stream.getByte());
        ease.mTime = stream.getLFloat();
    }
    return ease;
}

void CameraCodec::writeSetInstruction(BinaryStream &stream, const CameraSetInstruction &instruction) {
    stream.putLInt((uint32_t) instruction.mPresetRuntimeId);

    writeEase(stream, instruction.mEase);

    stream.putOptionalPresent(instruction.mHasPos);
    if (instruction.mHasPos) {
        stream.putVector3f(instruction.mPos);
    }

    stream.putOptionalPresent(instruction.mHasRot);
    if (instruction.mHasRot) {
        stream.putVector2f(instruction.mRot);
    }

    stream.putOptionalPresent(instruction.mHasFacing);
    if (instruction.mHasFacing) {
        stream.putVector3f(instruction.mFacing);
    }

    stream.putOptionalPresent(instruction.mHasViewOffset);
    if (instruction.mHasViewOffset) {
        stream.putVector2f(instruction.mViewOffset);
    }

    stream.putOptionalPresent(instruction.mHasActorOffset);
    if (instruction.mHasActorOffset) {
        stream.putVector3f(instruction.mActorOffset);
    }

    stream.putBool(instruction.mHasDefaultPreset);
    if (instruction.mHasDefaultPreset) {
        stream.putBool(instruction.mDefaultPreset);
    }

    stream.putBool(instruction.mRemoveIgnoreStartingValues);
}

CameraSetInstruction CameraCodec::readSetInstruction(ReadOnlyBinaryStream &stream) {
    CameraSetInstruction instruction;
    instruction.mPresetRuntimeId = (int32_t) stream.getLInt();

    instruction.mEase = readEase(stream);

    instruction.mHasPos = stream.getOptionalPresent();
    if (instruction.mHasPos) {
        instruction.mPos = stream.getVector3f();
    }

    instruction.mHasRot = stream.getOptionalPresent();
    if (instruction.mHasRot) {
        instruction.mRot = stream.getVector2f();
    }

    instruction.mHasFacing = stream.getOptionalPresent();
    if (instruction.mHasFacing) {
        instruction.mFacing = stream.getVector3f();
    }

    instruction.mHasViewOffset = stream.getOptionalPresent();
    if (instruction.mHasViewOffset) {
        instruction.mViewOffset = stream.getVector2f();
    }

    instruction.mHasActorOffset = stream.getOptionalPresent();
    if (instruction.mHasActorOffset) {
        instruction.mActorOffset = stream.getVector3f();
    }

    instruction.mHasDefaultPreset = stream.getBool();
    if (instruction.mHasDefaultPreset) {
        instruction.mDefaultPreset = stream.getBool();
    }

    instruction.mRemoveIgnoreStartingValues = stream.getBool();

    return instruction;
}

void CameraCodec::writeFadeInstruction(BinaryStream &stream, const CameraFadeInstruction &instruction) {
    stream.putOptionalPresent(instruction.mHasTimeData);
    if (instruction.mHasTimeData) {
        stream.putLFloat(instruction.mTimeData.mFadeInTime);
        stream.putLFloat(instruction.mTimeData.mWaitTime);
        stream.putLFloat(instruction.mTimeData.mFadeOutTime);
    }

    stream.putOptionalPresent(instruction.mHasColor);
    if (instruction.mHasColor) {
        stream.putLFloat(instruction.mColor.mRed);
        stream.putLFloat(instruction.mColor.mGreen);
        stream.putLFloat(instruction.mColor.mBlue);
    }
}

CameraFadeInstruction CameraCodec::readFadeInstruction(ReadOnlyBinaryStream &stream) {
    CameraFadeInstruction instruction;

    instruction.mHasTimeData = stream.getOptionalPresent();
    if (instruction.mHasTimeData) {
        instruction.mTimeData.mFadeInTime = stream.getLFloat();
        instruction.mTimeData.mWaitTime = stream.getLFloat();
        instruction.mTimeData.mFadeOutTime = stream.getLFloat();
    }

    instruction.mHasColor = stream.getOptionalPresent();
    if (instruction.mHasColor) {
        instruction.mColor.mRed = stream.getLFloat();
        instruction.mColor.mGreen = stream.getLFloat();
        instruction.mColor.mBlue = stream.getLFloat();
    }

    return instruction;
}

void CameraCodec::writeSplineInstruction(BinaryStream &stream, const CameraSplineInstruction &instruction) {
    stream.putLFloat(instruction.mTotalTime);
    stream.putByte((unsigned char) instruction.mType);

    stream.putArrayLength((uint32_t) instruction.mCurve.size());
    for (const Vector3f &point: instruction.mCurve) {
        stream.putVector3f(point);
    }

    stream.putArrayLength((uint32_t) instruction.mProgressKeyFrames.size());
    for (const CameraSplineProgressOption &frame: instruction.mProgressKeyFrames) {
        stream.putLFloat(frame.mValue);
        stream.putLFloat(frame.mTime);
        // an enum without enum-as-value: the game sends the easing's name
        stream.putString(easeName(frame.mEase));
    }

    stream.putArrayLength((uint32_t) instruction.mRotationOption.size());
    for (const CameraSplineRotationOption &option: instruction.mRotationOption) {
        stream.putVector3f(option.mKeyFrameValues);
        stream.putLFloat(option.mKeyFrameTimes);
        stream.putString(easeName(option.mEase));
    }

    stream.putString(instruction.mSplineIdentifier);
    stream.putBool(instruction.mLoadFromJson);
}

CameraSplineInstruction CameraCodec::readSplineInstruction(ReadOnlyBinaryStream &stream) {
    CameraSplineInstruction instruction;
    instruction.mTotalTime = stream.getLFloat();
    instruction.mType = (CameraSplineType) stream.getByte();

    uint32_t curveLength = stream.getArrayLength();
    instruction.mCurve.reserve(curveLength);
    for (uint32_t i = 0; i < curveLength; i++) {
        instruction.mCurve.push_back(stream.getVector3f());
    }

    uint32_t progressLength = stream.getArrayLength();
    instruction.mProgressKeyFrames.reserve(progressLength);
    for (uint32_t i = 0; i < progressLength; i++) {
        CameraSplineProgressOption frame;
        frame.mValue = stream.getLFloat();
        frame.mTime = stream.getLFloat();
        frame.mEase = easeFromName(stream.getString());
        instruction.mProgressKeyFrames.push_back(frame);
    }

    uint32_t rotationLength = stream.getArrayLength();
    instruction.mRotationOption.reserve(rotationLength);
    for (uint32_t i = 0; i < rotationLength; i++) {
        CameraSplineRotationOption option;
        option.mKeyFrameValues = stream.getVector3f();
        option.mKeyFrameTimes = stream.getLFloat();
        option.mEase = easeFromName(stream.getString());
        instruction.mRotationOption.push_back(option);
    }

    instruction.mSplineIdentifier = stream.getString();
    instruction.mLoadFromJson = stream.getBool();

    return instruction;
}

void CameraCodec::writeAimAssistPreset(BinaryStream &stream, const PacketCodecContext &context,
                                       const CameraAimAssistPreset &preset) {
    if (!context.getCapabilities().mCameraAimAssistOptionalFields) {
        stream.putString(preset.mIdentifier);
        stream.putByte((unsigned char) preset.mTargetMode);
        stream.putVector2f(preset.mAngle);
        stream.putLFloat(preset.mDistance);
        return;
    }

    stream.putOptionalPresent(preset.mHasIdentifier);
    if (preset.mHasIdentifier)
        stream.putString(preset.mIdentifier);
    stream.putOptionalPresent(preset.mHasTargetMode);
    if (preset.mHasTargetMode)
        stream.putByte((unsigned char) preset.mTargetMode);
    stream.putOptionalPresent(preset.mHasAngle);
    if (preset.mHasAngle)
        stream.putVector2f(preset.mAngle);
    stream.putOptionalPresent(preset.mHasDistance);
    if (preset.mHasDistance)
        stream.putLFloat(preset.mDistance);
}

CameraAimAssistPreset CameraCodec::readAimAssistPreset(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    CameraAimAssistPreset preset;
    const bool optional = context.getCapabilities().mCameraAimAssistOptionalFields;

    preset.mHasIdentifier = !optional || stream.getOptionalPresent();
    if (preset.mHasIdentifier)
        preset.mIdentifier = stream.getString();
    preset.mHasTargetMode = !optional || stream.getOptionalPresent();
    if (preset.mHasTargetMode)
        preset.mTargetMode = (int32_t) stream.getByte();
    preset.mHasAngle = !optional || stream.getOptionalPresent();
    if (preset.mHasAngle)
        preset.mAngle = stream.getVector2f();
    preset.mHasDistance = !optional || stream.getOptionalPresent();
    if (preset.mHasDistance)
        preset.mDistance = stream.getLFloat();

    return preset;
}

void CameraCodec::writePreset(BinaryStream &stream, const PacketCodecContext &context, const CameraPreset &preset) {
    stream.putString(preset.mIdentifier);
    stream.putString(preset.mParentPreset);

    stream.putOptionalPresent(preset.mHasPos || preset.mHasPosX);
    if (preset.mHasPos || preset.mHasPosX) {
        stream.putLFloat(preset.mPos.x);
    }
    stream.putOptionalPresent(preset.mHasPos || preset.mHasPosY);
    if (preset.mHasPos || preset.mHasPosY) {
        stream.putLFloat(preset.mPos.y);
    }
    stream.putOptionalPresent(preset.mHasPos || preset.mHasPosZ);
    if (preset.mHasPos || preset.mHasPosZ) {
        stream.putLFloat(preset.mPos.z);
    }

    stream.putOptionalPresent(preset.mHasPitch);
    if (preset.mHasPitch) {
        stream.putLFloat(preset.mPitch);
    }

    stream.putOptionalPresent(preset.mHasYaw);
    if (preset.mHasYaw) {
        stream.putLFloat(preset.mYaw);
    }

    stream.putOptionalPresent(preset.mHasRotationSpeed);
    if (preset.mHasRotationSpeed) {
        stream.putLFloat(preset.mRotationSpeed);
    }

    stream.putBool(preset.mHasSnapToTarget);
    if (preset.mHasSnapToTarget) {
        stream.putBool(preset.mSnapToTarget);
    }

    stream.putOptionalPresent(preset.mHasHorizontalRotationLimit);
    if (preset.mHasHorizontalRotationLimit) {
        stream.putVector2f(preset.mHorizontalRotationLimit);
    }

    stream.putOptionalPresent(preset.mHasVerticalRotationLimit);
    if (preset.mHasVerticalRotationLimit) {
        stream.putVector2f(preset.mVerticalRotationLimit);
    }

    stream.putBool(preset.mHasContinueTargeting);
    if (preset.mHasContinueTargeting) {
        stream.putBool(preset.mContinueTargeting);
    }

    stream.putOptionalPresent(preset.mHasBlockListeningRadius);
    if (preset.mHasBlockListeningRadius) {
        stream.putLFloat(preset.mBlockListeningRadius);
    }

    stream.putOptionalPresent(preset.mHasViewOffset);
    if (preset.mHasViewOffset) {
        stream.putVector2f(preset.mViewOffset);
    }

    stream.putOptionalPresent(preset.mHasActorOffset);
    if (preset.mHasActorOffset) {
        stream.putVector3f(preset.mActorOffset);
    }

    stream.putOptionalPresent(preset.mHasRadius);
    if (preset.mHasRadius) {
        stream.putLFloat(preset.mRadius);
    }

    stream.putOptionalPresent(preset.mHasMinYawLimit);
    if (preset.mHasMinYawLimit) {
        stream.putLFloat(preset.mMinYawLimit);
    }

    stream.putOptionalPresent(preset.mHasMaxYawLimit);
    if (preset.mHasMaxYawLimit) {
        stream.putLFloat(preset.mMaxYawLimit);
    }

    stream.putOptionalPresent(preset.mHasListener);
    if (preset.mHasListener) {
        stream.putByte((unsigned char) preset.mListener);
    }

    stream.putBool(preset.mHasPlayEffect);
    if (preset.mHasPlayEffect) {
        stream.putBool(preset.mPlayEffect);
    }

    stream.putOptionalPresent(preset.mHasAimAssistPreset);
    if (preset.mHasAimAssistPreset) {
        writeAimAssistPreset(stream, context, preset.mAimAssistPreset);
    }

    stream.putOptionalPresent(preset.mHasControlScheme);
    if (preset.mHasControlScheme) {
        stream.putByte((unsigned char) preset.mControlScheme);
    }

    if (!context.getCapabilities().mCameraStartingRotation)
        return;

    stream.putBool(preset.mApplyInheritedStartingRotation);

    stream.putOptionalPresent(preset.mHasStartingRotation);
    if (preset.mHasStartingRotation) {
        stream.putVector2f(preset.mStartingRotation);
    }
}

CameraPreset CameraCodec::readPreset(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    CameraPreset preset;
    preset.mIdentifier = stream.getString();
    preset.mParentPreset = stream.getString();

    bool hasX = stream.getOptionalPresent();
    float x = hasX ? stream.getLFloat() : 0.0f;
    bool hasY = stream.getOptionalPresent();
    float y = hasY ? stream.getLFloat() : 0.0f;
    bool hasZ = stream.getOptionalPresent();
    float z = hasZ ? stream.getLFloat() : 0.0f;
    preset.mHasPos = hasX && hasY && hasZ;
    preset.mHasPosX = hasX;
    preset.mHasPosY = hasY;
    preset.mHasPosZ = hasZ;
    preset.mPos = Vector3f(x, y, z);

    preset.mHasPitch = stream.getOptionalPresent();
    if (preset.mHasPitch) {
        preset.mPitch = stream.getLFloat();
    }

    preset.mHasYaw = stream.getOptionalPresent();
    if (preset.mHasYaw) {
        preset.mYaw = stream.getLFloat();
    }

    preset.mHasRotationSpeed = stream.getOptionalPresent();
    if (preset.mHasRotationSpeed) {
        preset.mRotationSpeed = stream.getLFloat();
    }

    preset.mHasSnapToTarget = stream.getBool();
    if (preset.mHasSnapToTarget) {
        preset.mSnapToTarget = stream.getBool();
    }

    preset.mHasHorizontalRotationLimit = stream.getOptionalPresent();
    if (preset.mHasHorizontalRotationLimit) {
        preset.mHorizontalRotationLimit = stream.getVector2f();
    }

    preset.mHasVerticalRotationLimit = stream.getOptionalPresent();
    if (preset.mHasVerticalRotationLimit) {
        preset.mVerticalRotationLimit = stream.getVector2f();
    }

    preset.mHasContinueTargeting = stream.getBool();
    if (preset.mHasContinueTargeting) {
        preset.mContinueTargeting = stream.getBool();
    }

    preset.mHasBlockListeningRadius = stream.getOptionalPresent();
    if (preset.mHasBlockListeningRadius) {
        preset.mBlockListeningRadius = stream.getLFloat();
    }

    preset.mHasViewOffset = stream.getOptionalPresent();
    if (preset.mHasViewOffset) {
        preset.mViewOffset = stream.getVector2f();
    }

    preset.mHasActorOffset = stream.getOptionalPresent();
    if (preset.mHasActorOffset) {
        preset.mActorOffset = stream.getVector3f();
    }

    preset.mHasRadius = stream.getOptionalPresent();
    if (preset.mHasRadius) {
        preset.mRadius = stream.getLFloat();
    }

    preset.mHasMinYawLimit = stream.getOptionalPresent();
    if (preset.mHasMinYawLimit) {
        preset.mMinYawLimit = stream.getLFloat();
    }

    preset.mHasMaxYawLimit = stream.getOptionalPresent();
    if (preset.mHasMaxYawLimit) {
        preset.mMaxYawLimit = stream.getLFloat();
    }

    preset.mHasListener = stream.getOptionalPresent();
    if (preset.mHasListener) {
        preset.mListener = (CameraAudioListener) stream.getByte();
    }

    preset.mHasPlayEffect = stream.getBool();
    if (preset.mHasPlayEffect) {
        preset.mPlayEffect = stream.getBool();
    }

    preset.mHasAimAssistPreset = stream.getOptionalPresent();
    if (preset.mHasAimAssistPreset) {
        preset.mAimAssistPreset = readAimAssistPreset(stream, context);
    }

    preset.mHasControlScheme = stream.getOptionalPresent();
    if (preset.mHasControlScheme) {
        preset.mControlScheme = (ControlScheme) stream.getByte();
    }

    if (!context.getCapabilities().mCameraStartingRotation)
        return preset;

    preset.mApplyInheritedStartingRotation = stream.getBool();

    preset.mHasStartingRotation = stream.getOptionalPresent();
    if (preset.mHasStartingRotation) {
        preset.mStartingRotation = stream.getVector2f();
    }

    return preset;
}
