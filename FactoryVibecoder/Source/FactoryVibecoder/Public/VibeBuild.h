#pragma once
// Vibe building: the build tool, and showing its plan. All of it is the build part's (Private/VibeBuild*.cpp).
#include "CoreMinimal.h"
#include "VibeTools.h"

namespace VibeBuild
{
/** The build tool. bChanges, with OnlyLooks for check_only.
 *  Describe checks the plan: an error lists every problem, else Text is what will be built and what it costs, and Ghosts where.
 *  Run with check_only gives the same list of problems to the AI. Run without it checks again, takes the materials and builds.
 *  The player may walk about before saying yes, and what was shown is what must be built: Describe keeps the origin it used, by player and plan,
 *  and RunShown uses it. */
FVibeTool Tool();
/** The blueprint tool: the same plans, saved as one of the game's blueprints for the player to place. It asks nothing, but heeds HandsAllowed.
 *  FVibeToolResult::Blueprint has the name; the agent hands it over when the turn ends. */
FVibeTool BlueprintTool();
/** This machine has the blueprint, so the build gun can take it. */
bool KnowsBlueprint(UWorld *World, const FString &Name);
/** Client: puts it in the player's build gun a moment from now, when the window that calls this has closed. */
void HandOver(AFGPlayerController *Player, const FString &Name);
/** For the system prompt: footprints, port sides, spacing, splitter and merger rows, one worked example. The same all session. */
FString LayoutGuide();
/** For the AI: a building's name in a plan, its room and its ports with turn 0, or why it can't be in one. */
FString ForPlans(TSubclassOf<AFGBuildable> Class);
/** Client: draws a plan until HideGhosts. A new one replaces it. The agent calls both; HideGhosts whenever an approval ends, however it ends. */
void ShowGhosts(UWorld *World, const TArray<FVibeGhost> &Ghosts);
void HideGhosts();
} // namespace VibeBuild
