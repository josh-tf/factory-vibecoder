// The phone: how it is held, what its two buttons do, and its item and recipe. The app on it is UVibePhoneWindow (VibeWidget.cpp).
#include "VibePhone.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "FGCharacterPlayer.h"
#include "FGHUD.h"
#include "FGItemCategory.h"
#include "FGPlayerController.h"
#include "FactoryVibecoder.h"
#include "Materials/MaterialInterface.h"
#include "VibeAgent.h"
#include "VibeSettings.h"
#include "VibeTerminal.h"
#include "VibeWidget.h"

namespace VibePhoneParts
{
/** From the hand's socket, whose axes the model shares: X away from the player, Y right, Z up. Measured in the Object Scanner's idle pose, there the
 *  fingers are behind it at x 4 to 6, the thumb in front at x -3.5, the palm right of y 5 and the little finger at z -7 to -9. */
const FVector InHand(2., .5, 2.);

/** AFGEquipment's properties that make up how it is held. */
const TCHAR *const HeldAs[] = {TEXT("mEquipMontage"), TEXT("mUnEquipMontage"), TEXT("mMontageBlendOutTime"), TEXT("m1PAnimClass"), TEXT("mSprintHeadBobCameraAnim"), TEXT("mIdlePoseAnimation"),
                               TEXT("mIdlePoseAnimation3p"), TEXT("mCrouchPoseAnimation3p"), TEXT("mSlidePoseAnimation3p"), TEXT("mAttachmentIdleAO"), TEXT("mAttachSocket"), TEXT("mArmAnimation")};

/** Seen by its holder, everything in the hand is bent for the field of view, by its material. Ours have a twin for that, "1P" after the name. */
UMaterialInterface *Bent(const UMaterialInterface *Material)
{
    const FString Package = Material ? Material->GetPackage()->GetName() : FString();
    return Package.StartsWith(TEXT("/FactoryVibecoder/")) ? Cast<UMaterialInterface>(VibeAssets::Find(FString::Printf(TEXT("%s1P.%s1P"), *Package, *Material->GetName()))) : nullptr;
}
} // namespace VibePhoneParts

AVibePhone::AVibePhone()
{
    mEquipmentSlot = EEquipmentSlot::ES_ARMS;
    mArmAnimation = EArmEquipment::AE_Generic1Hand; // until SetUp
    mAttachSocket = TEXT("hand_rSocket");
    mNeedsDefaultEquipmentMappingContext = true;
    mDefaultEquipmentActions = uint8(EDefaultEquipmentAction::PrimaryFire | EDefaultEquipmentAction::SecondaryFire);
    if (!RootComponent)
        SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("VibeRoot")));
    Model = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ModelPhone"));
    Model->SetupAttachment(RootComponent);
    Model->SetRelativeLocation(VibePhoneParts::InHand);
    Model->SetStaticMesh(VibeAssets::Our<UStaticMesh>(TEXT("Models/SM_VibePhone")));
    Model->SetCollisionProfileName(TEXT("NoCollision"));
    Model->bSelfShadowOnly = true; // as the Object Scanner
    if (const UStaticMesh *Mesh = Model->GetStaticMesh())
        for (const FStaticMaterial &Each : Mesh->GetStaticMaterials())
            VibePhoneParts::Bent(Each.MaterialInterface); // loaded by now, not in the middle of a game
}

void AVibePhone::SetUp()
{
    UClass *Scanner = LoadClass<AFGEquipment>(nullptr, TEXT("/Game/FactoryGame/Equipment/ObjectScanner/Equip_ObjectScanner.Equip_ObjectScanner_C"));
    if (!Scanner)
    {
        UE_LOG(LogFactoryVibecoder, Error, TEXT("Could not load the Object Scanner; the phone is held without its pose"));
        return;
    }
    Scanner->AddToRoot(); // keeps what our defaults now point at
    GetMutableDefault<AVibePhone>()->HoldAs(Scanner->GetDefaultObject<AFGEquipment>());
}

void AVibePhone::HoldAs(const AFGEquipment *Other)
{
    for (const TCHAR *Name : VibePhoneParts::HeldAs)
        if (const FProperty *Property = AFGEquipment::StaticClass()->FindPropertyByName(Name))
            Property->CopyCompleteValue_InContainer(this, Other);
        else
            UE_LOG(LogFactoryVibecoder, Error, TEXT("The game's equipment has no %s any more"), Name);
}

void AVibePhone::PostInitProperties()
{
    Super::PostInitProperties();
    if (!HasAnyFlags(RF_ClassDefaultObject))
        HoldAs(GetDefault<AVibePhone>());
}

