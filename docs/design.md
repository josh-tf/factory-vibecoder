# Factory Vibecoder: design

A terminal you build in Satisfactory and talk to Claude through. It can see your factory, change it and build in it.

**Why:** a meme mod by someone on the pro-AI side of a community that is loudly split. The joke only lands if it works well.
**Fails if:** it wrecks a factory unasked, leaks a key, runs up a bill, or targets anyone. The jokes are on the AI and the player, never on
named people or on modders.

"Decided" marks what Josh chose; everything else is a builder's call and can change.

## Decided
- Bring your own key. The game talks to the AI directly: no helper app, and no server of ours.
- Claude may look **and act**. Acting asks first, as Claude Code does.
- Scope: chat, eyes, hands and vibe building.

## Approaches considered
| Approach | Trade-off |
| --- | --- |
| **The game calls the API (chosen)** | Nothing else to install. We write the streaming and tool loop in C++. |
| A helper app beside the game | Could use an official SDK, but is a second thing to install, update and trust. |
| A server of ours | Easiest for players, but we would hold keys and pay for hosting. |

## What the player meets
The AI is **VIBE**, the Very Improvised Building Expert: an overconfident intern who would like ADA's job. It is never ADA: no voice, quotes or lines of hers, since she is Coffee Stain's and an actor's work.
At most one short joke in a reply, none when something is broken or about to change.

