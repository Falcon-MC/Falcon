#include "Protocol/Packets/CameraSplinePacket.h"

#include "Protocol/CameraCodec.h"
#include "Protocol/NetworkPacketHandler.h"

CameraSplinePacket::CameraSplinePacket() = default;

void CameraSplinePacket::write(BinaryStream &stream, const PacketCodecContext &context) const {
    stream.putArrayLength((uint32_t) mSplines.size());
    for (const CameraSplineDefinition &spline: mSplines) {
        // a spline definition, not a spline instruction: the type and easings go by name, an easing is optional
        const CameraSplineInstruction &instruction = spline.mInstruction;
        stream.putString(spline.mName);
        stream.putLFloat(instruction.mTotalTime);
        stream.putString(instruction.mType == CameraSplineType::Linear ? "linear" : "catmullrom");

        stream.putArrayLength((uint32_t) instruction.mCurve.size());
        for (const Vector3f &point: instruction.mCurve)
            stream.putVector3f(point);

        stream.putArrayLength((uint32_t) instruction.mProgressKeyFrames.size());
        for (const CameraSplineProgressOption &frame: instruction.mProgressKeyFrames) {
            stream.putLFloat(frame.mValue);
            stream.putLFloat(frame.mTime);
            stream.putOptionalPresent(true);
            stream.putString(CameraCodec::easeName(frame.mEase));
        }

        stream.putArrayLength((uint32_t) instruction.mRotationOption.size());
        for (const CameraSplineRotationOption &option: instruction.mRotationOption) {
            stream.putVector3f(option.mKeyFrameValues);
            stream.putLFloat(option.mKeyFrameTimes);
            stream.putOptionalPresent(true);
            stream.putString(CameraCodec::easeName(option.mEase));
        }
    }
}

void CameraSplinePacket::read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
    uint32_t length = stream.getArrayLength();
    mSplines.reserve(length);
    for (uint32_t i = 0; i < length; i++) {
        CameraSplineDefinition spline;
        CameraSplineInstruction &instruction = spline.mInstruction;
        spline.mName = stream.getString();
        instruction.mTotalTime = stream.getLFloat();
        instruction.mType = stream.getString() == "linear" ? CameraSplineType::Linear : CameraSplineType::CatmullRom;

        const uint32_t curveLength = stream.getArrayLength();
        instruction.mCurve.reserve(curveLength);
        for (uint32_t point = 0; point < curveLength; point++)
            instruction.mCurve.push_back(stream.getVector3f());

        // a key frame without an easing is linear
        const uint32_t progressLength = stream.getArrayLength();
        instruction.mProgressKeyFrames.reserve(progressLength);
        for (uint32_t index = 0; index < progressLength; index++) {
            CameraSplineProgressOption frame;
            frame.mValue = stream.getLFloat();
            frame.mTime = stream.getLFloat();
            if (stream.getOptionalPresent())
                frame.mEase = CameraCodec::easeFromName(stream.getString());
            instruction.mProgressKeyFrames.push_back(frame);
        }

        const uint32_t rotationLength = stream.getArrayLength();
        instruction.mRotationOption.reserve(rotationLength);
        for (uint32_t index = 0; index < rotationLength; index++) {
            CameraSplineRotationOption option;
            option.mKeyFrameValues = stream.getVector3f();
            option.mKeyFrameTimes = stream.getLFloat();
            if (stream.getOptionalPresent())
                option.mEase = CameraCodec::easeFromName(stream.getString());
            instruction.mRotationOption.push_back(option);
        }

        mSplines.push_back(std::move(spline));
    }
}

void CameraSplinePacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
