// The building: its model, power, lights and CRT, and its build menu entry, recipe and unlock.
#include "VibeTerminal.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "FGCategory.h"
#include "FGCharacterPlayer.h"
#include "FGPowerConnectionComponent.h"
#include "FGPowerInfoComponent.h"
#include "FGRecipeManager.h"
#include "FGUseableInterface.h"
#include "Hologram/FGFactoryHologram.h"
#include "Materials/MaterialInterface.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"
#include "FactoryVibecoder.h"
#include "VibePhone.h"
#include "VibeScreen.h"
#include "VibeTools.h"
#include "VibeWidget.h"

UObject *VibeAssets::Find(const FString &Path)
{
    static TMap<FString, TStrongObjectPtr<UObject>> Loaded;
    if (const TStrongObjectPtr<UObject> *Known = Loaded.Find(Path))
        return Known->Get();
    UObject *Found = LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn);
    if (!Found)
    {
#if WITH_EDITOR
        // A build's first editor run is the one that imports them, and an error would fail it.
        UE_LOG(LogFactoryVibecoder, Warning, TEXT("No %s yet"), *Path);
#else
        UE_LOG(LogFactoryVibecoder, Error, TEXT("Could not load %s; what needs it shows without it"), *Path);
#endif
    }
    Loaded.Add(Path, TStrongObjectPtr<UObject>(Found));
    return Found;
}

TArray<FItemAmount> VibeAssets::Parts(std::initializer_list<TPair<const TCHAR *, int32>> Wanted)
{
    TArray<FItemAmount> Out;
    for (const auto &[Name, Amount] : Wanted)
        if (UClass *Item = LoadClass<UFGItemDescriptor>(nullptr, *FString::Printf(TEXT("/Game/FactoryGame/Resource/Parts/%s/Desc_%s.Desc_%s_C"), Name, Name, Name)))
        {
            Item->AddToRoot(); // only our class defaults point at it
            Out.Add(FItemAmount(Item, Amount));
        }
        else
            UE_LOG(LogFactoryVibecoder, Error, TEXT("No such item: %s; left out of a cost"), Name);
    return Out;
}

namespace VibeTerminalParts
{
using VibeAssets::Our;
// assets/models.json, in cm: the front is +Y.
const FVector ScreenCentre(0., 0., 114.);
const FVector2D ScreenSize(64., 48.);
const FRotator ScreenLook(10., 90., 0.);
constexpr double ScreenGap = .3; // in front of the glass
const FVector PowerAt(-51., -32., 90.);
const FBox Room(FVector(-60., -60., 0.), FVector(60., 50., 159.));

UMaterialInterface *Light(bool bOn)
{
    return Our<UMaterialInterface>(bOn ? TEXT("Models/MI_VibeTerminalLightOn") : TEXT("Models/MI_VibeTerminalLightOff"));
}

UTexture2D *Icon(int32 Size) { return Our<UTexture2D>(FString::Printf(TEXT("Icons/T_VibeTerminal_%d"), Size)); }
} // namespace VibeTerminalParts

AVibeTerminal::AVibeTerminal()
{
    using namespace VibeTerminalParts;
    bReplicates = true;
    mDisplayName = NSLOCTEXT("FactoryVibecoder", "Terminal", "Vibe Terminal");
    mDescription = NSLOCTEXT("FactoryVibecoder", "TerminalDescription",
                             "Talk to an AI that can see your factory, change it and build in it. It asks first. Needs your own API key, and coffee.");
    mIsUseable = true;
    mInteractWidgetSoftClass = UVibeWindow::StaticClass();
    mHologramClass = AFGFactoryHologram::StaticClass();
    mPowerConsumption = Megawatts;
    mCanChangePotential = false;
    mCanChangeProductionBoost = false;
    mFactoryTickFunction.bCanEverTick = true;
    mAllowColoring = true;
    mAllowPatterning = true;
    mShouldApplyCustomizationData = true;
    if (!RootComponent)
        SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("VibeRoot")));
    FFGClearanceData Clearance;
    Clearance.ClearanceBox = Room;
    mClearanceData = {Clearance};
    Model = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MainMesh"));
    Model->SetupAttachment(RootComponent);
    Model->SetStaticMesh(Our<UStaticMesh>(TEXT("Models/SM_VibeTerminal")));
    Model->SetCollisionProfileName(TEXT("BlockAll"));
    Model->SetMobility(EComponentMobility::Static);
    // None past 250 m, and no far shadows.
    Model->LDMaxDrawDistance = Model->CachedMaxDrawDistance = 25000.f;
    Model->bCastFarShadow = false;
    if (Model->GetStaticMesh())
        Model->SetMaterialByName(TEXT("light"), Light(false));
    else
        Light(false);
    Light(true); // loaded by now, not in the middle of a game
    Power = CreateDefaultSubobject<UFGPowerConnectionComponent>(TEXT("PowerConnection"));
    Power->SetupAttachment(RootComponent);
    Power->SetRelativeLocation(PowerAt);
}