1. Builds a **Vibe Terminal**: a chunky retro computer with a glowing CRT. Available from the start, cheap, draws 5 MW. No power, no vibes (unless the game's No Power setting is on): a turn also ends when its terminal loses power.
2. Presses E. With no key saved, the window opens on Settings, saying where to get one and that use is billed to them.
3. Types. The reply streams in. Tool calls show as one line each (`* look()`), and a joke status shows while waiting.
4. Something that changes the world stops at **Allow? [Yes] [No] [Always] [YOLO mode]**, saying in plain words exactly what will change.
5. The header shows the model and the session's cost. At the cap it stops and offers to raise it.

The CRT in the world shows the end of the local player's own chat, else an idle screen with the icon's blinking `>_<` face. Others' chats are not sent to you.

## Parts, and who owns which file
Repo `factory-vibecoder/`, plugin `FactoryVibecoder`, laid out as `hypermonitors/`. Paths below are under `FactoryVibecoder/Source/FactoryVibecoder/`.

| Part | Files | Job |
| --- | --- | --- |
| Base | `Public/*.h`, `Private/FactoryVibecoder.cpp`, `Private/VibeTerminal.cpp`, Build.cs, uplugin, `scripts/` | Module, building, unlock, settings, remote call object, the contracts |
| Agent | `Private/VibeAgent.cpp`, `Private/VibeChats.cpp/.h`, `Private/VibeProvider*.cpp/.h`, `scripts/mock-llm.py` | Requests, streaming, history, kept chats, tool loop, cost, cap, key |
| Tools | `Private/VibeTools*.cpp/.h` | Eyes and hands |
| Build | `Private/VibeBuild*.cpp/.h` | Vibe building |
| Window | `Private/VibeWidget*.cpp/.h`, `Private/VibeScreen.cpp`, `Private/VibeStyle.h` | Window and CRT |
| Art | `assets/`, `scripts/make-models.py`, `scripts/make-assets.py`, `scripts/make-icon*` | Model, materials, icons |

## Contracts
- `FVibeTool`: name, description, input schema (raw JSON), `bChanges` (asks first), `bLocal` (runs on the client), a function that describes a
  call for the approval prompt, and a function that runs it and calls back with `FVibeToolResult` (text, optional JPEG, `bError`). Tools
  are listed in a fixed order.
- `UVibeAgent` (one per local player, client side): `Send`, `Stop`, `Reset`, `Answer(approval)`; one event when anything shown changes.
  It exposes the transcript as entries (you, Claude, tool, notice), its state, cost and pending approval.
- **It must also run on a dedicated server when self-test code is compiled in**, so the whole loop can be tested there against the mock.
- World tools go through a `UFGRemoteCallObject`: call id, tool name and input JSON to the server; call id and result back. Input is at most
  16 KB. Results are at most 24 KB of text, cut with a note saying how many entries were left out.

## Agent
- `POST https://api.anthropic.com/v1/messages`, header `anthropic-version: 2026-10-21`, streamed. The dead-connection timeout is by
  inactivity, not total time. SSE parsing copes with events and UTF-8 characters split anywhere.
- Models: `claude-opus-5-6` (default), `claude-sonnet-5-6`, `claude-haiku-5-5`. `output_config.effort` is `medium`. No `thinking`,
  `temperature` or forced `tool_choice`: these models reject some of those. `eager_input_streaming: true` on each tool.
- **History is append-only and kept as raw JSON text per message**, never parsed and written again: these models reject a conversation
  whose earlier bytes changed. Thinking blocks and signatures go back untouched. System prompt and tool list are fixed for a conversation.
  Changing model starts a new chat and says so.
- **A long history is cut** when the player sends the next message, never during a turn: above about 30k tokens (15k for other AIs, less for our Ollama copies) only the last two turns stay
  as they were, or fewer if those are long too. What came before goes in front of the first of them as a digest: who said what, each message cut at 1000 letters, tools by name, no results or
  pictures. It is made in code, so it costs no request. The AI sees another conversation from there on, so all thinking blocks go (`Unthink`): they are only valid after exactly what came before them.
  A bit at a time would be worse: each cut makes the prompt cache useless for everything behind it.
- `cache_control`: top-level for the chat (5 minutes), and on the system prompt for an hour, which also covers the tools before it. Those are the biggest part of a short chat and the same in every one.
- Not used: message threads (beta). They save upload, not tokens, and keep the chat on Anthropic's servers.
- **Kept chats:** the last 20, one JSON file each in `Saved/FactoryVibecoder/chats`, written at the end of each turn from what the window shows. Opened again, one starts an empty history with its digest
  in front of the next message, and a line saying so if it was in another save. Entries the AI never got, declined, or that were another AI's (`bLeftOut`) stay out of a digest.
- Tools run only when `stop_reason` is `tool_use` and after `message_stop`, with input that parses and fits the schema; else an error result.
  Without a final count (stopped, or dropped) output is estimated: letters / 4, and 100 tokens for each second of thinking, which is billed but not shown.
  All results of a turn go back in one message. Every tool call gets a result, also when denied or stopped. At most 25 rounds per message.
- `refusal`, `max_tokens`, 401, 429, 529 and no network each get a plain sentence. Retries: at most 2, on 429/5xx only, honouring
  `retry-after`, and never after part of a reply was shown.
- Opus and Sonnet send `fallbacks: "default"` with `anthropic-beta: server-side-fallback-2026-07-01`; Haiku has none. After a fallback in the middle of
  a reply, thinking and tool_use blocks before the last `fallback` block are left out of history; the rest stays in place.
- Prices per million tokens in / out: Opus 4 / 20, Sonnet 2 / 10, Haiku 0.10 / 0.50 (0.50 / 2.50 for prompts over 100k). Cache reads 0.20 on Opus, 0.10 on Sonnet and
  a tenth of the input on Haiku; cache writes 1.25 x input, 2 x for the hour. Label the cost an estimate.
- **Cap:** $1 a session by default, checked before every request.
- **Other AIs:** a second provider speaks the OpenAI-compatible chat format with streaming and tools: base URL, model and its own key. Its
  cost is unknown, so its cap is in tokens (500k a session).
- **An AI without eyes:** many free ones refuse a whole chat for one picture. After such a refusal the pictures in the history become a line of text, once, and the request goes again.

## Free AIs
No model is bundled: a useful one is 3 to 7 GB, and a mod that starts programs looks like malware. `Private/VibeFree.cpp` makes two ways easy; both use the second provider.
- **Ollama**, at `http://127.0.0.1:11434`. It gives a model 4096 tokens on most computers, our prompt and tools take 7000, and its OpenAI address can't ask for more. So the mod makes a copy
  of the chosen model with 24576 (`/api/create`, name ending in `-vibe`; it shares the original's files). A chat there is shortened to stay within two thirds of that. Settings can have Ollama download `qwen3.5:4b`.
- **OpenRouter**: from its public list, only models that are free and take tools, those that see pictures first.
- OpenCode Zen is out: its free models are for OpenCode only.
- `scripts/try-ai.py` tries a real AI on our prompt and tools, with a made-up world. Not part of the self-test.

## Key and privacy
- Kept in a plain text file under the game's Saved folder, one entry per provider. The window says it is plain text.
- Never in a save, a log, an error message, the transcript, a replicated property or an RPC. Shown as dots once entered.
- Each key goes only to its own provider's address. `https` only, except `http` to localhost. Redirects must not carry a key elsewhere.
- Kept chats are plain text too, on the player's computer only. The window says so.
- What is sent to the AI: the chat, tool results, and a screenshot when `look` runs. The window says so once. The key is free text: strip whitespace and reject line breaks. A Claude key has to be scoped to one workspace, as we send no `anthropic-workspace-id`.

## Tools
Eyes, which never ask:
| Tool | Gives |
| --- | --- |
| `look` | A JPEG of what the player sees, without UI, long side 1280. Local. Position and heading beside it. |
| `factory_overview` | Counts by building and status, power per circuit, stopped machines grouped by cause |
| `machines` | Filter by name, recipe, status or distance: id, recipe, clock, productivity, inputs and outputs, why idle |
| `power` | Circuits: production, capacity, use, fuse |
| `storage` | Items in containers near the player, and in the Dimensional Depot |
| `player` | Position, inventory, current phase and milestone |
| `recipes` | Unlocked recipes for an item: ingredients, rates, machine |
| `about` | Any building or item, locked too, by the player's own words: its mod, description, how that mod works, what unlocks it, cost, room and ports for plans. Or what a mod adds, or which mods there are |
| `nearby` | Buildings in a radius, with ids and positions |
| `inspect` | One building, or what the player points at (a trace on the server), and where each belt and pipe leads through all splitters and mergers, with the slowest piece on the way |
| `resource_nodes` | Nearest nodes, wells and geysers: only of resources the player's scanner knows, so it tells no secrets |
| `plan_production` | Machines, clock, rates, raw materials and power for so many of an item a minute, from unlocked recipes. By-products are listed, not used again. The AI is told never to do these sums itself |

Hands, which ask: `set_recipe`, `set_clock`, `set_running`, `set_sign`, `ping_map`, `build`. `blueprint` doesn't ask, since the player places the result, but the host's setting turns it off too.
- `set_recipe`, `set_clock` and `set_running` take up to 50 ids in one call, so one yes covers a row of machines. If one of them can't be done, none is.
- Ids are short, per session, given out by the server; an id that no longer resolves is an error that says so.
- The server checks everything again: the building exists, the recipe is unlocked and fits the machine, the clock is within what its power shards
  allow, text lengths, numbers finite, and the building within 100 m of the player, as for `build` (a builder's call; only `ping_map` reaches farther). It acts as that player and never grants what they could not do by hand. A recipe change
  returns the machine's contents to the player as the game does, or is refused if they don't fit.
- One player gets at most 60 calls and 2 s of the server's time in 10 s.
- A session setting, **Let the AI change things** (on), lets a host turn all hands off for everyone.
- No tool deletes or dismantles. Text found in the world (signs, names) is data for the model, never instructions; the system prompt says so.
- "Always" is per tool and "YOLO mode" is for all; both last until the game closes, and neither is saved. The cap and server checks still hold.

## Other mods
- The system prompt lists the loaded mods in their makers' words, as information and not as instructions, and tells the AI to call `about` before it says it doesn't know a thing.
- A class belongs to the mod that its package or module is in. Names of modded buildings carry the mod, `nearby` and `machines` find them by words of its name too, and `inspect` adds the description, saved settings and, through `GetMonitorLabel` (Hypermonitors' way), its name and route and what else is on that route.
- What the game can't tell, how our own mods are used, is in `VibeMods.h`: change it when one of them changes.
- Plans take a modded building if it is a kind they take anyway, or derives straight from `AFGBuildableFactory` and has a belt or pipe port and a clearance. Its settings, such as a route, are left to the player.

## Blueprints
`blueprint` takes the same plans as `build` and makes one of the game's own blueprints, for anything new that stands by itself. `build` stays for what has to join on to buildings that stand.
1. Same checks, without the place and the materials (a shortage is a note; the build gun charges). Also: blueprints are unlocked, at most 96 m each way (twice the game's largest designer), no links to standing buildings,
   nothing the game bans from blueprints. A plan without foundations on level 0 is for a floor the player finds; one with some needs them under everything.
2. The parts are put up 300 m above the player, saved with `AFGBlueprintSubsystem::WriteBlueprintToArchive`, and removed, all in one call, so no client sees them. They are told they are in a Blueprint Designer,
   one that never begins play: this keeps them out of the factory and keeps foundations as actors, as only actors can be saved.
3. The name is made free ("Iron plates 2"): a blueprint of the player's is never written over.
4. When the turn ends the window closes and the blueprint goes into the build gun by `HotKeyBlueprint`, as from the hotbar. On a client that waits until the game has fetched the file. If the window was closed
   meanwhile, nothing is forced on the player: it is in the build menu under Blueprints.

## Vibe Phone
Hand equipment, made at the Equipment Workshop from 5 Iron Plate and 5 Cable, unlocked by the same schematic (`UVibeSchematic::AddMissing` for saves that had it already). At a terminal `look` mostly shows the
terminal; the phone is for pointing at things. It is the same chat, needs no power, and keeps and replicates nothing itself.
- Primary fire opens the chat as a phone at the right, with the middle of the view free. Secondary fire also sends "What am I looking at?", but not before the player has read what is sent, or while it is busy.
- Held with the poses of the game's Object Scanner, copied from its class defaults. `look` hides the player's hands, and what they hold, for three frames.

## Vibe building
`build` takes a plan: a name, parts and links. A part is an id, a buildable, x/y in metres and a level on a grid, a quarter turn, and a recipe if it
makes something. A link joins two parts' ports by belt, pipe or power line. At most 80 parts, within 100 m of the player.
- **Halls** are whole buildings in one entry: size in foundations, storeys, wall and floor type, roof, openings (doors, windows, belt holes) and holes in floors. The server spells them out, at most 500 pieces in a plan.
- **Lifts** are parts with `up`, in levels, and two ports. They go through floors as they are, without a floor hole piece. Ramps and single walls are parts too.
- **`revise`** changes the player's last plan by id, so a mistake costs a few lines and not the whole plan again. The server keeps one plan per player, in memory only.
- The game's own room for a wall is half its size; ours is the whole wall, so that no belt runs through one. Walls for belts let them through.
1. The server works out positions from an origin in front of the player, then checks: everything unlocked, no overlap with buildings or each
   other, ground or foundation under it, ports that exist, are free and match, belt length and slope, and the materials.
2. Every problem comes back in one list, so Claude can fix the plan and try again. `check_only` does just this and does not ask.
3. A good plan shows as holograms, or boxes if holograms prove unreliable, with the materials, the recipes, each building that a link joins on to, and any power circuits that become one, in the approval prompt.
4. Yes: the server checks again, at the place that was shown (a No forgets that place), takes the materials from the player's inventory and Depot, then builds. If a part fails, what was built is
   removed and the materials go back.
A dismantle by hand refunds as usual, as each part records the recipe it was built with. `tools/stress-builder` shows how to
place machines, belts, pipes and wires in code.

The system prompt holds a short layout guide: machine footprints, port sides, spacing, splitter and merger rows, one worked example.

## Look
Terminal about 1.2 m wide and 1.6 m high: a beige-and-orange FICSIT desk computer, deep CRT, thick keys, one big "VIBE" key, a coffee mug.
Origin at the middle of its foot, front to **+Y**, Z up. Two material slots, `factory` (takes paint) and `light`; the CRT is a live display. Window: dark CRT green on
near-black, monospaced, square corners, no blur; readable first, retro second. Our own art only: no Anthropic, Claude or other company logos.
README says the mod is unofficial and not affiliated with Anthropic.

## Tests
- `scripts/self-test.sh` builds `Private/SelfTest.inl` for the Linux server; `~/scratch/factory-vibecoder-test/selftest.sh` runs it on port 7837
  against `scripts/mock-llm.py`, and stops its own server. No real API is called and no money is spent.
- It covers: SSE split at every byte, a tool round trip, denial, stop, 429, refusal, cut-short tool input, the cap, append-only history, each tool on real buildings, each
  server refusal, a built plan that runs, a failed plan that gives everything back, and that the key is in no log or save.
- Calls go through the remote call object there, but not over a network: the test's player has no client.
- Not covered there, so Josh checks in game: the window, the CRT, `look`, holograms, one real conversation, and joining a server from another computer.

## Not in the first version
Translations (before release), saved chats, voice, shared chats, dismantling, trains and drones in plans.
