#pragma once
// The Vibe Phone: the terminal's chat in the hand, pointed at whatever the question is about.
#include "CoreMinimal.h"
#include "Equipment/FGEquipment.h"
#include "FGRecipe.h"
#include "Resources/FGEquipmentDescriptor.h"
#include "VibePhone.generated.h"

class UStaticMeshComponent;

/** Held as the game's Object Scanner is. Primary fire opens UVibePhoneWindow, secondary fire also asks what this is. The chat is its holder's own
 *  (UVibeAgent), so the phone keeps and replicates nothing, and a lost one costs nothing. */
UCLASS()
class FACTORYVIBECODER_API AVibePhone : public AFGEquipment
{
    GENERATED_BODY()
  public:
    AVibePhone();
    /** Poses and montages from the game's Object Scanner onto our class defaults. At startup. */
    static void SetUp();
    /** The same onto each phone: the engine doesn't copy changed defaults to actors of a C++ class. */
    virtual void PostInitProperties() override;

  protected:
    virtual void HandleDefaultEquipmentActionEvent(EDefaultEquipmentAction Action, EDefaultEquipmentActionEvent Event) override;
    virtual void WasEquipped_Implementation() override;
    virtual void OnPostCameraModeChanged_Implementation(ECameraMode Mode) override;

  private:
    void HoldAs(const AFGEquipment *Other);
    /** The materials for whoever looks: the holder in first person, or anyone else. */
    void Refresh();
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UStaticMeshComponent> Model;
};

/** The item. Filled in at startup (SetUp). */
UCLASS()
class FACTORYVIBECODER_API UVibePhoneDescriptor : public UFGEquipmentDescriptor
{
    GENERATED_BODY()
  public:
    /** Everything about the phone that needs the game's own assets. UVibeTerminalDescriptor::SetUp calls it. */
    static void SetUp();
};

/** Made at the Equipment Workshop, as all of the game's hand equipment. */
UCLASS()
class FACTORYVIBECODER_API UVibePhoneRecipe : public UFGRecipe
{
    GENERATED_BODY()
  public:
    UVibePhoneRecipe();
    friend class UVibePhoneDescriptor; // SetUp puts the cost on it
};
