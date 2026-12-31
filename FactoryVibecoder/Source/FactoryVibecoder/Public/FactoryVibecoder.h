#pragma once
// The module, and what is one per world: the session setting and the unlock.
#include "CoreMinimal.h"
#include "Module/GameInstanceModule.h"
#include "Module/GameWorldModule.h"
#include "Settings/FGUserSettingCategory.h"
#include "Subsystem/ModSubsystem.h"
#include "FactoryVibecoder.generated.h"

/** Never log a key, a request's headers or the text of a chat. */
DECLARE_LOG_CATEGORY_EXTERN(LogFactoryVibecoder, Log, All);

namespace FactoryVibecoder
{
/** The host's session setting "Let the AI change things". Right on the server and on clients; the server is what enforces it (VibeTools::RunHere). */
FACTORYVIBECODER_API bool HandsAllowed(const UWorld *World);
extern FACTORYVIBECODER_API const TCHAR *const HandsKey; // the setting's id
} // namespace FactoryVibecoder

/** Heading of the per-save setting (pause menu > Mod Savegame Settings). */
UCLASS()
class FACTORYVIBECODER_API UVibeSettingsCategory : public UFGUserSettingCategory
{
    GENERATED_BODY()
  public:
    UVibeSettingsCategory() { mDisplayName = NSLOCTEXT("FactoryVibecoder", "SettingsCategory", "Factory Vibecoder"); }
};

UCLASS()
class FACTORYVIBECODER_API UVibeGameInstanceModule : public UGameInstanceModule
{
    GENERATED_BODY()
  public:
    UVibeGameInstanceModule();
    virtual void DispatchLifecycleEvent(ELifecyclePhase Phase) override;
};

UCLASS()
class FACTORYVIBECODER_API UVibeWorldModule : public UGameWorldModule
{
    GENERATED_BODY()
  public:
    UVibeWorldModule();
};

/** Server only: unlocks the terminal in every save, and starts the in-game checks in a self-test build. */
UCLASS()
class FACTORYVIBECODER_API AVibeSubsystem : public AModSubsystem
{
    GENERATED_BODY()
  public:
    AVibeSubsystem();
    virtual void BeginPlay() override;

  private:
    void Unlock();
    FTimerHandle Retry;
};
