#include "Core/NBT/Tag.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginServices.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/ConnectionRequest.h"
#include "Network/LoginChainVerifier.h"
#include "Network/NetworkIdentifier.h"
#include "Network/ProxyLogin.h"
#include "Network/NetherNet/NetherNetDescription.h"
#include "Network/NetherNet/NetherNetIdentity.h"
#include "Server/BanList.h"
#include "Server/OpList.h"
#include "World/Level/Storage/PlayerDataProvider.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::filesystem::path scratch() {
        const std::filesystem::path directory = std::filesystem::temp_directory_path() / "falcon-account-binding";
        std::filesystem::remove_all(directory);
        std::filesystem::create_directories(directory);
        return directory;
    }

    void transportIdentityMatchesLoginKey() {
        nethernet::Identity client;
        nethernet::Identity other;
        require(client.generate("example.test") && other.generate("example.test"), "could not create test identities");
        const auto publicKey = [](const nethernet::Identity &identity) {
            return ConnectionRequest::findJsonString(ConnectionRequest::readJwtPayload(identity.getToken()), "cpk");
        };
        const std::string fingerprints = "a=fingerprint:sha-256 11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:"
                                         "11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00\r\n";
        nethernet::IdentityData assertion;
        assertion.mIdpDomain = "example.test";
        assertion.mIdpProtocol = "default";
        assertion.mAssertionToken = client.getToken();
        assertion.mAssertionFingerprints = client.signDetached(nethernet::Description::generateFingerprintsPayload(
                nethernet::Description::parseFingerprints(fingerprints)));
        const std::string offer = fingerprints + "a=identity:" + nethernet::Description::encodeIdentity(assertion);
        require(LoginChainVerifier::verifiesTransportOffer(offer, publicKey(client)), "account signature was lost");
        require(!LoginChainVerifier::verifiesTransportOffer(offer, publicKey(other)),
                "a different account key was accepted");
        require(!LoginChainVerifier::verifiesTransportOffer(fingerprints, publicKey(client)),
                "an unsigned transport was treated as account-bound");

        // the transport keeps the last fingerprint of the first media section: the signed one must be that one
        const std::string media = "m=application 9 UDP/DTLS/SCTP webrtc-datachannel\r\n";
        const std::string otherFingerprint = "a=fingerprint:sha-256 FF:EE:DD:CC:BB:AA:99:88:77:66:55:44:33:22:11:00:"
                                             "FF:EE:DD:CC:BB:AA:99:88:77:66:55:44:33:22:11:00\r\n";
        const std::string identity = "a=identity:" + nethernet::Description::encodeIdentity(assertion) + "\r\n";
        require(LoginChainVerifier::verifiesTransportOffer(media + fingerprints + identity, publicKey(client)),
                "a media-level fingerprint lost its account signature");
        require(!LoginChainVerifier::verifiesTransportOffer(media + fingerprints + otherFingerprint + identity,
                                                              publicKey(client)),
                "a signature for one certificate vouched for another");
    }

    void onlyListedProxiesAreTrusted() {
        const auto seenAt = [](const std::string &address) {
            NetworkIdentifier id("1234567890", 7);
            id.setRemoteAddress(address);
            return id;
        };
        const std::vector<std::string> proxies{"192.0.2.10", "FD00:0::5"};
        for (const std::string address: {"192.0.2.10", "::ffff:192.0.2.10", "fd00::5"})
            require(ProxyLogin::isTrusted(proxies, seenAt(address)), "a configured proxy is a stranger");
        for (const std::string address: {"192.0.2.1", "192.0.2.100", "192.0.2.10.example", "example.test", ""})
            require(!ProxyLogin::isTrusted(proxies, seenAt(address)), "a stranger passed as the proxy");
        require(!ProxyLogin::isTrusted({}, seenAt("127.0.0.1"))
                        && !ProxyLogin::isTrusted({"", "example.test"}, seenAt(""))
                        && !ProxyLogin::isTrusted({"example.test"}, seenAt("example.test")),
                "a server without proxies trusts one");

        const RakNet::RakNetGUID guid(42);
        require(ProxyLogin::isTrusted(proxies, NetworkIdentifier(guid, RakNet::SystemAddress("192.0.2.10", 19132))),
                "a configured proxy is a stranger over RakNet");

        // the peer picks its network id
        NetworkIdentifier named("192.0.2.10", 7);
        require(!ProxyLogin::isTrusted(proxies, named), "a network id written as the proxy's address passed as it");
        named.setRemoteAddress("192.0.2.1");
        require(!ProxyLogin::isTrusted(proxies, named), "a network id hid the address of the connection");
    }

    void aPluginReadsTheLoginsOfTheProxy() {
        const std::string clientData = R"({"Proxy":{"Ip":"203.0.113.7"}})";
        const std::string account = "2535400000000001";
        PluginServices services;
        require(ProxyLogin::read(clientData, account, services).mAddress.empty(), "nobody read the login");

        struct Reader {
            std::string mRequest;
            std::string mAnswer;
        } reader;
        LoadedPlugin plugin;
        plugin.mEnabled = true;
        require(services.registerService(plugin, ProxyLogin::READER_SERVICE,
                                         [](const char *request, void *userData) {
                                             Reader &self = *static_cast<Reader *>(userData);
                                             self.mRequest = request;
                                             return self.mAnswer.c_str();
                                         }, &reader),
                "a plugin could not read the logins");
        const auto answered = [&](const std::string &answer, const std::string &token = std::string()) {
            reader.mAnswer = answer;
            return ProxyLogin::read(clientData, token, services);
        };

        const ProxyLogin login = answered("203.0.113.7\n" + account, account);
        require(reader.mRequest == account + "\n" + clientData, "the plugin did not get the login");
        require(login.mAddress == "203.0.113.7" && login.mXuid == account, "the answer was lost");
        for (const std::string token: {"", "0", "1\n{}"}) {
            answered("", token);
            require(reader.mRequest == "\n" + clientData, "the token wrote into the client data");
        }

        require(answered("::ffff:203.0.113.7").mAddress == "203.0.113.7"
                        && answered("2001:DB8:0:0:0:0:0:1").mAddress == "2001:db8::1"
                        && answered("fe80:0:0:0:0:0:0:1%eth0").mAddress == "fe80::1",
                "an address escapes the ban of its other form");
        for (const std::string text:
             {"", "\n2535400000000001", "localhost", "203.0.113", "203.0.113.7:19132", "203.0.113.7 "})
            require(answered(text).mAddress.empty(), "a text that is no address passed as one");
        require(answered("203.0.113.7").mXuid.empty(), "no account became one");
        for (const std::string xuid: {"", "0", "abc", "../1", "-5", "253540000000000100000", "2535400000000001\n"})
            require(answered("203.0.113.7\n" + xuid).mXuid.empty(), "a text that is no account passed as one");

        services.removePlugin(plugin);
        require(answered("203.0.113.7\n" + account).mAddress.empty(), "a removed plugin still reads");
    }

    void rakNetEndpointIsPartOfSessionIdentity() {
        const RakNet::RakNetGUID guid(42);
        const NetworkIdentifier first(guid, RakNet::SystemAddress("127.0.0.1", 19132));
        const NetworkIdentifier same(guid, RakNet::SystemAddress("127.0.0.1", 19132));
        const NetworkIdentifier otherPort(guid, RakNet::SystemAddress("127.0.0.1", 19133));
        const NetworkIdentifier otherAddress(guid, RakNet::SystemAddress("127.0.0.2", 19132));
        const std::unordered_set<NetworkIdentifier, NetworkIdentifier::Hasher> sessions{first, otherPort, otherAddress};
        require(sessions.size() == 3 && sessions.count(same) == 1, "RakNet sessions were not keyed by endpoint");
    }

    void operatorsFollowTheAccount(const std::filesystem::path &directory) {
        const std::string path = (directory / "ops.txt").string();
        {
            std::ofstream file(path);
            file << "Steve\n";
        }

        OpList ops(path);
        require(!ops.isOp("1001") && !ops.isOp(""), "a name-only entry granted operator");
        ops.addOp("Steve", "1001");
        require(ops.isOp("1001"), "the recorded account lost its rank");
        require(!ops.isOp("2002") && !ops.isOp(""), "another session inherited the rank");
        ops.addOp("Steve", "");
        require(ops.isOp("1001"), "a transient operator grant cleared the verified account");

        OpList reloaded(path);
        require(reloaded.isOp("1001") && !reloaded.isOp("2002"),
                "the recorded account did not survive a reload");
        reloaded.removeOp("Renamed", "1001");
        require(!reloaded.isOp("1001"), "revoking a renamed account left its rank active");
    }

    // the setup wizard and a line typed by hand only know a name: the first verified account that has it takes it
    void operatorNamesWaitForTheirAccount(const std::filesystem::path &directory) {
        const std::string path = (directory / "ops.txt").string();
        {
            std::ofstream file(path);
            file << "Steve\nHost\t\thost\n";
        }

        OpList ops(path);
        ops.addOp("Alex");
        OpList reloaded(path);
        require(reloaded.getNameLevel("ALEX") == CommandPermission::GameDirectors, "a name alone was not kept");
        require(reloaded.getNameLevel("Host") == CommandPermission::Host, "a name alone lost its rank");

        reloaded.bindXuid("Steve", "");
        require(reloaded.getNameLevel("Steve") == CommandPermission::GameDirectors,
                "a player without an account took the line");
        reloaded.bindXuid("Steve", "1001");
        reloaded.bindXuid("Steve", "2002");
        reloaded.bindXuid("Nobody", "3003");
        OpList bound(path);
        require(bound.isOp("1001") && !bound.isOp("2002") && !bound.isOp("3003"),
                "the line did not go to the first account that came with its name");
        require(bound.getNameLevel("Steve") == CommandPermission::Any, "the name still opens the line of an account");

        // one line for an account, whatever its name was
        bound.addOp("Renamed", "1001", CommandPermission::Admin);
        require(bound.getLevel("1001") == CommandPermission::Admin && bound.getNames().size() == 3,
                "a renamed account kept its old line");

        bound.removeOp("Renamed", "");
        require(bound.isOp("1001"), "a player without an account revoked one");
        bound.removeOp("Alex", "4004");
        require(bound.getNameLevel("Alex") == CommandPermission::Any, "the line of a name alone was not removed");
        bound.removeOp("Renamed");
        require(!bound.isOp("1001"), "revoking a name left its account an operator");
    }

    void operatorsCarryTheirRank(const std::filesystem::path &directory) {
        const std::string path = (directory / "ops.txt").string();
        {
            std::ofstream file(path);
            file << "Steve\t1001\tadmin\nAlex\t1002\tgibberish\nNobody\t\thost\n";
        }

        OpList ops(path);
        require(ops.getLevel("1001") == CommandPermission::Admin,
                "an admin entry lost its rank");
        // an unknown rank name reads as the file default
        require(ops.getLevel("1002") == CommandPermission::GameDirectors,
                "an unreadable rank did not fall back to the default");

        ops.addOp("Steve", "1001", CommandPermission::Owner);
        OpList saved(path);
        require(saved.getLevel("1001") == CommandPermission::Owner,
                "a rank change did not survive the file round trip");
        require(saved.getLevel("1002") == CommandPermission::GameDirectors,
                "saving another operator rewrote unrelated lines");
        require(!saved.isOp("host") && !saved.isOp(""), "a rank without an account was read back as one");

        // the name moved to another account: the grant goes to whoever holds it now
        ops.addOp("Steve", "3003", CommandPermission::Admin);
        OpList moved(path);
        require(moved.getLevel("3003") == CommandPermission::Admin && !moved.isOp("1001"),
                "a grant did not replace the account on record");
    }

    void bansFollowTheAccount(const std::filesystem::path &directory) {
        const std::string path = (directory / "banned-players.json").string();
        BanList bans(path);
        bans.add("Griefer", "grief", "console");
        require(bans.find("griefer") != nullptr, "a banned name is not found");
        require(bans.find("Renamed", "3003") == nullptr, "an unrelated account is banned");

        bans.bindXuid("Griefer", "3003");
        require(bans.find("Renamed", "3003") != nullptr, "a renamed account escaped its ban");

        BanList reloaded(path);
        require(reloaded.find("Renamed", "3003") != nullptr, "the recorded account did not survive a reload");
        require(reloaded.remove("Griefer") && reloaded.find("Renamed", "3003") == nullptr,
                "a pardon left the account banned");
    }

    void playerNamesNeverLeaveTheDirectory(const std::filesystem::path &directory) {
        const std::filesystem::path players = directory / "players";
        PlayerDataProvider provider(players.string());

        Tag data = Tag::ofCompound();
        data.putInt("Marker", 7);

        require(!PlayerDataProvider::isSafeName("../escape"), "a traversal passed as a name");
        require(!PlayerDataProvider::isSafeName("a/b") && !PlayerDataProvider::isSafeName("a\\b")
                        && !PlayerDataProvider::isSafeName("a:b") && !PlayerDataProvider::isSafeName(""),
                "a path character passed as a name");
        require(!provider.saveData("../escape", data), "a traversal was saved");
        require(!std::filesystem::exists(directory / "escape.dat"), "a file was written outside the directory");

        Tag loaded;
        require(!provider.loadData("../escape", loaded) && !provider.hasData("../escape"), "a traversal was read");

        require(provider.saveData("Alex Smith", data), "an ordinary name was refused");
        require(provider.loadData("alex smith", loaded) && loaded.getInt("Marker") == 7,
                "an ordinary name did not load back");

        Tag first = Tag::ofCompound();
        first.putString(PlayerDataProvider::TAG_OWNER_XUID, "4004");
        first.putInt("Marker", 1);
        require(provider.saveData("Shared", first), "the first legacy account could not save");
        require(!provider.claimData("Shared", ""), "an unsigned login could access a legacy account file");
        require(provider.claimData("Renamed", "4004") && provider.loadPlayerData("Renamed", "4004", loaded)
                        && loaded.getInt("Marker") == 1,
                "a verified account lost its legacy save after renaming");
        require(!provider.loadPlayerData("Shared", "5005", loaded), "another account could read the first save");

        Tag second = Tag::ofCompound();
        second.putString(PlayerDataProvider::TAG_OWNER_XUID, "5005");
        second.putInt("Marker", 2);
        require(provider.claimData("Shared", "5005") && provider.savePlayerData("Shared", "5005", second),
                "a second account using the same name could not save");
        require(provider.saveData("Shared", data), "the offline save could not be written");
        require(provider.loadPlayerData("Shared", "", loaded) && loaded.getInt("Marker") == 7,
                "an offline session inherited an Xbox save");
        require(provider.loadPlayerData("Shared", "4004", loaded) && loaded.getInt("Marker") == 1,
                "the first account lost its save");
        require(provider.loadPlayerData("Renamed", "5005", loaded) && loaded.getInt("Marker") == 2,
                "the second account lost its save");
    }

    void compressedSavesAreIndependent(const std::filesystem::path &directory) {
        PlayerDataProvider provider((directory / "compression").string());
        Tag data = Tag::ofCompound();
        Tag loaded;
        const std::string first(32000, 'a');
        const std::string second(900, 'b');

        data.putString("Payload", first);
        require(provider.saveData("First", data), "the larger player save failed");
        data.putString("Payload", second);
        require(provider.saveData("Second", data), "the smaller player save failed");
        require(provider.loadData("First", loaded) && loaded.getString("Payload", "") == first,
                "the later save changed the first gzip stream");
        require(provider.loadData("Second", loaded) && loaded.getString("Payload", "") == second,
                "the second gzip stream depends on the first");
    }

    void largeSavesLoadBack(const std::filesystem::path &directory) {
        PlayerDataProvider provider((directory / "large").string());
        // more than the game has recipes to unlock
        const size_t recipeCount = 5000;
        Tag recipes = Tag::ofList(Tag::Type::String);
        for (size_t index = 0; index < recipeCount; ++index)
            recipes.addToList(Tag::ofString("minecraft:recipe_" + std::to_string(index)));
        const std::string text(65535, 'a');
        Tag data = Tag::ofCompound();
        data.putString(PlayerDataProvider::TAG_OWNER_XUID, "6006");
        data.put("Recipes", recipes);
        data.putString("Text", text);

        require(provider.claimData("Veteran", "6006") && provider.savePlayerData("Veteran", "6006", data),
                "the large player save failed");
        require(provider.claimData("Veteran", "6006"), "a large save locked its account out");
        Tag loaded;
        require(provider.loadPlayerData("Veteran", "6006", loaded), "the large save did not load");
        const Tag *restored = loaded.get("Recipes");
        require(restored != nullptr && restored->isList() && restored->getList().size() == recipeCount,
                "the large list came back short");
        require(loaded.getString("Text", "") == text, "the long text did not come back");
    }
}

int main() {
    try {
        const std::filesystem::path directory = scratch();
        transportIdentityMatchesLoginKey();
        onlyListedProxiesAreTrusted();
        aPluginReadsTheLoginsOfTheProxy();
        rakNetEndpointIsPartOfSessionIdentity();
        operatorsFollowTheAccount(directory);
        operatorNamesWaitForTheirAccount(directory);
        operatorsCarryTheirRank(directory);
        bansFollowTheAccount(directory);
        playerNamesNeverLeaveTheDirectory(directory);
        compressedSavesAreIndependent(directory);
        largeSavesLoadBack(directory);
        // a signed login is encrypted even with network-encryption off; an unsigned one follows the setting
        require(LoginHandler::requiresEncryption(false, true) && LoginHandler::requiresEncryption(true, false)
                        && LoginHandler::requiresEncryption(true, true) && !LoginHandler::requiresEncryption(false, false),
                "a signed login could skip the encryption handshake");
        std::filesystem::remove_all(directory);
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
