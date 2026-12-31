# Factory Vibecoder

![Factory Vibecoder: an AI in your factory. It asks before it builds.](docs/media/banner.png)

An unofficial [Satisfactory](https://www.satisfactorygame.com/) mod that puts an AI in your factory. Build the Vibe Terminal, a chunky retro computer with a coffee mug, press Use and tell VIBE, your Very Improvised Building Expert, what is wrong with your iron. It is the intern among AIs: eager, cheap and very sure of itself. It can look around, read your machines, change them, and build. It asks before it touches anything.

Yes, it is a joke. It also works. If you'd rather lay every belt by hand, you are right too: nothing happens unless somebody builds a terminal, brings their own AI and types.

Built for Satisfactory 1.2 (CL520140) with SML 3.12.1. In beta. **[Setup guides, tools and help are in the wiki](https://github.com/josh-tf/factory-vibecoder/wiki).**

![A chat in which VIBE finds the one Smelter that feeds three Constructors](docs/media/chat-diagnose.png)

## Get started

1. Build a **Vibe Terminal**: 10 Iron Plate, 5 Cable, 20 Wire. It is unlocked from the start, next to the MAM in the build menu.
2. Give it power, 5 MW. No power, no vibes.
3. Press Use, pick an AI in Settings, and ask it something: "why is my steel so slow?"

![A Vibe Terminal on standby, in front of a factory](docs/media/game-terminal.webp)

## Bring your own AI

The mod has no AI in it and no key. Pick one of these in Settings:

- **[Claude, by Anthropic](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-Claude).** Make an account at [platform.claude.com](https://platform.claude.com), add some credit and create an API key, with its scope set to one workspace. A Claude subscription is separate, but Max, Ultra and Team plans [include some API credit](https://platform.claude.com/docs/en/about-claude/api-credits-for-subscribers) each month, which you claim on claude.ai. Haiku is cheap: a simple question is usually under a cent, so a few dollars last a long time.
- **[Free: on this computer](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-Ollama).** Install [Ollama](https://ollama.com), start it, and pick a model in Settings, or let the mod have Ollama download one (3.3 GB). No key, no bill, and nothing leaves your computer. It shares the graphics card with the game. Small models are willing but not always wise: they get things wrong, and can make things up.
- **[Free: OpenRouter](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-OpenRouter).** Make a free key at [openrouter.ai](https://openrouter.ai/keys) and paste it in Settings; a free model is picked for you. At the time of writing that is 50 requests a day, and one question often takes 2 to 5. Whoever runs a free model may keep what you send.
- **[Another AI](https://github.com/josh-tf/factory-vibecoder/wiki/Setup-Another-AI)** that speaks the OpenAI chat format, with streaming and tools: another provider with its own key, or a server on your own computer such as LM Studio, with a context of 16,000 tokens or more.

![The Settings page with Claude picked](docs/media/settings-claude.png)

## What it costs

With a paid AI, its provider bills you for what you use, at its own prices. The mod is free and gets nothing from it.

- Every question sends the whole chat again, and every look around adds to it, so long chats cost more. Start a new chat for a new subject.
- The window shows what this session has cost, as an estimate. For a reply that you stop halfway it can only guess. Your provider's own usage page has the real number.
- It stops at a cap and asks: $1 a session with Claude, 500,000 tokens with other providers, whose prices the mod doesn't know. You can change both in Settings. For a limit that holds whatever this mod does, set one with your provider too.

## What it can do

Carry it with you: the **Vibe Phone** (5 Iron Plate, 5 Cable, at the Equipment Workshop) is the same chat in your hand. Point it at something. Left click opens the chat, right click asks what you are looking at. It needs no power.

![The Vibe Terminal and the Vibe Phone, front and back](docs/media/lineup.png)

| | |
| --- | --- |
| Look | see what you see, read machines, power, storage and recipes, follow the belts from what you point at, find the nearest free ore, and tell you what a building or item is, from your mods too |
| Plan | work out how many machines a production line takes, from raw materials up, with the recipes you have |
| Change | set recipes, clock speeds and signs, pause machines, one or a whole row at once, put a marker on the map |
| Blueprint | design something new, from a row of smelters to a hall with walls, doors, a roof and lifts between its floors, and put it in your build gun as a blueprint: you choose the place |
| Build | join new machines on to ones that stand already, shown in the world first, and built from your materials when you agree |

[Every tool, with examples of what to ask](https://github.com/josh-tf/factory-vibecoder/wiki/Tools).

Asked for "a simple copper smelter setup", it put this in the build gun, and one click later it stood:

| | |
| --- | --- |
| ![The blueprint as a hologram in the build gun](docs/media/game-hologram.webp) | ![The same smelters built, with the chat that made them on the Vibe Phone](docs/media/game-built.webp) |

![VIBE has designed a two-storey hall and put it in the build gun](docs/media/chat-blueprint.png)

- **It asks first.** You see what it wants to do, down to the recipes and the buildings it joins on to, and say yes, no, or always for that kind of change. YOLO mode stops it asking until you close the game. The name is the warning.

  ![The question before a recipe is changed: yes, no, always, or YOLO mode](docs/media/chat-allow.png)

- **It plays by your rules.** It acts as you: only what you have unlocked, only within 100 m of where you stand, and it builds with your materials.
- **It never dismantles anything.** That part of the job stays yours.
- It can be wrong with great confidence. Save before you let it build something big.

## Multiplayer

Every player uses their own key and has their own chat. The server and the other players never get your key. A host can keep every AI to looking only: **Let the AI change things**, in the save's Mod Savegame Settings.

## Privacy

- **What is sent, and to whom:** what you type, what its tools read from your factory (which can include names on signs), and a screenshot of your view when it looks. It goes from your computer straight to the AI you chose, only while it is answering you; an AI on your own computer keeps it there. What they do with it is in their privacy policy.
- **Your key** is in a plain text file on your computer, in `%LOCALAPPDATA%\FactoryGame\Saved\FactoryVibecoder`. Anyone who can read your files can read it, so use a key of its own with a spending limit, and delete it there and at your provider when you're done. It is only ever sent to the provider it belongs to, and is never in a save or a log.
- The mod has no servers and collects nothing.

## Unofficial

Not made, endorsed or supported by Coffee Stain Studios, Anthropic or any other AI provider. Names belong to their owners. Please send bugs [here](https://github.com/josh-tf/factory-vibecoder/issues), not to them, and never paste your key in one.

The screenshots of the game are real. The chat windows pictured on their own are examples drawn to match the mod's, not recordings; an AI words things its own way each time.

Not everybody likes AI in their games. That's fine. Be kind about it, in both directions.

## Building it

`scripts/build.sh` with the toolchain it describes. In-game checks: `scripts/self-test.sh`, against a pretend AI (`scripts/mock-llm.py`), so testing costs nothing. The design is in [docs/design.md](docs/design.md). MIT licensed.
