#include "Server/PropertiesSettings.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    PropertiesSettings settings(const std::filesystem::path &directory, const std::string &contents) {
        const auto path = directory / "test.properties";
        std::ofstream(path) << contents;
        return PropertiesSettings(path.string());
    }

    void checkDefaults() {
        PropertiesSettings defaults;
        require(defaults.getPluginResourcePacksRequired(), "plugin packs are optional by default");
        require(defaults.getSignalingCertificate().empty(), "a certificate is set by default");
        require(defaults.getSignalingPrivateKey().empty(), "a private key is set by default");
        require(defaults.getSignalingExtraPort() == 0, "an extra signaling port is open by default");
        require(defaults.getAllowLanWithoutIdentity(), "a player joining from the LAN worlds list is refused by default");

        const std::string generated = PropertiesSettings::getDefaultContents();
        require(generated.find("signaling-certificate=\n") != std::string::npos,
                "generated properties omit signaling-certificate");
        require(generated.find("signaling-private-key=\n") != std::string::npos,
                "generated properties omit signaling-private-key");
        require(generated.find("signaling-extra-port=0\n") != std::string::npos,
                "generated properties omit signaling-extra-port");
        require(generated.find("allow-lan-without-identity=true\n") != std::string::npos,
                "generated properties do not allow LAN joins without an identity");

        require(!defaults.getProxyMode() && defaults.getTrustedProxies().empty(), "a proxy is trusted by default");
        require(generated.find("proxy-mode=false\n") != std::string::npos
                        && generated.find("trusted-proxies=\n") != std::string::npos,
                "generated properties omit the proxy settings");

        require(defaults.getSignalingAcmeDomain().empty(), "ACME is on by default");
        require(defaults.getSignalingAcmeDirectory() == "https://acme-v02.api.letsencrypt.org/directory",
                "the ACME directory is not the production one by default");
        require(defaults.getSignalingAcmeChallenge() == "tls-alpn-01", "the default challenge is not tls-alpn-01");
        require(generated.find("signaling-acme-domain=\n") != std::string::npos
                        && generated.find("signaling-acme-email=\n") != std::string::npos
                        && generated.find("signaling-acme-challenge=tls-alpn-01\n") != std::string::npos,
                "generated properties omit the ACME settings");
    }

    // the first start and the setup wizard write the same file: a description over each setting, no former name
    void checkContents(const std::filesystem::path &directory) {
        for (const PropertyDefinition &definition: PropertiesSettings::getDefinitions())
            if (definition.mDescription == nullptr || definition.mDescription[0] == '\0')
                throw std::runtime_error(std::string("no description for ") + definition.mKey);

        const std::string contents = PropertiesSettings::getContents({{"max-players", "42"}, {"simulation", "true"}});
        require(contents.find("\nmax-players=42\n") != std::string::npos, "a chosen value was not written");
        require(contents.find("\nview-distance=32\n") != std::string::npos, "a setting left alone lost its default");
        require(contents.find("\nsimulation=") == std::string::npos, "a former name was written");

        const PropertiesSettings read = settings(directory, contents);
        require(read.getMaxPlayers() == 42, "the written file is not read back");
        require(read.getInvalidProperties().empty(), "the written file has values the server refuses");
    }

    std::string textOf(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    // a setting that changed name keeps its value, and the file is written with the new one
    void checkRenamed(const std::filesystem::path &directory) {
        const auto file = directory / "test.properties";
        const PropertiesSettings old = settings(directory, "max-players=42\n"
                                                           "# Falcon only, experimental: on, the others see\n"
                                                           "experimental-predicted-knockback=true\n"
                                                           "# mine\n"
                                                           "experimental-predicted-knockback-max-ping = 300\n"
                                                           "view-distance=16\n");
        require(old.getPredictedKnockback() && old.getPredictedKnockbackMaxPing() == 300, "a former name lost its value");
        const std::string written = textOf(file);
        require(written.find("experimental") == std::string::npos, "a former name stayed in the file");
        require(written.starts_with("max-players=42\n# Falcon only: on,")
                        && written.ends_with("\npredicted-knockback=true\n# mine\npredicted-knockback-max-ping= 300\n"
                                             "view-distance=16\n"),
                "the rest of the file was not kept");
        const PropertiesSettings again(file.string());
        require(again.getPredictedKnockback() && again.getPredictedKnockbackMaxPing() == 300
                        && textOf(file) == written,
                "a renamed file does not read the same");

        const PropertiesSettings both = settings(directory, "experimental-predicted-knockback=true\n"
                                                            "predicted-knockback=false\n");
        require(!both.getPredictedKnockback() && textOf(file) == "predicted-knockback=false\n",
                "the former name won over the new one");
    }

    // a file from an older build gets the settings it lacks, and nothing of it changes
    void checkMissing(const std::filesystem::path &directory) {
        const auto file = directory / "test.properties";
        const std::string mine = "# mine\nmax-players = 42\nmy-own=kept\nserver-authoritative-movement-strict=true";
        PropertiesSettings old = settings(directory, mine);
        const std::vector<std::string> added = old.addMissingProperties();
        const auto wasAdded = [](const std::vector<std::string> &keys, const std::string &key) {
            return std::find(keys.begin(), keys.end(), key) != keys.end();
        };
        require(wasAdded(added, "spawn-protection-center") && !wasAdded(added, "max-players"),
                "the wrong settings were added");
        const std::string written = textOf(file);
        require(written.starts_with(mine + "\n# "), "the lines already there changed");
        require(written.find("\nspawn-protection-center=block\n") != std::string::npos, "a missing setting was not written");
        require(written.find("\nmax-players=") == std::string::npos, "a setting already there was written again");
        require(written.find("\nsimulation=") == std::string::npos, "a former name was added");

        PropertiesSettings again(file.string());
        require(again.getMaxPlayers() == 42 && again.getMovementSimulation() && again.getInvalidProperties().empty(),
                "the completed file does not read as the old one");
        require(again.addMissingProperties().empty() && textOf(file) == written, "a complete file was written again");

        PropertiesSettings named = settings(directory, "simulation=true\n"
                                                       "server-authoritative-block-breaking-pick-range-scalar=2.5\n");
        const std::vector<std::string> others = named.addMissingProperties();
        require(!wasAdded(others, "movement-simulation")
                        && !wasAdded(others, "server-authoritative-block-breaking-range-scalar"),
                "a setting written under its other name was added");

        PropertiesSettings generated = settings(directory, PropertiesSettings::getDefaultContents());
        require(generated.addMissingProperties().empty(), "a generated file lacks a setting");
    }

    void checkValues(const std::filesystem::path &directory) {
        require(!settings(directory, "plugin-resource-packs-required=false\n").getPluginResourcePacksRequired(),
                "plugin packs cannot be made optional");
        auto configured = settings(directory, "signaling-certificate=certs/fullchain.pem\n"
                                              "signaling-private-key=/etc/falcon/privkey.pem\n"
                                              "signaling-extra-port=443\n");
        require(configured.getSignalingCertificate() == "certs/fullchain.pem", "certificate path differs");
        require(configured.getSignalingPrivateKey() == "/etc/falcon/privkey.pem", "private key path differs");
        require(configured.getSignalingExtraPort() == 443, "extra signaling port differs");
        require(configured.getInvalidProperties().empty(), "valid signaling settings were reported");

        auto proxied = settings(directory, "proxy-mode=true\ntrusted-proxies= 192.0.2.10 ,,fd00::5\n");
        require(proxied.getProxyMode()
                        && proxied.getTrustedProxies() == std::vector<std::string>{"192.0.2.10", "fd00::5"},
                "the proxy settings differ");

        const std::string staging = "https://acme-staging-v02.api.letsencrypt.org/directory";
        auto issuing = settings(directory, "signaling-acme-domain=play.example.org\n"
                                           "signaling-acme-email=ops@example.org\n"
                                           "signaling-acme-directory="
                                                   + staging
                                                   + "\n"
                                                     "signaling-acme-challenge=http-01\n");
        require(issuing.getSignalingAcmeDomain() == "play.example.org"
                        && issuing.getSignalingAcmeEmail() == "ops@example.org",
                "ACME domain or email differs");
        require(issuing.getSignalingAcmeDirectory() == staging, "the staging directory was not kept");
        require(issuing.getSignalingAcmeChallenge() == "http-01" && issuing.getInvalidProperties().empty(),
                "http-01 was not accepted");

        auto dns = settings(directory, "signaling-acme-challenge=dns-01\n");
        require(dns.getSignalingAcmeChallenge() == "tls-alpn-01" && dns.getInvalidProperties().size() == 1,
                "an unsupported challenge was accepted");

        for (const std::string value: {"-1", "65536", "https", "4.43"}) {
            auto invalid = settings(directory, "signaling-extra-port=" + value + "\n");
            require(invalid.getSignalingExtraPort() == 0, "an invalid extra port did not fall back to none");
            require(invalid.getInvalidProperties().size() == 1, "an invalid extra port was not reported");
        }
    }
}

int main() {
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-signaling-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        checkDefaults();
        checkContents(directory);
        checkRenamed(directory);
        checkMissing(directory);
        checkValues(directory);
    } catch (const std::exception &error) {
        std::clog << "Signaling properties regression failed: " << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
