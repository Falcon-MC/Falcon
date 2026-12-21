#include "Network/Handler/BookHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/BookEditPacket.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::string repeat(const std::string &text, int count) {
        std::string result;
        for (int index = 0; index < count; ++index)
            result += text;
        return result;
    }
}

int main() {
    try {
        ServerNetworkHandler server("Book edit", "", 1);
        const NetworkIdentifier id;
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4107).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getInventory().setItem(0, server.createItemStack("minecraft:writable_book", 1));

        const auto write = [&](const std::string &text) {
            BookEditPacket packet;
            packet.mAction = BookEditPacket::Action::ReplacePage;
            packet.mInventorySlot = 0;
            packet.mPageNumber = 0;
            packet.mText = text;
            BookHandler::handleEdit(server, player, packet);
        };
        const auto firstPage = [&]() -> std::string {
            const Tag &tag = player.getInventory().getItem(0).mTag;
            const Tag *pages = tag.isCompound() ? tag.get("pages") : nullptr;
            require(pages != nullptr && pages->isList() && !pages->getList().empty(), "the book has no page");
            return pages->getList().front().getString("text");
        };

        // four bytes a character: the widest page a player can type
        const std::string widest = repeat("\xF0\x9F\x98\x80", 256);
        write(widest);
        require(firstPage() == widest, "a full page of wide characters was refused");
        write(repeat("a", 257));
        require(firstPage() == widest, "a page past the character limit was kept");
        write(repeat("\x80", 1025));
        require(firstPage() == widest, "bytes outside any character went past the page limit");

        std::cout << "book edit checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
