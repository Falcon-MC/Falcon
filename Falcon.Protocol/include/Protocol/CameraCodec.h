#pragma once

#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Types/CameraTypes.h"

#include <cstdint>
#include <string>

class CameraCodec {
public:
    // the game numbers and names its easings in its own order, not CameraEase's
    static uint8_t easeId(CameraEase ease);

    static CameraEase easeFromId(uint32_t id);

    static const char *easeName(CameraEase ease);

    static CameraEase easeFromName(const std::string &name);

    static void writeEase(BinaryStream &stream, const CameraEaseData &ease);

    static CameraEaseData readEase(ReadOnlyBinaryStream &stream);

    static void writeSetInstruction(BinaryStream &stream, const CameraSetInstruction &instruction);

    static CameraSetInstruction readSetInstruction(ReadOnlyBinaryStream &stream);

    static void writeFadeInstruction(BinaryStream &stream, const CameraFadeInstruction &instruction);

    static CameraFadeInstruction readFadeInstruction(ReadOnlyBinaryStream &stream);

    static void writeSplineInstruction(BinaryStream &stream, const CameraSplineInstruction &instruction);

    static CameraSplineInstruction readSplineInstruction(ReadOnlyBinaryStream &stream);

    static void writeAimAssistPreset(BinaryStream &stream, const PacketCodecContext &context,
                                     const CameraAimAssistPreset &preset);

    static CameraAimAssistPreset readAimAssistPreset(ReadOnlyBinaryStream &stream, const PacketCodecContext &context);

    static void writePreset(BinaryStream &stream, const PacketCodecContext &context, const CameraPreset &preset);

    static CameraPreset readPreset(ReadOnlyBinaryStream &stream, const PacketCodecContext &context);
};
