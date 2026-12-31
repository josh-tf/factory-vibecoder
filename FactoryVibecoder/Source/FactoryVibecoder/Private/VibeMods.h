#pragma once
// What the game itself can't tell the AI about our other mods: how they are used. Each goes only into answers about its own mod, and only when that
// mod is there. Any other mod is known by what it says of itself: its description, and its buildings' names, descriptions, costs and ports.
#include "CoreMinimal.h"

namespace VibeMods
{
struct FNote
{
    const TCHAR *Mod; // the plugin's name
    const TCHAR *Says;
};
const FNote Notes[] = {
    {TEXT("TeleportLogistics"),
     TEXT("Item (In) and Item (Out), Fluid (In) and Fluid (Out) are teleporters. What goes in at an In comes out at the Outs on the same route, at any distance, as fast as the belts or pipes go, without power. ")
     TEXT("The player uses each one (E), types the same route name on both ends and applies; with no route they move nothing. A route carries items or one fluid. Players also call them item input and item output teleporters. ")
     TEXT("A Teleporter Hub (5 MW) is optional: a named channel of routes to rename, pause and delete. Routes of the same name in two channels are separate. Personnel Teleporters (50 MW at each end) move players.")},
    {TEXT("Hyperbelt"),
     TEXT("Hyperbelts and Hyperlifts, Mk.1 to Mk.6: 2,400, 10,000, 30,000, 60,000, 90,000 and 120,000 items a minute unless changed in Mod Savegame Settings. The Flux: use a placed one (E) and type a speed, up to 240,000; it holds for the whole run. ")
     TEXT("Researched in the MAM.")},
    {TEXT("Hyperpipes"),
     TEXT("Pipes Mk.1 to Mk.6, up to 60,000 m3 a minute, with limits in Mod Savegame Settings. The Flux: use a placed one (E) and type its limit. Hyperjunctions, the Hyperpump (50 m lift), valves and Hyper Fluid Buffers keep up with them. ")
     TEXT("An overflow valve opens only when what feeds it is full. One of the game's own machines still takes at most 600 m3 a minute at each pipe port. Researched in the MAM.")},
    {TEXT("Hypermachines"),
     TEXT("Every machine, extractor and generator of the game in Mk.1 to Mk.6 and Flux, with the same recipes. One machine takes a whole belt or pipe of its own tier, so it needs Hyperbelts and Hyperpipes, and one is mostly enough where the game's need hundreds. ")
     TEXT("On a Flux the player types the rate (E). Hyper Water and Nitrogen Collectors work anywhere, without water or a well. It also has bigger Blueprint Designers. Researched in the MAM.")},
    {TEXT("Hypermonitors"),
     TEXT("An Inline Monitor or a Sensor goes on a belt, pipe, machine, container, drone port or power pole and shows its flow, stock or power, without wires. Monitor Screens and the Handheld Monitor list them all. ")
     TEXT("The player uses one (E) to name it, give it a network, set alarms and see a graph. Researched in the MAM.")},
    {TEXT("Hyperdrones"),
     TEXT("Drone ports and drones in Mk.1 to Mk.6 and Flux that carry more and fly faster. The player uses the port (E) to make a route of up to 32 ports, which the drone serves in turn or by lowest stock. Researched in the MAM.")},
    {TEXT("Hypertrains"),
     TEXT("Locomotives, freight cars, platforms and stations in Mk.1 to Mk.6 and Flux, on the game's own track. The slowest vehicle sets a train's speed. The player uses a Hyper Train Station (E) to make a route that several trains share, in turn or by lowest stock. ")
     TEXT("The Train Console lists every train and its problems. Researched in the MAM.")},
    {TEXT("Hyperstorage"),
     TEXT("Containers in eight sizes and eight fluid tanks. The player uses one (E) for its rules: what it keeps, what each output gives (anything, only some items, leftovers, or off) and how much stays inside. ")
     TEXT("Items it turns away leave by the side port; with no belt there, they stop the belt they came on.")},
    {TEXT("Hyperdepot"),
     TEXT("The Hyper Depot Port puts items from the Dimensional Depot on belts, an item set for each output (E). The Hyper Uploader uploads what its belt brings and sinks what the depot has no room for. The U key uploads the crate, vehicle or container the player ")
     TEXT("looks at, or their inventory; Y tops up what they carry. Building, crafting and research can also spend from storage containers. Researched in the MAM.")},
    {TEXT("Hyperspawner"),
     TEXT("For testing: spawners put any item on a belt or any fluid in a pipe, for free, at the rate typed in (E; 0 is as fast as it goes), and sinks take everything and show the rate. All are free and unlocked.")},
    {TEXT("Hypertweaks"),
     TEXT("Only settings, no buildings: pause menu, Mod Savegame Settings, Hypertweaks. Inventory slots, stack sizes, longer belts, pipes and power lines, higher lifts, walking speed, node purity, day length and more. All are off until changed.")},
    {TEXT("Cladding"), TEXT("Finishes for buildings, such as oak, brick, marble and carbon: in the build gun's Customizer, under Skins. Free and unlocked. They change only the looks.")},
};
} // namespace VibeMods