void AVibePhone::WasEquipped_Implementation()
{
    Super::WasEquipped_Implementation();
    Refresh();
}

void AVibePhone::OnPostCameraModeChanged_Implementation(ECameraMode Mode)
{
    Super::OnPostCameraModeChanged_Implementation(Mode);
    Refresh();
}

void AVibePhone::Refresh()
{
    const UStaticMesh *Mesh = Model->GetStaticMesh();
    if (!Mesh || GetNetMode() == NM_DedicatedServer)
        return;
    const bool bFirst = IsLocalInstigator() && GetInstigatorCameraMode() == ECameraMode::ECM_FirstPerson;
    for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
    {
        UMaterialInterface *Plain = Mesh->GetMaterial(Slot), *Twin = bFirst ? VibePhoneParts::Bent(Plain) : nullptr;
        Model->SetMaterial(Slot, Twin ? Twin : Plain);
    }
}

void AVibePhone::HandleDefaultEquipmentActionEvent(EDefaultEquipmentAction Action, EDefaultEquipmentActionEvent Event)
{
    Super::HandleDefaultEquipmentActionEvent(Action, Event);
    // Runs on the server too, but the chat is on the holder's own computer.
    const AFGCharacterPlayer *Holder = GetInstigatorCharacter();
    const auto *Player = Holder && Holder->IsLocallyControlled() ? Cast<AFGPlayerController>(Holder->GetController()) : nullptr;
    auto *HUD = Player ? Cast<AFGHUD>(Player->GetHUD()) : nullptr;
    if (!HUD || Event != EDefaultEquipmentActionEvent::Pressed || (Action != EDefaultEquipmentAction::PrimaryFire && Action != EDefaultEquipmentAction::SecondaryFire))
        return;
    HUD->OpenInteractUI(UVibePhoneWindow::StaticClass(), this);
    // Not before the player has read what is sent. Send itself does nothing while it is busy or has no key; the window then shows why.
    if (auto *Agent = UVibeAgent::Get(this); Agent && Action == EDefaultEquipmentAction::SecondaryFire && FVibeSettings::Get().bToldPrivacy)
        Agent->Send(NSLOCTEXT("FactoryVibecoder", "PhoneAsk", "What am I looking at?").ToString());
}

void UVibePhoneDescriptor::SetUp()
{
    AVibePhone::SetUp();
    auto *Item = GetMutableDefault<UVibePhoneDescriptor>();
    Item->mEquipmentClass = AVibePhone::StaticClass();
    Item->mDisplayName = NSLOCTEXT("FactoryVibecoder", "Phone", "Vibe Phone");
    Item->mDescription = NSLOCTEXT("FactoryVibecoder", "PhoneDescription",
                                   "The Vibe Terminal's AI in your hand. Point it at something and ask. Primary fire opens the chat, secondary fire asks what you are looking at. "
                                   "Needs no power, only your own API key. The case is rated for drops. The opinions are not.");
    Item->mStackSize = EStackSize::SS_ONE;
    Item->mCachedStackSize = 1; // the game works it out only for items loaded from an asset; ours would stay at -1
    Item->mForm = EResourceForm::RF_SOLID;
    Item->mSmallIcon = VibeAssets::Our<UTexture2D>(TEXT("Icons/T_VibePhone_256"));
    Item->mPersistentBigIcon = VibeAssets::Our<UTexture2D>(TEXT("Icons/T_VibePhone_512"));
    Item->mConveyorMesh = VibeAssets::Our<UStaticMesh>(TEXT("Models/SM_VibePhone"));
    if (UClass *Hands = LoadClass<UFGItemCategory>(nullptr, TEXT("/Game/FactoryGame/Resource/ItemCategories/Cat_Hands.Cat_Hands_C")))
    {
        Hands->AddToRoot(); // only our class defaults point at it
        Item->mCategory = Hands;
    }
    else
        UE_LOG(LogFactoryVibecoder, Error, TEXT("Could not load the category of hand equipment; the phone has none"));
    GetMutableDefault<UVibePhoneRecipe>()->mIngredients = VibeAssets::Parts({{TEXT("IronPlate"), 5}, {TEXT("Cable"), 5}});
}

UVibePhoneRecipe::UVibePhoneRecipe()
{
    mProduct = {FItemAmount(UVibePhoneDescriptor::StaticClass(), 1)};
    mManufactoringDuration = 20.f;
    mProducedIn = {TSoftClassPtr<UObject>(FSoftObjectPath(TEXT("/Game/FactoryGame/Buildable/-Shared/WorkBench/BP_WorkshopComponent.BP_WorkshopComponent_C")))};
}
