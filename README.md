# Factory Vibecoder

![Factory Vibecoder: an AI in your factory. It asks before it builds.](docs/media/banner.png)

An unofficial [Satisfactory](https://www.satisfactorygame.com/) mod that puts an AI in your factory. Ask VIBE, your Very Improvised Building Expert, what is wrong with your iron. It can look around, change your machines and design buildings, and you bring the AI: Claude, a free one online, or one on your own computer.

Yes, it is a joke. It also works.

Built for Satisfactory 1.2 (CL520140) with SML 3.12.1. Windows client, plus Windows and Linux dedicated servers. In beta.

**[Full documentation on the wiki](https://github.com/josh-tf/factory-vibecoder/wiki)** · [Report a problem](https://github.com/josh-tf/factory-vibecoder/issues)

![A Vibe Terminal on standby, in front of a factory](docs/media/game-terminal.webp)

## Get started

1. Build a **Vibe Terminal** (10 Iron Plate, 5 Cable, 20 Wire). It is next to the MAM in the build menu, unlocked from the start.
2. Give it 5 MW. No power, no vibes.
3. Press Use, pick an AI, and ask: "why is my steel so slow?"

| AI | Costs | Good at |
| --- | --- | --- |
| **[Claude](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-Claude)** | usually under a cent for a simple question on Haiku | designing and building |
| **[OpenRouter](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-OpenRouter)** | free, with a daily limit | questions about your factory |
| **[Ollama](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-Ollama)** | free, on your own computer | privacy, playing offline |
| **[Another AI](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-Another-AI)** | depends | trying things |

The **[Vibe Phone](https://github.com/josh-tf/factory-vibecoder/wiki/Vibe-Phone)** is the same chat in your hand: point it at something and ask.

## What it can do

- **Look:** find what is stopped and why, read power and storage, and explain any building, from your mods too.
- **Plan:** work out a production line from raw materials up.
- **Change:** set recipes, clock speeds and signs, for one machine or a whole row.
- **Build:** design a blueprint and put it in your build gun, or add machines to a row you have.

| Asked for "a simple copper smelter setup" | One click later |
| --- | --- |
| ![The blueprint as a hologram in the build gun](docs/media/game-hologram.webp) | ![The same smelters built, with the chat on the Vibe Phone](docs/media/game-built.webp) |

[Every tool, with things to ask](https://github.com/josh-tf/factory-vibecoder/wiki/Tools) · [Blueprints and building](https://github.com/josh-tf/factory-vibecoder/wiki/Blueprints-and-Building)

## Good to know

- **It asks before it changes anything,** uses only what you have unlocked, builds with your materials, and never dismantles.
- **It can be wrong with great confidence.** Save before you let it build something big.
- **A paid AI is billed to you by its provider.** The mod is free, and stops to ask when a session reaches its cap.
- **What you type, what it reads from your factory and pictures of your view go to the AI you picked.** The mod itself collects nothing.
- **Your key is a plain text file on your computer.** It goes only to its own provider, never to the game's server or other players.

More on [permissions, cost and privacy](https://github.com/josh-tf/factory-vibecoder/wiki/Permissions-Cost-and-Privacy) and [multiplayer](https://github.com/josh-tf/factory-vibecoder/wiki/Multiplayer-and-Dedicated-Servers).

## Development

`scripts/build.sh` makes the release zips in `dist/`. `scripts/self-test.sh` builds the in-game checks, which run against a pretend AI and cost nothing. [How it works](docs/design.md).

## Credits

Not made, endorsed or supported by Coffee Stain Studios, Anthropic or any other AI provider. Names belong to their owners. Not everybody likes AI in their games. That's fine: be kind about it, in both directions.

[MIT](LICENSE)
