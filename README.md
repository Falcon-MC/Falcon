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
	<img src="https://img.shields.io/badge/minecraft-v1.26.70%20(Bedrock)-56383E" alt="Minecraft">
	<img src="https://img.shields.io/badge/protocol-2259-blue" alt="Protocol">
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

## Simulation settings

Set any of these properties to `false` in `server.properties` and restart Falcon. They all default to `true`.

| Property | What disabling it does |
| --- | --- |
| `enable-redstone` | Stops circuit propagation and power queries. Redstone blocks remain placeable, and manual switches still work locally. |
| `enable-mob-ai` | Stops mob sensors, AI goals, and pathfinding updates. Physics, lifecycle updates, and ridden controls still run. Some mobs have separate scripted or boss behaviour. |
| `enable-natural-spawning` | Skips ambient mob spawning in every world. Spawn eggs, commands, and spawner blocks still work. |
| `enable-nether` | The Nether of every world is never loaded, generated, ticked or saved, and nothing can go there: nether portals still light but lead nowhere, and `/execute in nether` and scripts can't reach it. A player saved in the Nether comes back at the world spawn, and its data stays on disk for when it is turned back on. |
| `enable-end` | The End of every world is never loaded, generated, ticked or saved, and nothing can go there: end portals still open but lead nowhere, and `/execute in the_end` and scripts can't reach it. A player saved in the End comes back at the world spawn, and its data stays on disk for when it is turned back on. |

## Silent food in behavior packs

Set `"falcon:silent": true` inside a custom item's `minecraft:food` component to suppress eating sounds,
food particles and the final burp on Falcon. The option defaults to `false`. Nutrition, item use events
and sculk vibrations stay unchanged.

```json
{
    "minecraft:food": {
        "nutrition": 2,
        "falcon:silent": true
    }
}
```

## Supported versions

Falcon speaks Minecraft **1.26.70** (protocol 2259). 1.26.60, 1.26.52, 1.26.45 and 1.26.40 can join with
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