void AVibeTerminal::BeginPlay()
{
    using namespace VibeTerminalParts;
    Super::BeginPlay();
    // The game doesn't join a native building's connection to its power info (as Teleport Logistics found).
    if (auto *Info = GetPowerInfo(); Info && Power && Power->GetPowerInfo() != Info)
        Power->SetPowerInfo(Info);
    if (GetNetMode() == NM_DedicatedServer)
        return;
    Screen = UVibeScreen::Make(this, ScreenCentre + ScreenLook.Vector() * ScreenGap, ScreenLook, ScreenSize);
    GetWorldTimerManager().SetTimer(Timer, this, &AVibeTerminal::Refresh, .5f, true, .01f);
}

void AVibeTerminal::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(Timer);
    Super::EndPlay(Reason);
}

void AVibeTerminal::OnBuildEffectFinished()
{
    Super::OnBuildEffectFinished();
    bShownOn.Reset(); // the effect may put back the materials it began with
}

bool AVibeTerminal::IsOn() const
{
    const UFGPowerInfoComponent *Info = GetPowerInfo();
    return !IsProductionPaused() && (VibeTools::NoPowerNeeded(this) || (Info && Info->IsConnected() && Info->HasPower() && !Info->IsFuseTriggered()));
}

void AVibeTerminal::Refresh()
{
    const bool bOn = IsOn();
    if (bShownOn.IsSet() && *bShownOn == bOn)
        return;
    bShownOn = bOn;
    if (UMaterialInterface *Material = VibeTerminalParts::Light(bOn))
        Model->SetMaterialByName(TEXT("light"), Material);
    if (Screen)
        Screen->SetOn(bOn);
}

void AVibeTerminal::UpdateUseState_Implementation(AFGCharacterPlayer *, const FVector &, UPrimitiveComponent *, FUseState &State)
{
    State.SetUseState(UFGUseState_Valid::StaticClass()); // also without power: the settings still work
}

void UVibeTerminalDescriptor::SetUp()
{
    using namespace VibeTerminalParts;
    auto *Entry = GetMutableDefault<UVibeTerminalDescriptor>();
    const auto *Building = GetDefault<AVibeTerminal>();
    Entry->mBuildableClass = AVibeTerminal::StaticClass();
    Entry->mUseDisplayNameAndDescription = true;
    Entry->mDisplayName = Building->mDisplayName;
    Entry->mDescription = Building->mDescription;
    Entry->mSmallIcon = Icon(256);
    Entry->mPersistentBigIcon = Icon(512);
    if (UClass *Mam = LoadClass<UFGItemDescriptor>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/Mam/Desc_Mam.Desc_Mam_C")))
    {
        for (const TCHAR *Name : {TEXT("mCategory"), TEXT("mSubCategories"), TEXT("mMenuPriority")})
            if (const FProperty *Property = UFGItemDescriptor::StaticClass()->FindPropertyByName(Name))
                Property->CopyCompleteValue_InContainer(Entry, Mam->GetDefaultObject());
        Entry->mMenuPriority += .01f;
        // Only our class defaults point at these. Unloaded between the main menu and a server, they crash the game when the build menu opens.
        Entry->mSubCategories.RemoveAll([](const TSubclassOf<UFGCategory> &Each) { return !Each; });
        for (UClass *Section : Entry->mSubCategories)
            Section->AddToRoot();
        if (UClass *Category = Entry->mCategory)
            Category->AddToRoot();
    }
    else
        UE_LOG(LogFactoryVibecoder, Error, TEXT("Could not load the MAM's build menu entry; the terminal has no place in the menu"));

    GetMutableDefault<UVibeTerminalRecipe>()->mIngredients = VibeAssets::Parts({{TEXT("IronPlate"), 10}, {TEXT("Cable"), 5}, {TEXT("Wire"), 20}});
    UVibePhoneDescriptor::SetUp();
}

UVibeTerminalRecipe::UVibeTerminalRecipe()
{
    mProduct = {FItemAmount(UVibeTerminalDescriptor::StaticClass(), 1)};
    mManufactoringDuration = 1;
    mProducedIn.Add(TSoftClassPtr<UObject>(FSoftObjectPath(TEXT("/Game/FactoryGame/Equipment/BuildGun/BP_BuildGun.BP_BuildGun_C"))));
}

UVibeUnlock::UVibeUnlock() { mRecipes = {UVibeTerminalRecipe::StaticClass(), UVibePhoneRecipe::StaticClass()}; }

UVibeSchematic::UVibeSchematic()
{
    mType = ESchematicType::EST_Custom;
    mDisplayName = NSLOCTEXT("FactoryVibecoder", "Schematic", "Factory Vibecoder");
    mTechTier = 0;
    mUnlocks.Add(CreateDefaultSubobject<UVibeUnlock>(TEXT("VibeRecipes")));
}

void UVibeSchematic::AddMissing(UWorld *World)
{
    auto *Recipes = AFGRecipeManager::Get(World);
    if (!Recipes)
        return;
    for (const TSubclassOf<UFGRecipe> &Recipe : GetDefault<UVibeUnlock>()->GetRecipesToUnlock())
        if (!Recipes->IsRecipeAvailable(Recipe))
            Recipes->AddAvailableRecipe(Recipe);
}
