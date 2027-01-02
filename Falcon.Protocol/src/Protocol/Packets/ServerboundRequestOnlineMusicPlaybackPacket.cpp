#include "Protocol/Packets/ServerboundRequestOnlineMusicPlaybackPacket.h"

#include "Protocol/NetworkPacketHandler.h"

ServerboundRequestOnlineMusicPlaybackPacket::ServerboundRequestOnlineMusicPlaybackPacket() = default;

void ServerboundRequestOnlineMusicPlaybackPacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}
