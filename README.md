<p align="center">
	<picture>
		<source media="(prefers-color-scheme: dark)" srcset=".github/logo-white.png">
		<img src=".github/logo.png" alt="Falcon" width="256">
	</picture>
	<br>
	<b>Minecraft: Bedrock Edition server software written from scratch in C++</b>
</p>

<p align="center">
	<a href="https://github.com/Falcon-MC/Falcon/releases/latest"><img src="https://img.shields.io/github/v/release/Falcon-MC/Falcon?label=release" alt="Latest release"></a>
	<a href="https://github.com/Falcon-MC/Falcon/actions/workflows/ci.yml"><img src="https://github.com/Falcon-MC/Falcon/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
	<a href="https://falcon-mc.com/docs/"><img src="https://img.shields.io/badge/docs-falcon--mc.com-2ea44f" alt="Documentation"></a>
	<a href="https://discord.gg/KZb6YxSHkb"><img src="https://img.shields.io/badge/chat-Discord-5865F2" alt="Discord"></a>
</p>

Falcon is a Bedrock server you run yourself, as a single executable on Windows, Linux or macOS. The protocol,
world storage and gameplay are all written in this project, with the vanilla game as the reference.

It opens vanilla worlds as they are, runs behavior packs and their scripts, and takes plugins written in
WebAssembly, C++ or Java.

**Minecraft version:** 1.26.70

## Getting started

Download Falcon from the [releases](https://github.com/Falcon-MC/Falcon/releases/latest) and run it. A wizard sets
up the server on the first start.

Settings, commands, plugins and behavior packs are covered in the [documentation](https://falcon-mc.com/docs/).

## Building

```
git clone https://github.com/Falcon-MC/Falcon.git
cd Falcon
./build.sh
```

On Windows, run `build.bat` instead. The tools you need are listed in [CONTRIBUTING.md](CONTRIBUTING.md).

## Privacy

By default, Falcon asks `api.falcon-mc.com` whether a connecting client is the real game. It sends no player name,
identifier or address. The [privacy page](https://falcon-mc.com/docs/privacy.html) lists what is sent and how to turn
it off.

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a pull request, and report vulnerabilities as described in
[SECURITY.md](SECURITY.md).

## License

[LGPL-3.0](LICENSE). Falcon is not affiliated with or approved by Mojang.
