#pragma once
// What the AI can do: the tool type, the list of tools, and how a call gets from the agent (client) to the world (server) and back.
//
//   agent --Call--> bLocal: runs here, on the client
//                   else:   UVibeRemoteCallObject --> server: RunHere checks and runs it --> back to Done
//
// Everything is on the game thread. A Done is called exactly once, during the call or later; never drop one.
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/NetSerialization.h"
#include "FGRemoteCallObject.h"
#include "Templates/SubclassOf.h"
#include "VibeTools.generated.h"

class AFGBuildable;
class AFGCharacterPlayer;
class AFGPlayerController;

namespace VibeTools
{
constexpr int32 MaxInputBytes = 16 * 1024;  // of UTF-8
constexpr int32 MaxResultBytes = 24 * 1024; // of UTF-8. As UTF-16 that is at most 48 KB: the engine sends no message over 64 KB
constexpr double Reach = 10000.;            // cm from the player: how far away a tool may build or change a building
/** How long S is as UTF-8. */
FACTORYVIBECODER_API int32 Bytes(const FString &S);
} // namespace VibeTools

/** One part or link of a plan, for the client to draw before the player says yes. */
USTRUCT()
struct FACTORYVIBECODER_API FVibeGhost
{
    GENERATED_BODY()
    UPROPERTY()
    TSubclassOf<AFGBuildable> Buildable;
    /** World position: a part's origin, or where a link starts. */
    UPROPERTY()
    FVector_NetQuantize10 At = FVector::ZeroVector;
    /** A link's other end. The same as At for a part. */
    UPROPERTY()
    FVector_NetQuantize10 To = FVector::ZeroVector;
    /** Degrees, for a part. */
    UPROPERTY()
    float Yaw = 0.f;
};

/** What a tool says back, for the AI to read. */
USTRUCT()
struct FACTORYVIBECODER_API FVibeToolResult
{
    GENERATED_BODY()
    /** From Run: the answer. From Describe: what will change, in plain words, for the approval prompt. */
    UPROPERTY()
    FString Text;
    /** It did not work, and Text says why so the AI can do better. From Describe: don't ask the player, give Text to the AI. */
    UPROPERTY()
    bool bError = false;
    /** From the build tool's Describe: what to show in the world while the player decides. */
    UPROPERTY()
    TArray<FVibeGhost> Ghosts;
    /** From the blueprint tool: the name of the one it saved. */
    UPROPERTY()
    FString Blueprint;
    /** look()'s picture. Never crosses the network: only a bLocal tool may set it. */
    TArray<uint8> Jpeg;

    static FVibeToolResult Ok(FString Says);
    static FVibeToolResult Error(FString Says);
    /** Head, then a line for each entry until MaxResultBytes, then how many were left out. For everything that lists things. */
    static FVibeToolResult List(const FString &Head, const TArray<FString> &Entries);
    /** The last resort for a text over MaxResultBytes: cut, saying so. Call and RunHere do this to every result. */
    void Cut();
};

using FVibeDone = TFunction<void(FVibeToolResult)>;

/** Who a tool acts for. Weak, so a tool that takes a while can keep it; check each time. */
struct FACTORYVIBECODER_API FVibeCaller
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<AFGPlayerController> Player;
    /** The player has just said yes to what Describe showed: EVibeStep::RunShown. */
    bool bShown = false;
    /** The player's own body, also while driving. Null while dead or gone. */
    AFGCharacterPlayer *Character() const;
};

/** Describe asks what a call would do, for the approval prompt, and changes nothing. RunShown is Run after a yes to that. */
UENUM()
enum class EVibeStep : uint8
{
    Describe,
    Run,
    RunShown
};

struct FACTORYVIBECODER_API FVibeTool
{
    using FBody = TFunction<void(const FVibeCaller &Caller, const TSharedRef<FJsonObject> &Input, FVibeDone Done)>;

    FString Name;        // as the AI calls it: "set_recipe"
    FString Description; // for the AI: what it does and when to use it
    /** JSON schema of the input, as text; always {"type":"object",...}. Parse knows: type (one of object, array, string, number,
     *  integer, boolean), properties, required, additionalProperties false, items, minItems, maxItems, enum (of strings), maxLength, minimum,
     *  maximum. Put "additionalProperties":false on every object. Anything else in it is only read by the AI. */
    FString InputSchema;
    bool bChanges = false; // changes the world: asks the player first, and the host can turn it off
    bool bLocal = false;   // runs on the player's own machine, without the server
    /** Optional, for a bChanges tool: this input changes nothing after all (build with check_only), so it doesn't ask. Null: every call changes. */
    TFunction<bool(const FJsonObject &Input)> OnlyLooks;
    /** For every bChanges tool. Runs where Run does. */
    FBody Describe;
    /** Input has been through Parse: the types, limits and required fields are right. All else (ids, unlocks, distances) is still to check. */
    FBody Run;

