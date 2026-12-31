# Tools

You never call these yourself: ask in your own words, and it picks. The chat shows each one it used, and a click on the line shows what it got back.

## Look: it never asks for these

| Tool | What it sees | Try asking |
| --- | --- | --- |
| `factory_overview` | stopped machines by cause, power, every kind of building | What is wrong with my factory? |
| `machines` | recipe, status, clock speed and productivity of each machine | Which Constructors are idle? |
| `inspect` | one building, and where its belts and pipes lead | Why does this get nothing? |
| `power` | each circuit's making, use, fuse and batteries | Will I blow a fuse? |
| `storage` | containers, tanks and the Dimensional Depot | Do I have 500 concrete? |
| `player` | your place, inventory, milestone and project phase | What should I do next? |
| `recipes` | what you have unlocked that makes or uses an item | What can I do with quartz? |
| `about` | what any building or item is, of the game or of a mod, unlocked or not | What is an item input teleporter? |
| `nearby` | the buildings around you, and what signs say | What is all this? |
| `resource_nodes` | the nearest nodes your scanner knows, and whether they are free | Where is the nearest free copper? |
| `plan_production` | a whole line down to raw materials: machines, clocks, power | What do I need for 30 plates a minute? |
| `look` | a picture of what you see, without HUD or hands | Roast my spaghetti. |

![A question answered with plan_production](https://raw.githubusercontent.com/josh-tf/factory-vibecoder/main/docs/media/chat-plan.png)

## It knows your mods

It is told which mods you have, and looks up their buildings and items: which mod, what it says it does, what unlocks it, the cost and the ports. For Teleport Logistics, Cladding and the Hyper mods it also has notes on how to use them, and it can read the routes and names you gave most of their buildings. For other mods it knows only what the mod says of itself.

## Change: it asks you first

| Tool | What it does | Try asking |
| --- | --- | --- |
| `set_recipe` | sets the recipe of one machine or a row | Make these all do screws. |
| `set_clock` | sets the clock speed. Over 100% needs your power shards | Slow the idle ones to 50%. |
| `set_running` | standby on or off | Pause everything on this row. |
| `set_sign` | writes on a sign that stands already | Label this one "Iron, mostly". |
| `ping_map` | puts a marker on the map, for all players | Mark that node for me. |
| `build` | builds new parts on to what stands, from your materials | Add a Smelter to this row. |

![The question before a change](https://raw.githubusercontent.com/josh-tf/factory-vibecoder/main/docs/media/chat-allow.png)

## Design

`blueprint` designs something new and puts it in your build gun. It doesn't ask first, as nothing stands until you place it. See [Blueprints and building](Blueprints-and-Building).

## What it can't do

- Dismantle or delete anything.
- Use what you haven't unlocked.
- Change things over 100 m from you.
- Build Miners, water extractors, trains or vehicles.
