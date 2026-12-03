#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Protocol/SkinCodec.h"

#include <stdexcept>

static void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

int main() {
    BlockDefinitionRegistry blocks;
    ItemDefinitionRegistry items;
    PacketCodecContext context(blocks, items);

    PlayerSkinPacket packet;
    packet.mSkin.mTrusted = true;
    packet.mTrustedSkin = true;
    packet.mNewSkinName = "new";
    packet.mOldSkinName = "old";

    BinaryStream serverUpdate;
    packet.write(serverUpdate, context);
    ReadOnlyBinaryStream serverReader(serverUpdate.getBuffer());
    serverReader.getUuid();
    check(SkinCodec::readSkin(serverReader).mTrusted, "server update lost the skin trust state");
    check(serverReader.getString() == "new" && serverReader.getString() == "old",
          "server update lost its skin names");
    check(serverReader.getBool() && serverReader.feof(), "server update lost the trailing trust flag");

    packet.mClientAuthored = true;
    BinaryStream clientUpdate;
    packet.write(clientUpdate, context);
    check(clientUpdate.getBuffer().size() + 5 == serverUpdate.getBuffer().size(),
          "client update must omit the trailing bool and write an empty trust string");
    ReadOnlyBinaryStream clientReader(clientUpdate.getBuffer());
    packet.read(clientReader, context);
    check(!packet.mSkin.mTrusted && !packet.mTrustedSkin && clientReader.feof(),
          "client update must not assert trust or carry trailing bytes");
}