    /** This call needs the player's yes. */
    bool Asks(const FJsonObject &Input) const { return bChanges && !(OnlyLooks && OnlyLooks(Input)); }
    /** Input as the AI wrote it. False if it is too long or too deep, isn't a JSON object or doesn't fit InputSchema; Error is for the AI. "" is {}. */
    bool Parse(const FString &Input, TSharedPtr<FJsonObject> &Out, FString &Error) const;
};

namespace VibeTools
{
/** Every tool, always in the same order: AddTools', then build and blueprint. The same on every machine. */
FACTORYVIBECODER_API const TArray<FVibeTool> &All();
FACTORYVIBECODER_API const FVibeTool *Find(const FString &Name);

/** For the agent: does Step of a call, wherever it has to run. It doesn't ask the player; that is the agent's job. No answer from the server
 *  in 60 s is an error. If the world goes away first Done may never come, so the agent drops its calls when the world changes. */
FACTORYVIBECODER_API void Call(UWorld *World, const FString &Name, const FString &Input, EVibeStep Step, FVibeDone Done);
/** The server's side of it, with every check that doesn't depend on the tool: it exists, isn't bLocal, the input fits, and the host allows
 *  changes. Input is as a client sent it, so don't trust it. */
FACTORYVIBECODER_API void RunHere(const FVibeCaller &Caller, const FString &Name, const FString &Input, EVibeStep Step, FVibeDone Done);

/** Tools part (Private/VibeTools*.cpp): adds look, factory_overview, machines, power, storage, player, recipes, about, nearby, set_recipe, set_clock,
 *  set_running, set_sign, ping_map, in that order. Called once, before there is a world. */
void AddTools(TArray<FVibeTool> &Tools);

/** A mod that is loaded. Info is its own description, on one line, with our note on how it is used in Use, if we have one. */
struct FMod
{
    FString Id, Name, Info, Use;
};
/** Every one, by name, without SML. The same all session. */
FACTORYVIBECODER_API const TArray<FMod> &Mods();
/** The game's No Power setting is on: everything runs without a power line. Also right on a client. */
FACTORYVIBECODER_API bool NoPowerNeeded(const UObject *In);
/** Whose a class is. Null for the game's own. */
FACTORYVIBECODER_API const FMod *ModOf(const UClass *Class);

#if FACTORYVIBECODER_SELFTEST
/** Who Call acts for on a dedicated server, which has no local player. */
extern TWeakObjectPtr<AFGPlayerController> TestPlayer;
#endif
} // namespace VibeTools

/** Tools part: the short names the AI knows buildings by ("m12"). Server only, for this session, the same for every player. Build uses them too. */
namespace VibeIds
{
FString Of(const AActor *Building);
/** Null when there never was one, or it is gone. */
AFGBuildable *Find(const UWorld *World, const FString &Id);
} // namespace VibeIds

/** One per player: carries tool calls to the server and the results back. Use VibeTools::Call, not this. */
UCLASS(NotBlueprintable)
class FACTORYVIBECODER_API UVibeRemoteCallObject : public UFGRemoteCallObject
{
    GENERATED_BODY()
  public:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
    void Call(const FString &Name, const FString &Input, EVibeStep Step, FVibeDone Done);

  private:
    UFUNCTION(Server, Reliable)
    void Server_Call(int32 Id, const FString &Name, const FString &Input, EVibeStep Step);
    UFUNCTION(Client, Reliable)
    void Client_Result(int32 Id, const FVibeToolResult &Result);
    void Reply(int32 Id, const FVibeToolResult &Result); // server
    void Finish(int32 Id, FVibeToolResult Result);
    static constexpr float TimeoutSeconds = 60.f;
    /** Far more than an AI manages; a stop for a client that floods the server. */
    static constexpr int32 MaxCallsPerWindow = 60;
    static constexpr double WindowSeconds = 10.;
    /** Of the server's time, all in one frame each: a few calls in a huge factory can weigh more than sixty small ones. */
    static constexpr double MaxBusyPerWindow = 2.;
    friend struct FVibeSelfTest;
    TMap<int32, FVibeDone> Waiting; // client
    int32 LastId = 0;
    double WindowStart = 0.; // server
    int32 CallsInWindow = 0;
    double BusyInWindow = 0.;
    UPROPERTY(Replicated)
    bool mForceNetField_UVibeRemoteCallObject = false;
};
