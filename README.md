<p align="center">
	<picture>
		<source media="(prefers-color-scheme: dark)" srcset=".github/logo-white.png">
		<img src=".github/logo.png" alt="Falcon" width="256">
	</picture>
	<br>
	<b>Minecraft: Bedrock Edition server software written from scratch in C++</b>
	<br>
	Not affiliated with Mojang AB.
</p>

<p align="center">
	<a href="https://falcon-mc.com"><img src="https://img.shields.io/badge/website-falcon--mc.com-2ea44f" alt="Website"></a>
	<a href="https://github.com/Falcon-MC/Falcon/actions/workflows/ci.yml"><img src="https://github.com/Falcon-MC/Falcon/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
	<img src="https://img.shields.io/badge/minecraft-v1.26.60%20(Bedrock)-56383E" alt="Minecraft">
	<img src="https://img.shields.io/badge/protocol-2225-blue" alt="Protocol">
	<img src="https://img.shields.io/badge/language-C%2B%2B20-00599C" alt="C++20">
	<img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey" alt="Platform">
</p>

## What is this?

Falcon is a Minecraft: Bedrock Edition server written from scratch in C++20. Protocol, world storage,
inventories, movement and gameplay are reimplemented by hand, with vanilla behavior as the reference.

- **Native** - one self-contained executable, no runtime to install
- **Vanilla worlds** - the game's world format, including worlds from before 0.9
- **Behavior packs** - custom content and the official JavaScript scripting API
- **Plugins** - WebAssembly, native C and Java

## Getting started

Download the build for your system from the [releases](https://github.com/Falcon-MC/Falcon/releases) and run it.
On the first start, a setup wizard writes `server.properties`.

Every setting is described on the [website](https://falcon-mc.com).

## Xbox Live broadcasting

Set `xbox-broadcast=true` in `server.properties` to run the Xbox Live broadcaster inside the
dedicated server. It is disabled by default. The first enabled start creates `broadcaster.json`.
Set `server.host` and `server.port` to the address players can reach, then restart. Falcon prints
a Microsoft sign-in code for each configured account and caches each account's token at its
configured path. New configurations use JSON-RPC signaling. Set `session.signaling` to
`"jsonrpc"` in an existing config for Bedrock 26.60 clients.

Players add a broadcasting account as a friend and join it from Minecraft's Friends tab.
The broadcaster transfers them to the configured destination. It supports existing standalone
broadcaster configurations, including multiple accounts, friend synchronization, and routes.
The `broadcaster status`, `broadcaster friends`,
`broadcaster reload`, and `broadcaster stop` commands are available in the server console.
Changes to accounts and the history path apply after a restart.

## Simulation settings

Set any of these properties to `false` in `server.properties` and restart Falcon. They all default to `true`.

| Property | What disabling it does |
| --- | --- |
| `enable-redstone` | Stops circuit propagation and power queries. Redstone blocks remain placeable, and manual switches still work locally. |
| `enable-mob-ai` | Stops mob sensors, AI goals, and pathfinding updates. Physics, lifecycle updates, and ridden controls still run. Some mobs have separate scripted or boss behaviour. |
| `enable-natural-spawning` | Skips ambient mob spawning in every world. Spawn eggs, commands, and spawner blocks still work. |

## Supported versions

Falcon speaks Minecraft **1.26.60** (protocol 2225). 1.26.52, 1.26.45 and 1.26.40 can join with
`any-version=true`.

## Plugins

| Runtime  | Use it for                                                    |
|----------|---------------------------------------------------------------|
| `wasm`   | New plugins, sandboxed, in any language with WIT bindings     |
| `native` | Raw performance through the C API                             |
| `java`   | Java plugins                                                  |

The API lives in [PluginAPI](https://github.com/Falcon-MC/PluginAPI), with a complete
[example](https://github.com/Falcon-MC/PluginAPI/tree/main/examples/wasm/HelloWasm).

## Privacy

To tell the game's client from unofficial ones, the server asks `api.falcon-mc.com` about each NetherNet
connection. It sends no player name, identifier or address. `allow-unofficial-clients=true` turns this off.
Telemetry is off unless you set `emit-server-telemetry=true`, and it names no server, world or player.

## Building

You need CMake 3.16+, a C++20 compiler, zlib and OpenSSL. On Windows, use MSYS2 UCRT64.

```
cmake -B build -G Ninja
cmake --build build
```

The base library, the protocol and the transport are built from [Falcon.Shared](Falcon.Shared),
[Falcon.Protocol](Falcon.Protocol) and [Falcon.Network](Falcon.Network). Game data lives in its own repositories
under
[Falcon-MC](https://github.com/Falcon-MC).

## Contributing

Pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) first, and report vulnerabilities as
[SECURITY.md](SECURITY.md) describes.

[![Contributors](https://contrib.rocks/image?repo=Falcon-MC/Falcon)](https://github.com/Falcon-MC/Falcon/graphs/contributors)

## License

Falcon is licensed under the [GNU LGPL v3.0](LICENSE), which supplements the [GNU GPL v3.0](COPYING).
Falcon is not affiliated with or approved by Mojang. All trademarks belong to their owners.
