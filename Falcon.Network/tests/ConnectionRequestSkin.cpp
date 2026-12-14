#include "Network/ConnectionRequest.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Network/Crypto/Jwt.h"
#include "Network/Crypto/KeyPair.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/Packets/LoginPacket.h"

#include <openssl/evp.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::string base64(const std::string &value) {
        std::vector<unsigned char> out(4 * ((value.size() + 2) / 3) + 1);
        const int length = EVP_EncodeBlock(out.data(), (const unsigned char *) value.data(), (int) value.size());
        return std::string((const char *) out.data(), (size_t) length);
    }

    void largeLoginSkin() {
        const auto key = KeyPair::generate();
        require(key != nullptr, "could not generate a test signing key");
        const std::string texture = base64(std::string(128 * 128 * 4, char(255)));
        const std::string cape = base64(std::string(64 * 32 * 4, char(255)));
        const std::string animation = "{\"ImageWidth\":128,\"ImageHeight\":128,\"Image\":\""
                                      + texture + "\",\"Type\":1,\"Frames\":1,\"AnimationExpression\":0}";
        std::string clientData = "{\"ThirdPartyName\":\"fixture\",\"SkinId\":\"animated\","
                                 "\"SkinImageWidth\":128,\"SkinImageHeight\":128,\"SkinData\":\""
                                 + texture + "\",\"CapeImageWidth\":64,\"CapeImageHeight\":32,"
                                 "\"CapeData\":\"" + cape + "\",\"AnimatedImageData\":[";
        const size_t animationCount = 12;
        clientData += animation;
        for (size_t i = 1; i < animationCount; ++i)
            clientData += "," + animation;
        clientData += "]}";

        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);
        LoginPacket written;
        written.mProtocolVersion = context.getCodec().getProtocolVersion();
        written.mAuthJwt = R"({"AuthenticationType":2})";
        written.mClientJwt = Jwt::sign(clientData, *key);
        require(written.mClientJwt.size() > EncodingSettings::getDefault().mMaxByteArraySize,
                "fixture did not exceed the general byte array limit");

        BinaryStream bytes;
        written.write(bytes, context);
        ReadOnlyBinaryStream input(bytes.getBuffer());
        LoginPacket packet;
        packet.read(input, context);
        require(input.feof() && packet.mAuthJwt == written.mAuthJwt
                        && packet.mClientJwt == written.mClientJwt,
                "the login lost appearance or authentication data");

        ConnectionRequest request;
        require(request.parse(packet.mAuthJwt, packet.mClientJwt), "could not parse the signed fixture");
        const SerializedSkin &skin = request.getSkin();
        require(skin.mSkinData.mWidth == 128 && skin.mSkinData.mData.size() == 128 * 128 * 4
                        && skin.mCapeData.mData.size() == 64 * 32 * 4
                        && skin.mAnimations.size() == animationCount,
                "the login lost the skin, cape or animation images");

        const auto readFails = [&context](const std::string &body) {
            ReadOnlyBinaryStream input(body);
            LoginPacket packet;
            try {
                packet.read(input, context);
            } catch (const BinaryDataException &) {
                return true;
            }
            return false;
        };
        require(readFails(bytes.getBuffer().substr(0, bytes.getBuffer().size() - 1)),
                "a truncated appearance was accepted");

        LoginPacket oversized = written;
        oversized.mAuthJwt.resize(EncodingSettings::getDefault().mMaxByteArraySize + 1);
        BinaryStream oversizedAuth;
        oversized.write(oversizedAuth, context);
        require(readFails(oversizedAuth.getBuffer()), "the authentication data exceeded its limit");

        oversized.mAuthJwt = written.mAuthJwt;
        oversized.mClientJwt.resize(4 * 1024 * 1024 + 1);
        BinaryStream oversizedAppearance;
        oversized.write(oversizedAppearance, context);
        require(readFails(oversizedAppearance.getBuffer()), "the login request exceeded its limit");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));

    int result = 0;
    try {
        const std::string clientData = "{\"SkinId\":\"fixture\",\"SkinImageWidth\":1,\"SkinImageHeight\":1,"
                                       "\"SkinData\":\"AAAA/w==\",\"ArmSize\":\"slim\",\"SkinColor\":\"#ffc89a7b\","
                                       "\"PersonaSkin\":true,\"OverrideSkin\":false,\"TrustedSkin\":true,"
                                       "\"ProfileHash\":\"fixture-hash\",\"PieceTintColors\":[{\"Colors\":"
                                       "[\"#ffa12722\",\"#FF2F1F0F\",\"#3aafd9\",\"#0\"],\"PieceType\":\"persona_eyes\"}]}";

        ConnectionRequest request;
        request.parse("", "e30." + base64(clientData) + ".");
        const SerializedSkin &skin = request.getSkin();

        require(skin.mColorArgb == (int32_t) 0xffc89a7bu, "skin colour lost");
        require(!skin.mArmsWide, "arm size lost");
        require(skin.mTintColors.size() == 1 && skin.mTintColors[0].mType == "eyes", "tint type lost");
        const std::vector<int32_t> expected = {(int32_t) 0xffa12722u, (int32_t) 0xff2f1f0fu, 0x003aafd9, 0};
        require(skin.mTintColors[0].mColors == expected, "tint colours lost");
        require(!skin.mOverridingPlayerAppearance, "override flag differs from the login");
        require(skin.mTrusted, "trusted flag differs from the login");
        require(!skin.mPrimaryUser, "primary user flag set");
        require(skin.mProfileHash == "fixture-hash", "profile hash lost");

        // an entry per "{}" would let a small compressed login allocate without bound
        std::string flood = "{\"SkinId\":\"flood\",\"SkinImageWidth\":1,\"SkinImageHeight\":1,"
                            "\"SkinData\":\"AAAA/w==\",\"AnimatedImageData\":[";
        for (int index = 0; index < 5000; index++)
            flood += "{},";
        flood += "{}],\"PersonaPieces\":[";
        for (int index = 0; index < 5000; index++)
            flood += "{},";
        flood += "{}]}";

        ConnectionRequest flooded;
        flooded.parse("", "e30." + base64(flood) + ".");
        require(flooded.getSkin().mAnimations.size() == 32 && flooded.getSkin().mPersonaPieces.size() == 128,
                "a login filled the skin with unbounded entries");

        largeLoginSkin();
        LOG_INFO(LogAreaID::Network, "Login skin tests passed");
    } catch (const std::exception &error) {
        LOG_ERROR(LogAreaID::Network, "Login skin test failed: %s", error.what());
        result = 1;
    }

    // the log endpoints write from a worker thread, so the result must be drained before the process exits
    BedrockLog::flush();
    return result;
}
