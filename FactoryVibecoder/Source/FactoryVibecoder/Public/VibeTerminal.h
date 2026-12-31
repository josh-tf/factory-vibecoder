#pragma once
// The building, and what makes it buildable.
#include "Buildables/FGBuildableFactory.h"
#include "CoreMinimal.h"
#include "FGRecipe.h"
#include "FGSchematic.h"
#include "Misc/Paths.h"
#include "Resources/FGBuildingDescriptor.h"
#include "Unlocks/FGUnlockRecipe.h"
#include "VibeTerminal.generated.h"

class UFGPowerConnectionComponent;
class UStaticMeshComponent;
class UVibeScreen;

namespace VibeAssets
{
/** Loaded once and kept: a load while a world streams in would stall the game, and the garbage collector does not follow what only class defaults
 *  point at. Null, after one line in the log, if it isn't there. */
UObject *Find(const FString &Path);
/** Name is as in "Models/SM_VibeTerminal", under our own content folder. */
template <typename T> T *Our(const FString &Name) { return Cast<T>(Find(FString::Printf(TEXT("/FactoryVibecoder/%s.%s"), *Name, *FPaths::GetBaseFilename(Name)))); }
/** The game's parts for a cost, each kept loaded. */
TArray<FItemAmount> Parts(std::initializer_list<TPair<const TCHAR *, int32>> Wanted);
} // namespace VibeAssets

/** A retro computer. Use opens UVibeWindow, whose mInteractObject it is. Its sizes are in assets/models.json. */
UCLASS()
class FACTORYVIBECODER_API AVibeTerminal : public AFGBuildableFactory
{
    GENERATED_BODY()
  public:
    AVibeTerminal();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void OnBuildEffectFinished() override;
    virtual float GetIdlePowerConsumption() const override { return Megawatts; } // the same whether anyone is typing or not
    virtual void UpdateUseState_Implementation(AFGCharacterPlayer *Player, const FVector &At, UPrimitiveComponent *Hit, FUseState &State) override;
    virtual bool IsUseable_Implementation() const override { return true; }

    /** It has power and is not on standby. On server and clients. No power, no Claude: the window says so and doesn't send. */
    bool IsOn() const;

    static constexpr float Megawatts = 5.f;

  private:
    /** Clients, each half second: the lights and the CRT follow the power. */
    void Refresh();
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Model;
    UPROPERTY()
    TObjectPtr<UFGPowerConnectionComponent> Power;
    UPROPERTY(Transient)
    TObjectPtr<UVibeScreen> Screen;
    FTimerHandle Timer;
    TOptional<bool> bShownOn;
};

/** Build menu entry. Filled in at startup (SetUp). */
UCLASS()
class FACTORYVIBECODER_API UVibeTerminalDescriptor : public UFGBuildingDescriptor
{
    GENERATED_BODY()
  public:
    /** Name, icons and cost, onto the class defaults; it sits next to the game's MAM in the build menu. */
    static void SetUp();
};

UCLASS()
class FACTORYVIBECODER_API UVibeTerminalRecipe : public UFGRecipe
{
    GENERATED_BODY()
  public:
    UVibeTerminalRecipe();
    friend class UVibeTerminalDescriptor; // SetUp puts the cost on it
};

UCLASS()
class FACTORYVIBECODER_API UVibeUnlock : public UFGUnlockRecipe
{
    GENERATED_BODY()
  public:
    UVibeUnlock();
};

/** Given to every save by AVibeSubsystem. */
UCLASS()
class FACTORYVIBECODER_API UVibeSchematic : public UFGSchematic
{
    GENERATED_BODY()
  public:
    UVibeSchematic();
    /** Server. For a save that bought it before it had all its recipes: makes the missing ones available. */
    static void AddMissing(UWorld *World);
};
