// The eyes and hands that work on the world: all of them run on the server, on the game thread, in one call. A look walks the list of
// buildings once (foundations, walls and beams are not in it); only what is listed is worked out in full.
#include "AbstractInstanceManager.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableConveyorAttachment.h"
#include "Buildables/FGBuildableConveyorBase.h"
#include "Buildables/FGBuildableFactory.h"
#include "Buildables/FGBuildableFrackingActivator.h"
#include "Buildables/FGBuildableFrackingExtractor.h"
#include "Buildables/FGBuildableGenerator.h"
#include "Buildables/FGBuildableGeneratorFuel.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Buildables/FGBuildableManufacturerVariablePower.h"
#include "Buildables/FGBuildablePipeReservoir.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Buildables/FGBuildablePipelineAttachment.h"
#include "Buildables/FGBuildablePowerPole.h"
#include "Buildables/FGBuildableResourceExtractor.h"
#include "Buildables/FGBuildableStorage.h"
#include "Buildables/FGBuildableWidgetSign.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Equipment/FGBuildGun.h"
#include "FGBuildableSubsystem.h"
#include "FGCategory.h"
#include "FGCentralStorageSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGFactoryConnectionComponent.h"
#include "FGGamePhase.h"
#include "FGGamePhaseManager.h"
#include "FGInventoryComponent.h"
#include "FGInventoryLibrary.h"
#include "FGMapManager.h"
#include "FGPipeConnectionComponent.h"
#include "FGPlayerController.h"
#include "FGPowerCircuit.h"
#include "FGGameState.h"
#include "FGPowerInfoComponent.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGSchematic.h"
#include "FGSchematicManager.h"
#include "FGSignInterface.h"
#include "FGSignLibrary.h"
#include "FGSignTypes.h"
#include "FGUnlockSubsystem.h"
#include "FGWorkBench.h"
#include "Resources/FGExtractableResourceInterface.h"
#include "Resources/FGItemDescriptor.h"
#include "Resources/FGResourceDescriptor.h"
#include "Resources/FGResourceNode.h"
#include "Resources/FGResourceNodeBase.h"
#include "Interfaces/IPluginManager.h"
#include "ModLoading/ModLoadingLibrary.h"
#include "Resources/FGBuildingDescriptor.h"
#include "Unlocks/FGUnlockRecipe.h"
#include "VibeBuild.h"
#include "VibeMods.h"
#include "VibeTools.h"

namespace VibeToolsLook
{
FVibeTool Tool(); // VibeToolsLook.cpp
}

// --- Ids -------------------------------------------------------------------------------------------------------------------

namespace VibeIds
{
namespace
{
// Never emptied, also not for the next world, so an old id never comes to mean another building.
TMap<TWeakObjectPtr<const AActor>, int32> Numbers;
TArray<TWeakObjectPtr<const AActor>> Buildings; // by number, from 1
} // namespace

FString Of(const AActor *Building)
{
    if (!IsValid(Building))
        return TEXT("none");
    int32 &Number = Numbers.FindOrAdd(Building);
    if (!Number)
        Number = Buildings.Add(Building) + 1;
    return FString::Printf(TEXT("m%d"), Number);
}

AFGBuildable *Find(const UWorld *World, const FString &Id)
{
    if (Id.Len() < 2 || Id.Len() > 9 || Id[0] != 'm')
        return nullptr;
    int32 Number = 0;
    for (int32 At = 1; At < Id.Len(); ++At)
    {
        if (Id[At] < '0' || Id[At] > '9')
            return nullptr;
        Number = Number * 10 + (Id[At] - '0');
    }
    if (!Buildings.IsValidIndex(Number - 1))
        return nullptr;
    auto *Building = const_cast<AFGBuildable *>(Cast<AFGBuildable>(Buildings[Number - 1].Get()));
    return IsValid(Building) && Building->GetWorld() == World && !Building->GetIsDismantled() ? Building : nullptr;
}
} // namespace VibeIds

namespace VibeToolsWorld
{
FString OneLine(const FString &Text, int32 Max);
}

// --- Mods ------------------------------------------------------------------------------------------------------------------

const TArray<VibeTools::FMod> &VibeTools::Mods()
{
    static const TArray<FMod> All = [] {
        TArray<FMod> Out;
        for (const TSharedRef<IPlugin> &Each : IPluginManager::Get().GetEnabledPlugins())
            if (UModLoadingLibrary::IsPluginAMod(*Each) && Each->GetName() != TEXT("SML"))
            {
                const FPluginDescriptor &Its = Each->GetDescriptor();
                FMod &Mod = Out.AddDefaulted_GetRef();
                Mod.Id = Each->GetName();
                Mod.Name = VibeToolsWorld::OneLine(Its.FriendlyName.IsEmpty() ? Mod.Id : Its.FriendlyName, 60);
                Mod.Info = VibeToolsWorld::OneLine(Its.Description, 600);
                for (const VibeMods::FNote &Note : VibeMods::Notes)
                    if (Mod.Id == Note.Mod)
                        Mod.Use = Note.Says;
            }
        Out.Sort([](const FMod &A, const FMod &B) { return A.Name < B.Name; });
        return Out;
    }();
    return All;
}

bool VibeTools::NoPowerNeeded(const UObject *In)
{
    const UWorld *World = In ? In->GetWorld() : nullptr;
    const auto *State = World ? World->GetGameState<AFGGameState>() : nullptr;
    return State && State->GetCheatNoPower();
}

const VibeTools::FMod *VibeTools::ModOf(const UClass *Class)
{
    if (!Class)
        return nullptr;
    // "/Script/<module>" for a class in code, "/<plugin>/..." for a Blueprint. By package, as a big factory asks this for every building.
    static TMap<FName, const FMod *> Known;
    const FName Package = Class->GetPackage()->GetFName();
    if (const FMod *const *Found = Known.Find(Package))
        return *Found;
    FString Id = Package.ToString();
    if (Id.RemoveFromStart(TEXT("/Script/")))
    {
        const FName Module(*Id);
        for (const FMod &Mod : Mods())
            if (const TSharedPtr<IPlugin> Its = IPluginManager::Get().FindPlugin(Mod.Id); Its && Its->GetDescriptor().Modules.ContainsByPredicate([&](const FModuleDescriptor &Each) { return Each.Name == Module; }))
                Id = Mod.Id;
    }
    else
    {
        Id.RemoveFromStart(TEXT("/"));
        int32 Slash = INDEX_NONE;
        if (Id.FindChar(TEXT('/'), Slash))
            Id.LeftInline(Slash);
    }
    return Known.Add(Package, Mods().FindByPredicate([&Id](const FMod &Mod) { return Mod.Id == Id; }));
}

namespace VibeToolsWorld
{
using FItem = TSubclassOf<UFGItemDescriptor>;
using FResult = FVibeToolResult;

// --- Words -----------------------------------------------------------------------------------------------------------------

/** One line, without control characters, of at most Max. For text from the AI and text found in the world. */
FString OneLine(const FString &Text, int32 Max)
{
    FString Out;
    for (const TCHAR Char : Text)
        Out.AppendChar(Char < 0x20 || (Char >= 0x7F && Char <= 0x9F) ? TEXT(' ') : Char);
    Out.TrimStartAndEndInline();
    Out.LeftInline(Max);
    if (!Out.IsEmpty() && StringConv::IsHighSurrogate(Out[Out.Len() - 1])) // not half of an emoji
        Out.LeftChopInline(1);
    return Out;
}

/** At most one decimal, and none when it is whole. */
FString Num(double Value) { return FMath::IsFinite(Value) ? FString::SanitizeFloat(FMath::RoundToDouble(Value * 10.) / 10., 0) : FString(TEXT("?")); }
FString NameOf(FItem Item) { return Item ? UFGItemDescriptor::GetItemName(Item).ToString() : FString(TEXT("nothing")); }
FString NameOf(const AFGBuildable &Building) { return Building.mDisplayName.IsEmpty() ? Building.GetClass()->GetName() : Building.mDisplayName.ToString(); }
FString NameOf(TSubclassOf<UFGRecipe> Recipe) { return Recipe ? UFGRecipe::GetRecipeName(Recipe).ToString() : FString(TEXT("no recipe")); }

bool IsFluid(FItem Item)
{
    const EResourceForm Form = UFGItemDescriptor::GetForm(Item);
    return Form == EResourceForm::RF_LIQUID || Form == EResourceForm::RF_GAS;
}
/** The game counts fluids in litres; it shows cubic metres. */
FString CountText(FItem Item, double Raw) { return IsFluid(Item) ? Num(Raw / 1000.) + TEXT(" m3") : Num(Raw); }
FString AmountText(FItem Item, double Raw) { return CountText(Item, Raw) + TEXT(" ") + NameOf(Item); }

FString PlaceText(const FVector &At) { return FString::Printf(TEXT("x %.1f, y %.1f, z %.1f"), At.X / 100., At.Y / 100., At.Z / 100.); }
FString Metres(double Cm) { return Num(Cm / 100.) + TEXT(" m"); }

/** "Constructor m12". */
FString Called(const AFGBuildable &Building)
{
    const VibeTools::FMod *Mod = VibeTools::ModOf(Building.GetClass());
    return NameOf(Building) + TEXT(" ") + VibeIds::Of(&Building) + (Mod ? TEXT(" [") + Mod->Name + TEXT("]") : FString());
}

/** How well Text answers to the words of Want: for each word 2, or 1 if only its beginning is there ("teleporter" in "Teleport Logistics"), and Missing
 *  counts those that aren't. */
int32 Words(const FString &Want, const FString &Text, int32 &Missing)
{
    int32 Out = 0;
    FString Word;
    for (int32 Index = 0; Index <= Want.Len(); ++Index)
    {
        if (Index < Want.Len() && FChar::IsAlnum(Want[Index]))
        {
            Word.AppendChar(Want[Index]);
            continue;
        }
        if (!Word.IsEmpty())
        {
            const int32 Fits = Text.Contains(Word) ? 2 : Word.Len() > 6 && Text.Contains(Word.Left(6)) ? 1 : 0;
            Out += Fits;
            Missing += !Fits;
        }
        Word.Reset();
    }
    return Out;
}

/** Part of the name the player sees or, as that can be in their language, of the class name. Of a mod's building also words from those and the mod's
 *  name: "item input teleporter" is Teleport Logistics' "Item (In)". */
bool Named(const AFGBuildable &Building, const FString &Filter)
{
    if (Filter.IsEmpty() || Building.mDisplayName.ToString().Contains(Filter) || Building.GetClass()->GetName().Contains(Filter))
        return true;
    const VibeTools::FMod *Mod = VibeTools::ModOf(Building.GetClass());
    int32 Missing = 0;
    return Mod && Words(Filter, NameOf(Building) + TEXT(" ") + Building.GetClass()->GetName() + TEXT(" ") + Mod->Name, Missing) && !Missing;
}
bool Named(FItem Item, const FString &Filter) { return Filter.IsEmpty() || (Item && (NameOf(Item).Contains(Filter) || Item->GetName().Contains(Filter))); }

FString GetText(const FJsonObject &Input, const TCHAR *Field)
{
    FString Out;
    Input.TryGetStringField(Field, Out);
    return Out.TrimStartAndEnd();
}
double GetNumber(const FJsonObject &Input, const TCHAR *Field, double Otherwise)
{
    double Out = Otherwise;
    return Input.TryGetNumberField(Field, Out) ? Out : Otherwise;
}

// --- What a building does --------------------------------------------------------------------------------------------------

/** Every building there is now. The list itself can hold ones that are on their way out. */
template <typename F> void ForEach(const UWorld &World, F Do)
{
    if (const auto *Subsystem = AFGBuildableSubsystem::Get(const_cast<UWorld *>(&World)))
        for (AFGBuildable *Building : Subsystem->GetAllBuildablesRef())
            if (IsValid(Building) && !Building->GetIsDismantled())
                Do(*Building);
}

/** What the player calls a machine: it makes items, fluids or power. These, and only these, have a standby button. */
const AFGBuildableFactory *AsMachine(const AFGBuildable &Building)
{
    return Building.IsA<AFGBuildableManufacturer>() || Building.IsA<AFGBuildableResourceExtractorBase>() || Building.IsA<AFGBuildableGenerator>() ? Cast<AFGBuildableFactory>(&Building) : nullptr;
}

enum class EDoes : uint8
{
    Running,
    Idle,
    Paused,
    NoPower,
    Num
};
const TCHAR *const DoesNames[] = {TEXT("running"), TEXT("idle"), TEXT("paused"), TEXT("no_power")};

EDoes Does(const AFGBuildableFactory &Machine)
{
    if (Machine.IsProductionPaused())
        return EDoes::Paused;
    if (VibeTools::NoPowerNeeded(&Machine))
        return Machine.IsProducing() ? EDoes::Running : EDoes::Idle;
    const UFGPowerInfoComponent *Power = Machine.GetPowerInfo();
    // HasPower() is only brought up to date when the building ticks.
    const bool bLive = Machine.HasPower() || (Power && Power->IsConnected() && Power->HasPower() && !Power->IsFuseTriggered());
    if ((Machine.RunsOnPower() && !bLive) || (Machine.IsA<AFGBuildableGenerator>() && Power && Power->IsFuseTriggered()))
        return EDoes::NoPower;
    return Machine.IsProducing() ? EDoes::Running : EDoes::Idle;
}

/** "" while it runs. */
FString WhyStopped(const AFGBuildableFactory &Machine)
{
    const EDoes State = Does(Machine);
    if (State == EDoes::Running)
        return FString();
    if (State == EDoes::Paused)
        return TEXT("put on standby");
    if (State == EDoes::NoPower)
    {
        const UFGPowerInfoComponent *Power = Machine.GetPowerInfo();
        return !Power || !Power->IsConnected() ? TEXT("not connected to power") : Power->IsFuseTriggered() ? TEXT("fuse blown") : TEXT("no power on its circuit");
    }
    if (const auto *Maker = Cast<AFGBuildableManufacturer>(&Machine))
    {
        const TSubclassOf<UFGRecipe> Recipe = Maker->GetCurrentRecipe();
        if (!Recipe)
            return TEXT("no recipe set");
        if (const UFGInventoryComponent *In = Maker->GetInputInventory())
            for (const FItemAmount &Need : UFGRecipe::GetIngredients(Maker, Recipe))
                if (In->GetNumItems(Need.ItemClass) < Need.Amount)
                    return TEXT("missing ") + NameOf(Need.ItemClass);
        return TEXT("output full");
    }
    if (const auto *Burner = Cast<AFGBuildableGeneratorFuel>(&Machine))
        return !Burner->HasFuel() ? FString(TEXT("no fuel"))
               : Burner->GetRequiresSupplementalResource() && !Burner->HasSupplementalResource() ? TEXT("missing ") + NameOf(Burner->GetSupplementalResourceClass())
                                                                                                 : FString(TEXT("not needed, or just starting"));
    if (Machine.IsA<AFGBuildableResourceExtractor>() && !Machine.IsA<AFGBuildableFrackingExtractor>())
        return TEXT("output full");
    return TEXT("idle");
}

/** What it makes: its recipe's name, or the resource or fuel. */
FString Making(const AFGBuildableFactory &Machine)
{
    if (const auto *Maker = Cast<AFGBuildableManufacturer>(&Machine))
        return NameOf(Maker->GetCurrentRecipe());
    if (const auto *Digger = Cast<AFGBuildableResourceExtractorBase>(&Machine))
    {
        const IFGExtractableResourceInterface *Resource = Digger->GetExtractableResource().GetInterface();
        return Resource ? NameOf(FItem(Resource->GetResourceClass())) : FString(TEXT("no resource"));
    }
    const auto *Burner = Cast<AFGBuildableGeneratorFuel>(&Machine);
    return Burner && Burner->GetCurrentFuelClass() ? TEXT("burning ") + NameOf(Burner->GetCurrentFuelClass()) : FString(TEXT("power"));
}

/** A line with all there is to know about a machine. From: where the player is, if anywhere. */
FString DescribeMachine(const AFGBuildableFactory &Machine, const TOptional<FVector> &From)
{
    const FString Why = WhyStopped(Machine);
    FString Out = FString::Printf(TEXT("%s: %s, %s%s"), *Called(Machine), *Making(Machine), DoesNames[int32(Does(Machine))], Why.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Why));
    if (Machine.GetCanChangePotential())
        Out += FString::Printf(TEXT(", clock %s%% (shards allow %s%%)"), *Num(Machine.GetPendingPotential() * 100.), *Num(Machine.GetCurrentMaxPotential() * 100.));
    const float Productivity = Machine.GetProductivity();
    if (!Machine.IsA<AFGBuildableGenerator>())
        Out += FString::Printf(TEXT(", productivity %s%%"), *Num(Productivity * 100.));
    if (const auto *Maker = Cast<AFGBuildableManufacturer>(&Machine); Maker && Maker->GetCurrentRecipe())
    {
        const float Cycle = Maker->GetProductionCycleTime(); // at its clock speed
        const double PerMinute = Cycle > 0.f ? 60. / Cycle : 0.;
        TArray<FString> In, Made;
        for (const FItemAmount &Need : UFGRecipe::GetIngredients(Maker, Maker->GetCurrentRecipe()))
            In.Add(FString::Printf(TEXT("%s at %s/min (holds %s)"), *NameOf(Need.ItemClass), *CountText(Need.ItemClass, Need.Amount * PerMinute),
                                   *CountText(Need.ItemClass, Maker->GetInputInventory() ? Maker->GetInputInventory()->GetNumItems(Need.ItemClass) : 0)));
        for (const FItemAmount &Gives : UFGRecipe::GetProducts(Maker->GetCurrentRecipe()))
            Made.Add(FString::Printf(TEXT("%s at %s/min (%s waiting)"), *NameOf(Gives.ItemClass), *CountText(Gives.ItemClass, Gives.Amount * PerMinute * Maker->GetCurrentProductionBoost()),
                                     *CountText(Gives.ItemClass, Maker->GetOutputInventory() ? Maker->GetOutputInventory()->GetNumItems(Gives.ItemClass) : 0)));
        Out += TEXT("; uses ") + (In.IsEmpty() ? FString(TEXT("nothing")) : FString::Join(In, TEXT(", "))) + TEXT("; makes ") + FString::Join(Made, TEXT(", "));
    }
    else if (const auto *Digger = Cast<AFGBuildableResourceExtractor>(&Machine))
    {
        const IFGExtractableResourceInterface *Resource = Digger->GetExtractableResource().GetInterface();
        Out += FString::Printf(TEXT("; makes %s%s/min"), *Num(Digger->GetExtractionPerMinute()), Resource && IsFluid(Resource->GetResourceClass()) ? TEXT(" m3") : TEXT(""));
    }
    else if (const auto *Well = Cast<AFGBuildableFrackingActivator>(&Machine))
        Out += FString::Printf(TEXT("; %d of %d wells have an extractor"), Well->GetConnectedExtractorCount(), Well->GetSatelliteNodeCount());
    const UFGPowerInfoComponent *Power = Machine.GetPowerInfo();
    if (const auto *Generator = Cast<AFGBuildableGenerator>(&Machine))
    {
        Out += FString::Printf(TEXT("; gives %s of %s MW"), *Num(Power ? Power->GetBaseProduction() + Power->GetRegulatedDynamicProduction() : 0.), *Num(Generator->GetPowerProductionCapacity()));
        const auto *Burner = Cast<AFGBuildableGeneratorFuel>(Generator);
        if (Burner && Burner->GetFuelInventory() && Burner->GetCurrentFuelClass())
            Out += TEXT("; holds ") + AmountText(Burner->GetCurrentFuelClass(), Burner->GetFuelInventory()->GetNumItems(Burner->GetCurrentFuelClass()));
        if (Burner && Burner->GetFuelInventory() && Burner->GetRequiresSupplementalResource())
            Out += TEXT(" and ") + AmountText(Burner->GetSupplementalResourceClass(), Burner->GetFuelInventory()->GetNumItems(Burner->GetSupplementalResourceClass()));
    }
    else if (Power)
        Out += FString::Printf(TEXT("; draws %s MW"), *Num(Power->GetActualConsumption()));
    Out += TEXT("; at ") + PlaceText(Machine.GetActorLocation());
    if (From)
        Out += TEXT(", ") + Metres(FVector::Dist(*From, Machine.GetActorLocation())) + TEXT(" away");
    return Out;
}

TOptional<FVector> PlaceOf(const FVibeCaller &Caller)
{
    const AFGCharacterPlayer *Character = Caller.Character();
    return Character ? TOptional<FVector>(Character->GetActorLocation()) : TOptional<FVector>();
}
FResult NoBody() { return FResult::Error(TEXT("The player has no body right now (dead or still spawning). Try again in a moment.")); }

// --- Power -----------------------------------------------------------------------------------------------------------------

struct FGrid
{
    int32 Users = 0, Generators = 0;
    const AFGBuildable *Nearest = nullptr;
    double NearestSq = MAX_dbl;
    TMap<UClass *, TPair<int32, double>> Draws; // buildings of a kind, and their MW
};

/** Notes a building on its circuit. False if it wants power and has no wire. */
bool AddToGrid(TMap<UFGPowerCircuit *, FGrid> &Grids, const AFGBuildable &Building, const TOptional<FVector> &From)
{
    const auto *Factory = Cast<AFGBuildableFactory>(&Building);
    const auto *Pole = Cast<AFGBuildablePowerPole>(&Building);
    const UFGPowerInfoComponent *Power = Factory ? Factory->GetPowerInfo() : nullptr;
    UFGPowerCircuit *Circuit = Power ? Power->GetPowerCircuit() : Pole ? Pole->GetPowerCircuit() : nullptr;
    if (!Circuit)
        return !Factory || !Factory->RunsOnPower() || VibeTools::NoPowerNeeded(&Building);
    FGrid &Grid = Grids.FindOrAdd(Circuit);
    const double Sq = From ? FVector::DistSquared(*From, Building.GetActorLocation()) : 0.;
    if (Sq < Grid.NearestSq)
    {
        Grid.NearestSq = Sq;
        Grid.Nearest = &Building;
    }
    if (Building.IsA<AFGBuildableGenerator>())
        ++Grid.Generators;
    else if (Factory && Factory->RunsOnPower())
    {
        ++Grid.Users;
        TPair<int32, double> &Draw = Grid.Draws.FindOrAdd(Building.GetClass());
        ++Draw.Key;
        Draw.Value += Power->GetActualConsumption();
    }
    return true;
}

FString KindName(const UClass *Class) { return NameOf(*Class->GetDefaultObject<AFGBuildable>()); }

/** A line for each circuit that has something on it, the biggest user first. */
TArray<FString> GridLines(TMap<UFGPowerCircuit *, FGrid> &Grids, bool bDraws)
{
    TArray<TPair<double, FString>> Lines;
    for (auto &[Circuit, Grid] : Grids)
    {
        if (!Grid.Users && !Grid.Generators)
            continue;
        FPowerCircuitStats Stats;
        Circuit->GetStats(Stats);
        FString Out = FString::Printf(TEXT("circuit %d (group %d): %s%s of %s MW capacity made, %s MW used, %s MW if everything ran at once; %d users, %d generators; nearest is %s"), Circuit->GetCircuitID(),
                                      Circuit->GetCircuitGroupID(), Circuit->IsFuseTriggered() ? TEXT("FUSE BLOWN, ") : TEXT(""), *Num(Stats.PowerProduced), *Num(Stats.PowerProductionCapacity), *Num(Stats.PowerConsumed),
                                      *Num(Stats.MaximumPowerConsumption), Grid.Users, Grid.Generators, *Called(*Grid.Nearest));
        if (Circuit->HasBatteries())
            Out += FString::Printf(TEXT("; batteries hold %s of %s MWh, %s MW"), *Num(Circuit->GetBatterySumPowerStore()), *Num(Circuit->GetBatterySumPowerStoreCapacity()),
                                   Stats.BatteryPowerInput < 0.f ? *(TEXT("giving ") + Num(-Stats.BatteryPowerInput)) : *(TEXT("taking ") + Num(Stats.BatteryPowerInput)));
        if (bDraws)
        {
            Grid.Draws.ValueSort([](const auto &A, const auto &B) { return A.Value > B.Value; });
            TArray<FString> Top;
            for (const auto &[Class, Draw] : Grid.Draws)
                if (Top.Num() < 6)
                    Top.Add(FString::Printf(TEXT("%d x %s %s MW"), Draw.Key, *KindName(Class), *Num(Draw.Value)));
            if (Top.Num())
                Out += TEXT("; biggest users: ") + FString::Join(Top, TEXT(", "));
        }
        Lines.Emplace(Stats.PowerConsumed, MoveTemp(Out));
    }
    Lines.StableSort([](const auto &A, const auto &B) { return A.Key > B.Key; });
    TArray<FString> Out;
    for (auto &[Used, Says] : Lines)
        Out.Add(MoveTemp(Says));
    return Out;
}

// --- Eyes ------------------------------------------------------------------------------------------------------------------

FResult SeeFactory(const FVibeCaller &Caller, UWorld &World, const FJsonObject &)
{
    struct FKind
    {
        int32 Count = 0;
        int32 By[int32(EDoes::Num)] = {};
        double Productivity = 0.;
        bool bMachine = false;
    };
    struct FCause
    {
        int32 Count = 0;
        TArray<const AFGBuildable *> Some;
    };
    TMap<UClass *, FKind> Kinds;
    TMap<FString, FCause> Causes;
    TMap<UFGPowerCircuit *, FGrid> Grids;
    const TOptional<FVector> From = PlaceOf(Caller);
    int32 Machines = 0, Stopped = 0, NoWire = 0;
    ForEach(World, [&](const AFGBuildable &Building) {
        FKind &Kind = Kinds.FindOrAdd(Building.GetClass());
        ++Kind.Count;
        NoWire += !AddToGrid(Grids, Building, From);
        const AFGBuildableFactory *Its = AsMachine(Building);
        if (!Its)
            return;
        ++Machines;
        Kind.bMachine = true;
        const EDoes State = Does(*Its);
        ++Kind.By[int32(State)];
        Kind.Productivity += Its->GetProductivity();
        if (State == EDoes::Running)
            return;
        ++Stopped;
        FCause &Cause = Causes.FindOrAdd(FString::Printf(TEXT("%s, %s: %s"), *NameOf(Building), *Making(*Its), *WhyStopped(*Its)));
        ++Cause.Count;
        if (Cause.Some.Num() < 4)
            Cause.Some.Add(&Building);
    });

    // The stopped ones and the power come first: what doesn't fit is cut from the end.
    TArray<FString> Lines;
    Causes.ValueStableSort([](const FCause &A, const FCause &B) { return A.Count > B.Count; });
    Lines.Add(Causes.IsEmpty() ? TEXT("No machine is stopped.") : TEXT("Stopped machines by cause (a machine that waits a moment between two cycles counts too):"));
    int32 Listed = 0;
    for (const auto &[Why, Cause] : Causes)
    {
        if (++Listed > 60)
        {
            Lines.Add(FString::Printf(TEXT("- and %d more causes"), Causes.Num() - 60));
            break;
        }
        TArray<FString> Some;
        for (const AFGBuildable *Building : Cause.Some)
            Some.Add(VibeIds::Of(Building));
        Lines.Add(FString::Printf(TEXT("- %d x %s (%s%s)"), Cause.Count, *Why, *FString::Join(Some, TEXT(", ")), Cause.Count > Cause.Some.Num() ? TEXT(", ...") : TEXT("")));
    }
    TArray<FString> Power = GridLines(Grids, false);
    Lines.Add(FString::Printf(TEXT("Power: %d circuits in use, %d buildings that need power have no wire."), Power.Num(), NoWire));
    for (int32 Index = 0; Index < FMath::Min(Power.Num(), 15); ++Index)
        Lines.Add(TEXT("- ") + Power[Index]);
    if (Power.Num() > 15)
        Lines.Add(FString::Printf(TEXT("- and %d smaller ones; see the power tool"), Power.Num() - 15));
    Kinds.ValueStableSort([](const FKind &A, const FKind &B) { return A.bMachine != B.bMachine ? A.bMachine : A.Count > B.Count; });
    Lines.Add(TEXT("Buildings by kind:"));
    for (const auto &[Class, Kind] : Kinds)
    {
        FString Out = FString::Printf(TEXT("- %d x %s"), Kind.Count, *KindName(Class));
        if (Kind.bMachine)
        {
            for (int32 State = 0; State < int32(EDoes::Num); ++State)
                if (Kind.By[State])
                    Out += FString::Printf(TEXT(", %d %s"), Kind.By[State], DoesNames[State]);
            if (!Class->IsChildOf<AFGBuildableGenerator>())
                Out += FString::Printf(TEXT(", average productivity %s%%"), *Num(100. * Kind.Productivity / Kind.Count));
        }
        Lines.Add(MoveTemp(Out));
    }
    return FResult::List(FString::Printf(TEXT("%d machines, %d of them stopped."), Machines, Stopped), Lines);
}

FResult SeeMachines(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input)
{
    const TOptional<FVector> From = PlaceOf(Caller);
    if (const FString Id = GetText(Input, TEXT("id")); !Id.IsEmpty())
    {
        const AFGBuildable *Building = VibeIds::Find(&World, Id);
        if (!Building)
            return FResult::Error(FString::Printf(TEXT("There is no building %s, or not any more."), *OneLine(Id, 20)));
        const AFGBuildableFactory *Its = AsMachine(*Building);
        return Its ? FResult::Ok(DescribeMachine(*Its, From)) : FResult::Error(Called(*Building) + TEXT(" is not a machine: it makes no items, fluids or power."));
    }
    const FString Kind = GetText(Input, TEXT("name")), Recipe = GetText(Input, TEXT("recipe")), Status = GetText(Input, TEXT("status"));
    const double Within = GetNumber(Input, TEXT("within"), 0.) * 100.;
    if (Within > 0. && !From)
        return NoBody();
    TArray<TPair<double, const AFGBuildableFactory *>> Found;
    ForEach(World, [&](const AFGBuildable &Building) {
        const AFGBuildableFactory *Its = AsMachine(Building);
        if (!Its)
            return;
        const double Sq = From ? FVector::DistSquared(*From, Building.GetActorLocation()) : 0.;
        if (Within > 0. && Sq > Within * Within)
            return;
        if (!Status.IsEmpty())
        {
            const EDoes State = Does(*Its);
            if (Status.Equals(TEXT("stopped")) ? State == EDoes::Running : !Status.Equals(DoesNames[int32(State)]))
                return;
        }
        if (!Named(Building, Kind))
            return;
        if (!Recipe.IsEmpty() && !Making(*Its).Contains(Recipe))
        {
            // Not its name, but maybe what comes out of it.
            const auto *Maker = Cast<AFGBuildableManufacturer>(Its);
            if (!Maker || !Maker->GetCurrentRecipe() || !UFGRecipe::GetProducts(Maker->GetCurrentRecipe()).ContainsByPredicate([&Recipe](const FItemAmount &Gives) { return Named(Gives.ItemClass, Recipe); }))
                return;
        }
        Found.Emplace(Sq, Its);
    });
    if (Found.IsEmpty())
        return FResult::Ok(TEXT("No machine fits that. Names are matched as part of the name the game shows; factory_overview lists what there is."));
    Found.StableSort([](const auto &A, const auto &B) { return A.Key < B.Key; });
    const int32 Show = FMath::Min(Found.Num(), int32(GetNumber(Input, TEXT("limit"), 25.)));
    TArray<FString> Lines;
    for (int32 Index = 0; Index < Show; ++Index)
        Lines.Add(DescribeMachine(*Found[Index].Value, From));
    return FResult::List(FString::Printf(TEXT("%d machines fit; the nearest %d:"), Found.Num(), Show), Lines);
}

FResult SeePower(const FVibeCaller &Caller, UWorld &World, const FJsonObject &)
{
    TMap<UFGPowerCircuit *, FGrid> Grids;
    const TOptional<FVector> From = PlaceOf(Caller);
    TArray<FString> NoWire;
    ForEach(World, [&](const AFGBuildable &Building) {
        if (!AddToGrid(Grids, Building, From))
            NoWire.Add(NoWire.Num() < 20 ? Called(Building) : FString());
    });
    TArray<FString> Lines = GridLines(Grids, true);
    const FString Head = FString::Printf(TEXT("%d circuits in use. Circuits of the same group are joined by switches that are on, and share their power."), Lines.Num());
    if (NoWire.Num())
    {
        const int32 Count = NoWire.Num();
        NoWire.SetNum(FMath::Min(Count, 20));
        Lines.Insert(FString::Printf(TEXT("%d buildings that need power have no wire: %s%s"), Count, *FString::Join(NoWire, TEXT(", ")), Count > 20 ? TEXT(", ...") : TEXT("")), 0);
    }
    if (VibeTools::NoPowerNeeded(&World))
        Lines.Insert(TEXT("The game's No Power setting is on: everything runs without power, and nothing needs a power line."), 0);
    return FResult::List(Head, Lines);
}

FResult SeeStorage(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input)
{
    const TOptional<FVector> From = PlaceOf(Caller);
    if (!From)
        return NoBody();
    const FString Filter = GetText(Input, TEXT("item"));
    const double Radius = GetNumber(Input, TEXT("radius"), 100.) * 100.;
    struct FHeld
    {
        double Total = 0.;
        TMap<const AFGBuildable *, double> In;
    };
    TMap<UClass *, FHeld> Items;
    int32 Containers = 0;
    const auto Note = [&](const AFGBuildable &Building, FItem Item, double Raw) {
        if (!Item || Raw <= 0. || !Named(Item, Filter))
            return;
        FHeld &Held = Items.FindOrAdd(Item.Get());
        Held.Total += Raw;
        Held.In.FindOrAdd(&Building) += Raw;
    };
    ForEach(World, [&](AFGBuildable &Building) {
        auto *Box = Cast<AFGBuildableStorage>(&Building);
        const auto *Tank = Cast<AFGBuildablePipeReservoir>(&Building);
        if ((!Box && !Tank) || FVector::DistSquared(*From, Building.GetActorLocation()) > Radius * Radius)
            return;
        ++Containers;
        if (Tank)
            return Note(Building, Tank->GetFluidDescriptor(), Tank->GetFluidContent() * 1000.);
        if (!Box->GetStorageInventory())
            return;
        TArray<FInventoryStack> Stacks;
        Box->GetStorageInventory()->GetInventoryStacks(Stacks);
        for (const FInventoryStack &Stack : Stacks)
            Note(Building, Stack.Item.GetItemClass(), Stack.NumItems);
    });
    Items.ValueStableSort([](const FHeld &A, const FHeld &B) { return A.Total > B.Total; });
    TArray<FString> Lines;
    for (auto &[Class, Held] : Items)
    {
        const FItem Item(Class);
        Held.In.ValueStableSort([](double A, double B) { return A > B; });
        TArray<FString> Where;
        for (const auto &[Building, Raw] : Held.In)
            if (Where.Num() < 3)
                Where.Add(VibeIds::Of(Building) + TEXT(" ") + CountText(Item, Raw));
        Lines.Add(FString::Printf(TEXT("- %s: %s%s"), *AmountText(Item, Held.Total), *FString::Join(Where, TEXT(", ")), Held.In.Num() > 3 ? *FString::Printf(TEXT(", and %d more"), Held.In.Num() - 3) : TEXT("")));
    }
    if (Lines.IsEmpty())
        Lines.Add(Filter.IsEmpty() ? TEXT("- nothing") : TEXT("- none of that item"));
    const auto *Depot = AFGCentralStorageSubsystem::Get(&World);
    if (!Depot || !Depot->IsCentralStorageBuilt())
        Lines.Insert(TEXT("Dimensional Depot: none built."), 0);
    else
    {
        TArray<FItemAmount> Held;
        Depot->GetAllItemsFromCentralStorage(Held);
        Held.StableSort([](const FItemAmount &A, const FItemAmount &B) { return A.Amount > B.Amount; });
        TArray<FString> There;
        for (const FItemAmount &Item : Held)
            if (Item.Amount > 0 && Named(Item.ItemClass, Filter))
                There.Add(AmountText(Item.ItemClass, Item.Amount));
        Lines.Insert(TEXT("Dimensional Depot, usable from anywhere: ") + (There.IsEmpty() ? FString(TEXT("nothing that fits")) : FString::Join(There, TEXT(", "))), 0);
    }
    Lines.Insert(FString::Printf(TEXT("%d containers and tanks within %s:"), Containers, *Metres(Radius)), 1);
    return FResult::List(TEXT("Stored items."), Lines);
}

/** "12 Wire, 5 Cable", each item once. */
FString ListItems(const TArray<FInventoryStack> &Stacks)
{
    TMap<UClass *, int64> Items;
    for (const FInventoryStack &Stack : Stacks)
        if (Stack.HasItems())
            Items.FindOrAdd(Stack.Item.GetItemClass().Get()) += Stack.NumItems;
    TArray<FString> Out;
    for (const auto &[Class, Held] : Items)
        Out.Add(AmountText(Class, double(Held)));
    return FString::Join(Out, TEXT(", "));
}

FResult SeePlayer(const FVibeCaller &Caller, UWorld &World, const FJsonObject &)
{
    const AFGCharacterPlayer *Character = Caller.Character();
    if (!Character)
        return NoBody();
    TArray<FString> Lines;
    const double Heading = FRotator::ClampAxis(Character->GetControlRotation().Yaw + 90.); // yaw 0 is +X: east
    Lines.Add(FString::Printf(TEXT("Position: %s (metres; x is east, y is south, z is up), facing %.0f degrees on the compass (0 north, 90 east)."), *PlaceText(Character->GetActorLocation()), Heading));
    if (const UFGInventoryComponent *Pockets = Character->GetInventory())
    {
        TArray<FInventoryStack> Stacks;
        Pockets->GetInventoryStacks(Stacks);
        Lines.Add(FString::Printf(TEXT("Inventory, %d of %d slots used: %s"), Stacks.Num(), Pockets->GetSizeLinear(), Stacks.IsEmpty() ? TEXT("empty") : *ListItems(Stacks)));
    }
    if (auto *Phases = AFGGamePhaseManager::Get(&World))
    {
        const UFGGamePhase *Now = Phases->GetCurrentGamePhase(), *Next = Phases->GetTargetGamePhase();
        FString Out = TEXT("Space Elevator: reached ") + (Now ? Now->mDisplayName.ToString() : FString(TEXT("no phase")));
        if (Next)
        {
            TArray<FRemainingPhaseCost> Costs;
            Phases->GetRemainingPhaseCosts(Costs);
            TArray<FString> Left;
            for (const FRemainingPhaseCost &Cost : Costs)
                Left.Add(FString::Printf(TEXT("%d of %d %s"), Cost.RemainingCost, Cost.TotalCost, *NameOf(Cost.ItemClass)));
            Out += FString::Printf(TEXT(", working on %s; still to deliver: %s"), *Next->mDisplayName.ToString(), Left.IsEmpty() ? TEXT("nothing") : *FString::Join(Left, TEXT(", ")));
        }
        Lines.Add(MoveTemp(Out));
    }
    if (auto *Schematics = AFGSchematicManager::Get(&World))
    {
        const TSubclassOf<UFGSchematic> Milestone = Schematics->GetActiveSchematic();
        TArray<FString> Left;
        if (Milestone)
            for (const FItemAmount &Cost : Schematics->GetRemainingCostFor(Milestone))
                if (Cost.Amount > 0)
                    Left.Add(AmountText(Cost.ItemClass, Cost.Amount));
        Lines.Add(Milestone ? FString::Printf(TEXT("Milestone picked in the HUB: %s (tier %d); still to deliver: %s"), *UFGSchematic::GetSchematicDisplayName(Milestone).ToString(), UFGSchematic::GetTechTier(Milestone),
                                              Left.IsEmpty() ? TEXT("nothing") : *FString::Join(Left, TEXT(", ")))
                            : FString(TEXT("Milestone: none picked in the HUB.")));
    }
    return FResult::List(TEXT("The player."), Lines);
}

FResult SeeRecipes(const FVibeCaller &, UWorld &World, const FJsonObject &Input)
{
    const auto *Manager = AFGRecipeManager::Get(&World);
    if (!Manager)
        return FResult::Error(TEXT("The game's recipes are not loaded yet. Try again in a moment."));
    const FString Want = GetText(Input, TEXT("item"));
    if (Want.IsEmpty())
        return FResult::Error(TEXT("Say which item."));
    const bool bUses = GetText(Input, TEXT("find")).Equals(TEXT("uses"));
    TArray<TSubclassOf<UFGRecipe>> Exact, Part;
    for (const TSubclassOf<UFGRecipe> &Recipe : Manager->GetAllAvailableRecipes())
    {
        if (!Recipe)
            continue;
        bool bExact = false, bPart = false;
        for (const FItemAmount &Item : bUses ? UFGRecipe::GetIngredients(&World, Recipe) : UFGRecipe::GetProducts(Recipe))
        {
            bExact |= NameOf(Item.ItemClass).Equals(Want, ESearchCase::IgnoreCase);
            bPart |= Named(Item.ItemClass, Want);
        }
        if (bExact)
            Exact.Add(Recipe);
        else if (bPart)
            Part.Add(Recipe);
    }
    const TArray<TSubclassOf<UFGRecipe>> &Found = Exact.Num() ? Exact : Part; // "Iron Plate" is not "Reinforced Iron Plate"
    if (Found.IsEmpty())
        return FResult::Ok(FString::Printf(TEXT("No unlocked recipe %s \"%s\". It may be locked, be a raw resource, or have another name."), bUses ? TEXT("uses") : TEXT("makes"), *OneLine(Want, 80)));
    TArray<FString> Lines;
    for (const TSubclassOf<UFGRecipe> &Recipe : Found)
    {
        const double Seconds = UFGRecipe::GetManufacturingDuration(Recipe);
        TArray<FString> Machines, Other;
        double Speed = 1.;
        for (const TSubclassOf<UObject> &Producer : UFGRecipe::GetProducedIn(Recipe))
        {
            UClass *Class = Producer.Get();
            if (!Class)
                continue;
            if (Class->IsChildOf<AFGBuildableManufacturer>())
            {
                if (!Manager->IsBuildingAvailable(TSubclassOf<AFGBuildable>(Class)))
                    continue;
                // Rates are given for the first machine; another mod's faster ones say how much faster.
                const double Its = Class->GetDefaultObject<AFGBuildableManufacturer>()->GetManufacturingSpeed();
                if (Machines.IsEmpty() && Its > 0.)
                    Speed = Its;
                Machines.Add(KindName(Class) + (Machines.Num() && !FMath::IsNearlyEqual(Its, Speed) ? FString::Printf(TEXT(" (%sx these rates)"), *Num(Its / Speed)) : FString()));
            }
            else if (Class->IsChildOf<AFGBuildGun>())
                Other.AddUnique(TEXT("placed with the build gun"));
            else if (Class->IsChildOf<UFGWorkBench>())
                Other.AddUnique(TEXT("by hand at a workbench"));
        }
        const double PerMinute = Machines.Num() && Seconds > 0. ? 60. * Speed / Seconds : 0.;
        const auto Sum = [PerMinute](const TArray<FItemAmount> &Items) {
            TArray<FString> Out;
            for (const FItemAmount &Item : Items)
                Out.Add(AmountText(Item.ItemClass, Item.Amount) + (PerMinute > 0. ? FString::Printf(TEXT(" (%s/min)"), *CountText(Item.ItemClass, Item.Amount * PerMinute)) : FString()));
            return Out.IsEmpty() ? FString(TEXT("nothing")) : FString::Join(Out, TEXT(" + "));
        };
        Machines.Append(Other);
        Lines.Add(FString::Printf(TEXT("- \"%s\": %s -> %s; %s"), *NameOf(Recipe), *Sum(UFGRecipe::GetIngredients(&World, Recipe)), *Sum(UFGRecipe::GetProducts(Recipe)),
                                  Machines.IsEmpty() ? TEXT("in no machine that is unlocked") : *FString::Join(Machines, TEXT(", "))));
    }
    return FResult::List(FString::Printf(TEXT("%d unlocked recipes. Amounts are per cycle, rates per machine at 100%% clock."), Found.Num()), Lines);
}

// --- What a thing is ----------------------------------------------------------------------------------------------------------

/** What the player has to do for a recipe that isn't there yet. */
FString UnlockedBy(UWorld &World, TSubclassOf<UFGRecipe> Recipe)
{
    TArray<TSubclassOf<UFGSchematic>> All;
    if (const auto *Schematics = AFGSchematicManager::Get(&World))
        Schematics->GetAllSchematics(All);
    for (const TSubclassOf<UFGSchematic> &Each : All)
        for (const UFGUnlock *Unlock : UFGSchematic::GetUnlocks(Each))
            if (const auto *Its = Cast<UFGUnlockRecipe>(Unlock); Its && Its->GetRecipesToUnlock().Contains(Recipe))
            {
                const ESchematicType Type = UFGSchematic::GetType(Each);
                return FString::Printf(TEXT("%s \"%s\""),
                                       Type == ESchematicType::EST_Milestone ? TEXT("the milestone") : Type == ESchematicType::EST_MAM ? TEXT("the MAM research") : Type == ESchematicType::EST_ResourceSink ? TEXT("the AWESOME Shop's") : TEXT("the unlock"),
                                       *UFGSchematic::GetSchematicDisplayName(Each).ToString());
            }
    return FString();
}

/** Something that can be built, made or found, unlocked or not. */
struct FThing
{
    FItem Item;
    TSubclassOf<AFGBuildable> Building; // null for an item
    TSubclassOf<UFGRecipe> Recipe;      // one that makes it, unlocked if any is
    const VibeTools::FMod *Mod = nullptr;
    int32 Fits = 0;
    bool bHas = false; // Recipe is unlocked

    /** The text as stored. GetItemDescription asks for the player's keys, which on a server logs a call stack and takes 10 ms each time. */
    FString Info(int32 Max) const
    {
        static const auto *Text = FindFProperty<FTextProperty>(UFGItemDescriptor::StaticClass(), TEXT("mDescription"));
        const FText Own = Building ? Building->GetDefaultObject<AFGBuildable>()->mDescription : Text ? Text->GetPropertyValue_InContainer(Item->GetDefaultObject()) : FText();
        return OneLine(Own.ToString(), Max);
    }
};

FResult SeeAbout(const FVibeCaller &, UWorld &World, const FJsonObject &Input)
{
    const auto *Manager = AFGRecipeManager::Get(&World);
    if (!Manager)
        return FResult::Error(TEXT("The game's recipes are not loaded yet. Try again in a moment."));
    const FString Want = GetText(Input, TEXT("name")), Which = GetText(Input, TEXT("mod"));
    TArray<FString> Lines;
    if (Want.IsEmpty() && Which.IsEmpty())
    {
        for (const VibeTools::FMod &Each : VibeTools::Mods())
            Lines.Add(TEXT("- ") + Each.Name + TEXT(": ") + Each.Info);
        return FResult::List(FString::Printf(TEXT("%d mods are loaded. With mod this lists what one adds."), Lines.Num()), Lines);
    }
    const VibeTools::FMod *Mod = nullptr;
    if (!Which.IsEmpty())
    {
        for (const VibeTools::FMod &Each : VibeTools::Mods())
            if (Each.Name.Equals(Which, ESearchCase::IgnoreCase) || Each.Id.Equals(Which, ESearchCase::IgnoreCase) || (!Mod && Each.Name.Contains(Which)))
                Mod = &Each;
        if (!Mod)
            return FResult::Error(FString::Printf(TEXT("There is no mod \"%s\" in this game. Without mod and name this lists them."), *OneLine(Which, 80)));
    }

    TMap<UClass *, FThing> All;
    const auto Add = [&](FItem Item, TSubclassOf<UFGRecipe> Recipe) {
        if (!Item)
            return;
        FThing &Thing = All.FindOrAdd(Item);
        if (!Thing.Item)
        {
            Thing.Item = Item;
            if (Item->IsChildOf<UFGBuildingDescriptor>())
                Thing.Building = UFGBuildingDescriptor::GetBuildableClass(TSubclassOf<UFGBuildingDescriptor>(Item.Get()));
            Thing.Mod = VibeTools::ModOf(Thing.Building ? Thing.Building.Get() : Item.Get());
        }
        if (Recipe && (!Thing.Recipe || (!Manager->IsRecipeAvailable(Thing.Recipe) && Manager->IsRecipeAvailable(Recipe))))
            Thing.Recipe = Recipe;
    };
    for (const TSubclassOf<UFGRecipe> &Recipe : Manager->GetAllRecipes())
        if (Recipe)
        {
            for (const FItemAmount &Each : UFGRecipe::GetProducts(Recipe))
                Add(Each.ItemClass, Recipe);
            for (const FItemAmount &Each : UFGRecipe::GetIngredients(&World, Recipe)) // raw materials have no recipe of their own
                Add(Each.ItemClass, nullptr);
        }

    TArray<FThing> Found;
    for (auto &[Class, Thing] : All)
    {
        const FString Name = NameOf(Thing.Item);
        if (Name.IsEmpty() || (Mod && Thing.Mod != Mod))
            continue;
        if (!Want.IsEmpty())
        {
            const FString Stem = Thing.Building ? Thing.Building->GetName() : Class->GetName();
            TArray<TSubclassOf<UFGCategory>> Sections;
            UFGItemDescriptor::GetSubCategories(Thing.Item, Sections);
            FString Names = Name + TEXT(" ") + Stem + (Thing.Mod ? TEXT(" ") + Thing.Mod->Name : FString());
            for (const TSubclassOf<UFGCategory> &Each : Sections)
                if (Each)
                    Names += TEXT(" ") + UFGCategory::GetCategoryName(Each).ToString();
            int32 Missing = 0, Unsaid = 0;
            Thing.Fits = 4 * Words(Want, Names, Missing);
            if (Missing) // the description may have the rest
                Thing.Fits += Words(Want, Names + TEXT(" ") + Thing.Info(1000), Unsaid);
            if (Name.Equals(Want, ESearchCase::IgnoreCase) || Stem.Equals(Want, ESearchCase::IgnoreCase) || Stem.Equals(TEXT("Build_") + Want + TEXT("_C"), ESearchCase::IgnoreCase))
                Thing.Fits += 10000;
            else if (Name.Contains(Want))
                Thing.Fits += 1000;
            if (!Thing.Fits || Unsaid)
                continue;
        }
        Thing.bHas = Thing.Recipe && Manager->IsRecipeAvailable(Thing.Recipe);
        Found.Add(Thing);
    }
    // The best first; of equals a building before an item, one that the player has, then the shortest name.
    Found.Sort([](const FThing &A, const FThing &B) {
        const FString NameA = NameOf(A.Item), NameB = NameOf(B.Item);
        return A.Fits != B.Fits ? A.Fits > B.Fits : !A.Building != !B.Building ? A.Building != nullptr : A.bHas != B.bHas ? A.bHas : NameA.Len() != NameB.Len() ? NameA.Len() < NameB.Len() : NameA < NameB;
    });
    if (Want.IsEmpty())
    {
        if (!Mod->Use.IsEmpty())
            Lines.Add(TEXT("How it works: ") + Mod->Use);
        for (const FThing &Each : Found)
            if (Lines.Num() < 80)
                Lines.Add(TEXT("- ") + NameOf(Each.Item) + (Each.Building ? TEXT("") : TEXT(" (no building)")) + TEXT(": ") + Each.Info(90));
        return FResult::List(FString::Printf(TEXT("%s: %s It adds %d buildings and items%s"), *Mod->Name, *Mod->Info, Found.Num(), Found.Num() > 79 ? TEXT("; the first of them:") : TEXT(":")), Lines);
    }
    if (Found.IsEmpty())
        return FResult::Ok(FString::Printf(TEXT("Nothing in this game%s answers to \"%s\", locked things included. Try fewer or other words, or mod to list what a mod adds."), Mod ? TEXT(" from that mod") : TEXT(""), *OneLine(Want, 80)));

    const FThing &Best = Found[0];
    FString Head = FString::Printf(TEXT("%s: %s, %s. %s"), *NameOf(Best.Item), Best.Building ? TEXT("a building") : TEXT("an item"), Best.Mod ? *(TEXT("from the mod ") + Best.Mod->Name) : TEXT("the game's own"), *Best.Info(800));
    if (Best.Recipe && !Best.bHas)
    {
        const FString By = UnlockedBy(World, Best.Recipe);
        Lines.Add(TEXT("- not unlocked yet") + (By.IsEmpty() ? FString() : TEXT("; it comes with ") + By));
    }
    if (Best.Building)
    {
        TArray<FString> Cost;
        if (Best.Recipe)
            for (const FItemAmount &Each : UFGRecipe::GetIngredients(&World, Best.Recipe))
                Cost.Add(AmountText(Each.ItemClass, Each.Amount));
        Lines.Add(TEXT("- cost: ") + (Cost.IsEmpty() ? FString(TEXT("nothing")) : FString::Join(Cost, TEXT(" + "))));
        if (const auto *Maker = Cast<AFGBuildableManufacturer>(Best.Building->GetDefaultObject()); Maker && Maker->GetManufacturingSpeed() > 0.f && !FMath::IsNearlyEqual(Maker->GetManufacturingSpeed(), 1.f))
            Lines.Add(FString::Printf(TEXT("- works at %s times the speed of a recipe"), *Num(Maker->GetManufacturingSpeed())));
        int32 Stand = 0;
        ForEach(World, [&](const AFGBuildable &Each) { Stand += Each.GetClass() == Best.Building.Get(); });
        Lines.Add(FString::Printf(TEXT("- %d stand in the world"), Stand));
        Lines.Add(TEXT("- in a plan (metres, turn 0): ") + VibeBuild::ForPlans(Best.Building));
    }
    else
        Lines.Add(IsFluid(Best.Item) ? FString(TEXT("- a fluid or gas")) : FString::Printf(TEXT("- %d in a stack"), UFGItemDescriptor::GetStackSize(Best.Item)));
    if (Best.Mod && !Best.Mod->Use.IsEmpty())
        Lines.Add(TEXT("- how that mod works: ") + Best.Mod->Use);
    TArray<FString> Others;
    for (int32 Index = 1; Index < Found.Num() && Others.Num() < 15; ++Index)
        Others.Add(NameOf(Found[Index].Item) + (Found[Index].Mod ? TEXT(" [") + Found[Index].Mod->Name + TEXT("]") : FString()));
    if (Others.Num())
        Lines.Add(FString::Printf(TEXT("- %d others fit less well: %s"), Found.Num() - 1, *FString::Join(Others, TEXT(", "))));
    return FResult::List(Head, Lines);
}

FString SignText(const AFGBuildableWidgetSign &Sign)
{
    FPrefabSignData Data;
    Sign.GetSignPrefabData(Data);
    return OneLine(Data.TextElementData.FindRef(TEXT("Name")), 256);
}

FString LabelText(const AFGBuildable &Building);

FResult SeeNearby(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input)
{
    const TOptional<FVector> From = PlaceOf(Caller);
    if (!From)
        return NoBody();
    const FString Filter = GetText(Input, TEXT("name"));
    const double Radius = GetNumber(Input, TEXT("radius"), 30.) * 100.;
    TArray<TPair<double, const AFGBuildable *>> Found;
    TMap<UClass *, int32> Kinds;
    ForEach(World, [&](const AFGBuildable &Building) {
        const double Sq = FVector::DistSquared(*From, Building.GetActorLocation());
        if (Sq > Radius * Radius || !Named(Building, Filter))
            return;
        Found.Emplace(Sq, &Building);
        ++Kinds.FindOrAdd(Building.GetClass());
    });
    if (Found.IsEmpty())
        return FResult::Ok(FString::Printf(TEXT("Nothing that fits within %s of the player. Foundations, walls and beams are never listed."), *Metres(Radius)));
    Found.StableSort([](const auto &A, const auto &B) { return A.Key < B.Key; });
    Kinds.ValueSort([](int32 A, int32 B) { return A > B; });
    TArray<FString> Sums, Lines;
    for (const auto &[Class, Held] : Kinds)
        if (Sums.Num() < 40)
            Sums.Add(FString::Printf(TEXT("%d x %s"), Held, *KindName(Class)));
    const int32 Show = FMath::Min(Found.Num(), int32(GetNumber(Input, TEXT("limit"), 40.)));
    for (int32 Index = 0; Index < Show; ++Index)
    {
        const AFGBuildable &Building = *Found[Index].Value;
        const auto *Sign = Cast<AFGBuildableWidgetSign>(&Building);
        Lines.Add(FString::Printf(TEXT("%s: %s, turned %.0f, %s away%s"), *Called(Building), *PlaceText(Building.GetActorLocation()), FRotator::ClampAxis(Building.GetActorRotation().Yaw), *Metres(FMath::Sqrt(Found[Index].Key)),
                                  Sign ? *FString::Printf(TEXT(", says \"%s\""), *SignText(*Sign)) : *LabelText(Building)));
    }
    return FResult::List(FString::Printf(TEXT("%d buildings within %s of the player (at %s): %s. The nearest %d:"), Found.Num(), *Metres(Radius), *PlaceText(*From), *FString::Join(Sums, TEXT(", ")), Show), Lines);
}

// --- One thing, and what it is joined to -------------------------------------------------------------------------------------

/** Belts, lifts, splitters, mergers, pipes, junctions, pumps: what lies between two buildings that matter. */
bool Carries(const AFGBuildable &Building)
{
    return Building.IsA<AFGBuildableConveyorBase>() || Building.IsA<AFGBuildableConveyorAttachment>() || Building.IsA<AFGBuildablePipeBase>() || Building.IsA<AFGBuildablePipelineAttachment>();
}
const UFGFactoryConnectionComponent *Across(const UFGFactoryConnectionComponent &Port) { return Port.GetConnection(); }
const UFGPipeConnectionComponent *Across(const UFGPipeConnectionComponent &Port) { return Port.GetPipeConnection(); }
/** What a belt or pipe takes at most, or 0 for anything else. */
double MostPerMinute(const AFGBuildable &Building)
{
    if (const auto *Belt = Cast<AFGBuildableConveyorBase>(&Building))
        return Belt->GetSpeed() / 2.; // cm/s, and an item takes 120 cm
    const auto *Pipe = Cast<AFGBuildablePipeline>(&Building);
    return Pipe ? Pipe->GetFlowLimit() * 60. : 0.; // m3
}

/** Where a port's belts or pipes lead, through every splitter and merger. Onward: go on through this port of what lies between? */
template <typename T, typename F> FString Follow(const T &From, F Onward)
{
    TArray<const T *> Todo = {&From};
    TSet<const AFGBuildable *> Seen;
    TArray<FString> Ends;
    int32 More = 0, Pieces = 0;
    double Slowest = MAX_dbl;
    while (Todo.Num())
    {
        const T *Port = Todo.Pop();
        const T *There = Across(*Port);
        const auto *Next = There ? Cast<AFGBuildable>(There->GetOwner()) : nullptr;
        if (!Next)
        {
            // An unused side of a splitter is nothing odd; a belt that just stops is.
            if (const auto *Stub = Cast<AFGBuildable>(Port->GetOwner()); Stub && MostPerMinute(*Stub) > 0.)
                Ends.Add(TEXT("a loose end at ") + PlaceText(Port->GetComponentLocation()));
            continue;
        }
        if (Seen.Contains(Next))
            continue;
        Seen.Add(Next);
        if (!Carries(*Next))
        {
            const AFGBuildableFactory *Its = AsMachine(*Next);
            if (Ends.Num() < 8)
                Ends.Add(Called(*Next) + (Its ? FString::Printf(TEXT(" (%s, %s)"), *Making(*Its), DoesNames[int32(Does(*Its))]) : FString()));
            else
                ++More;
            continue;
        }
        if (++Pieces > 1000)
        {
            Ends.Add(TEXT("farther than was followed"));
            break;
        }
        if (const double Most = MostPerMinute(*Next); Most > 0.)
            Slowest = FMath::Min(Slowest, Most);
        TInlineComponentArray<T *> Ports;
        Next->GetComponents(Ports);
        for (const T *Each : Ports)
            if (Each != There && Onward(*Each))
                Todo.Add(Each);
    }
    if (Ends.IsEmpty())
        return Pieces ? TEXT("nothing at the other end") : TEXT("NOTHING CONNECTED");
    return FString::Join(Ends, TEXT(", ")) + (More ? FString::Printf(TEXT(" and %d more"), More) : FString()) + (Slowest < MAX_dbl ? FString::Printf(TEXT("; the slowest piece on the way takes %s/min"), *Num(Slowest)) : FString());
}

/** A line for each port. */
void AddPorts(const AFGBuildable &Building, TArray<FString> &Lines)
{
    TInlineComponentArray<UFGFactoryConnectionComponent *> Belts;
    Building.GetComponents(Belts);
    for (const UFGFactoryConnectionComponent *Port : Belts)
    {
        const EFactoryConnectionDirection Way = Port->GetDirection();
        if (Way == EFactoryConnectionDirection::FCD_INPUT || Way == EFactoryConnectionDirection::FCD_OUTPUT)
            Lines.Add((Way == EFactoryConnectionDirection::FCD_INPUT ? TEXT("- belt in, from: ") : TEXT("- belt out, to: ")) + Follow(*Port, [Way](const UFGFactoryConnectionComponent &Each) { return Each.GetDirection() == Way; }));
    }
    TInlineComponentArray<UFGPipeConnectionComponent *> Pipes;
    Building.GetComponents(Pipes);
    for (const UFGPipeConnectionComponent *Port : Pipes)
    {
        const EPipeConnectionType Type = Port->GetPipeConnectionType();
        if (Type != EPipeConnectionType::PCT_SNAP_ONLY)
            Lines.Add((Type == EPipeConnectionType::PCT_CONSUMER ? TEXT("- pipe in, shared with: ") : Type == EPipeConnectionType::PCT_PRODUCER ? TEXT("- pipe out, shared with: ") : TEXT("- pipe, shared with: ")) +
                      Follow(*Port, [](const UFGPipeConnectionComponent &Each) { return Each.GetPipeConnectionType() != EPipeConnectionType::PCT_SNAP_ONLY; }));
    }
}

/** What its player calls a mod's building and the route or network it is on, where it tells: our mods have void GetMonitorLabel(FText &Name, FText &Route)
 *  const, for Hypermonitors. */
struct FModLabel
{
    FText Name, Route;
};
FModLabel LabelOf(const AFGBuildable &Building)
{
    FModLabel Out;
    if (!VibeTools::ModOf(Building.GetClass()))
        return Out;
    UFunction *Found = Building.FindFunction(TEXT("GetMonitorLabel"));
    if (Found && Found->NumParms == 2 && Found->ParmsSize == sizeof(FModLabel) && CastField<FTextProperty>(Found->ChildProperties) && CastField<FTextProperty>(Found->ChildProperties->Next))
        const_cast<AFGBuildable &>(Building).ProcessEvent(Found, &Out);
    return Out;
}
FString LabelText(const AFGBuildable &Building)
{
    const FModLabel Label = LabelOf(Building);
    return (Label.Name.IsEmpty() ? FString() : FString::Printf(TEXT(", named \"%s\""), *OneLine(Label.Name.ToString(), 100))) +
           (Label.Route.IsEmpty() ? FString() : FString::Printf(TEXT(", route \"%s\""), *OneLine(Label.Route.ToString(), 120)));
}

/** What a mod's building is, how it is set, and what else is on its route. */
void AddMod(const AFGBuildable &Building, const VibeTools::FMod &Mod, TArray<FString> &Lines)
{
    Lines.Add(FString::Printf(TEXT("- it is from the mod %s: %s"), *Mod.Name, *OneLine(Building.mDescription.ToString(), 500)));
    if (!Mod.Use.IsEmpty())
        Lines.Add(TEXT("- how that mod works: ") + Mod.Use);
    // Its own saved fields are its settings: the item a spawner gives, whether a teleporter is on. Lists of things are contents, and ids say nothing.
    TArray<FString> Set;
    for (TFieldIterator<FProperty> It(Building.GetClass()); It && Set.Num() < 12; ++It)
    {
        const auto *Struct = CastField<FStructProperty>(*It);
        if (!It->HasAnyPropertyFlags(CPF_SaveGame) || !VibeTools::ModOf(It->GetOwnerClass()) || It->IsA<FArrayProperty>() || It->IsA<FMapProperty>() || It->IsA<FSetProperty>() || (Struct && Struct->Struct == TBaseStructure<FGuid>::Get()))
            continue;
        FString Value;
        if (const auto *Class = CastField<FClassProperty>(*It))
        {
            UClass *Is = Cast<UClass>(Class->GetObjectPropertyValue_InContainer(&Building));
            Value = Is && Is->IsChildOf<UFGItemDescriptor>() ? NameOf(FItem(Is)) : GetNameSafe(Is);
        }
        else
            It->ExportText_InContainer(0, Value, &Building, nullptr, nullptr, PPF_None);
        if (!Value.IsEmpty())
            Set.Add(It->GetName() + TEXT(" = ") + OneLine(Value, 300));
    }
    if (Set.Num())
        Lines.Add(TEXT("- its settings, as saved: ") + FString::Join(Set, TEXT("; ")));
    const FText Route = LabelOf(Building).Route;
    if (Route.IsEmpty() || Route.ToString() == TEXT("unassigned"))
        return;
    TArray<FString> Same;
    int32 Count = 0;
    if (const UWorld *World = Building.GetWorld())
        ForEach(*World, [&](const AFGBuildable &Each) {
            if (&Each != &Building && VibeTools::ModOf(Each.GetClass()) == &Mod && LabelOf(Each).Route.ToString() == Route.ToString() && ++Count <= 12)
                Same.Add(Called(Each) + TEXT(", at ") + PlaceText(Each.GetActorLocation()));
        });
    Lines.Add(FString::Printf(TEXT("- also on route \"%s\": %s%s"), *OneLine(Route.ToString(), 120), Same.IsEmpty() ? TEXT("nothing") : *FString::Join(Same, TEXT("; ")),
                              Count > 12 ? *FString::Printf(TEXT("; and %d more"), Count - 12) : TEXT("")));
}

FResult DescribeBuilding(AFGBuildable &Building, const TOptional<FVector> &From)
{
    const AFGBuildableFactory *Its = AsMachine(Building);
    FString Head = Its ? DescribeMachine(*Its, From) : Called(Building) + TEXT(", at ") + PlaceText(Building.GetActorLocation()) + (From ? TEXT(", ") + Metres(FVector::Dist(*From, Building.GetActorLocation())) + TEXT(" away") : FString());
    if (const double Most = MostPerMinute(Building); Most > 0.)
        Head += FString::Printf(TEXT("; takes at most %s/min"), *Num(Most));
    if (auto *Box = Cast<AFGBuildableStorage>(&Building); Box && Box->GetStorageInventory())
    {
        TArray<FInventoryStack> Stacks;
        Box->GetStorageInventory()->GetInventoryStacks(Stacks);
        Head += FString::Printf(TEXT("; %d of %d slots used: %s"), Stacks.Num(), Box->GetStorageInventory()->GetSizeLinear(), Stacks.IsEmpty() ? TEXT("empty") : *ListItems(Stacks));
    }
    if (const auto *Tank = Cast<AFGBuildablePipeReservoir>(&Building))
        Head += TEXT("; holds ") + AmountText(Tank->GetFluidDescriptor(), Tank->GetFluidContent() * 1000.);
    if (const auto *Sign = Cast<AFGBuildableWidgetSign>(&Building))
        Head += FString::Printf(TEXT("; says \"%s\""), *SignText(*Sign));
    Head += LabelText(Building);
    TArray<FString> Lines;
    if (const VibeTools::FMod *Mod = VibeTools::ModOf(Building.GetClass()))
        AddMod(Building, *Mod, Lines);
    AddPorts(Building, Lines);
    return FResult::List(Head, Lines);
}

FString DescribeNode(const AFGResourceNodeBase &Node, const FVector &From)
{
    const auto *Plain = Cast<AFGResourceNode>(&Node);
    const TCHAR *const Purities[] = {TEXT("impure"), TEXT("normal"), TEXT("pure")};
    const int32 Purity = Plain ? int32(Plain->GetResourcePurity()) : INDEX_NONE;
    const EResourceNodeType Type = Node.GetResourceNodeType();
    const FVector At = Node.GetActorLocation(), Way = At - From;
    const TCHAR *const Winds[] = {TEXT("east"), TEXT("south-east"), TEXT("south"), TEXT("south-west"), TEXT("west"), TEXT("north-west"), TEXT("north"), TEXT("north-east")};
    return FString::Printf(TEXT("%s%s%s, %s; at %s, %s %s of the player"), *NameOf(FItem(Node.GetResourceClass())),
                           Type == EResourceNodeType::FrackingCore ? TEXT(" well (for a pressurizer)") : Type == EResourceNodeType::FrackingSatellite ? TEXT(" well outlet") : Type == EResourceNodeType::Geyser ? TEXT(" (geyser)") : TEXT(" node"),
                           Purity >= 0 && Purity < 3 ? *FString::Printf(TEXT(", %s"), Purities[Purity]) : TEXT(""), Node.IsOccupied() ? TEXT("taken") : TEXT("free"), *PlaceText(At), *Metres(Way.Size()),
                           Winds[FMath::RoundToInt32(FRotator::ClampAxis(Way.Rotation().Yaw) / 45.) % 8]);
}

FResult Inspect(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input)
{
    const TOptional<FVector> From = PlaceOf(Caller);
    if (Input.HasField(TEXT("id")))
    {
        AFGBuildable *Building = VibeIds::Find(&World, GetText(Input, TEXT("id")));
        return Building ? DescribeBuilding(*Building, From) : FResult::Error(TEXT("There is no such building, or not any more. Without an id this tells what the player points at."));
    }
    const AFGPlayerController *Player = Caller.Player.Get();
    if (!Player || !From)
        return NoBody();
    // A server has no camera that follows the player: GetPlayerViewPoint doesn't turn there, and the game's own GetPawnViewLocation gives 0, 0, 0.
    const FVector Eye = Caller.Character()->APawn::GetPawnViewLocation();
    const FRotator Look = Player->GetControlRotation();
    FCollisionQueryParams Ignore;
    Ignore.AddIgnoredActor(Player->GetPawn());
    Ignore.AddIgnoredActor(Caller.Character());
    FHitResult Hit;
    if (!World.LineTraceSingleByChannel(Hit, Eye, Eye + Look.Vector() * 50000., ECC_Visibility, Ignore))
        return FResult::Ok(TEXT("The player points at the sky, or at something over 500 m away."));
    AActor *Actor = Hit.GetActor();
    if (!Cast<AFGBuildable>(Actor))
    {
        FInstanceHandle Handle; // most machines are drawn, and hit, as instances
        AAbstractInstanceManager *Instances = AAbstractInstanceManager::GetInstanceManager(&World);
        if (Instances && Instances->ResolveHit(Hit, Handle) && Handle.IsInstanced())
            Actor = Handle.GetOwner();
    }
    if (auto *Building = Cast<AFGBuildable>(Actor))
    {
        FResult Out = DescribeBuilding(*Building, From);
        Out.Text = TEXT("The player points at ") + Out.Text;
        return Out;
    }
    const AFGResourceNodeBase *Node = nullptr;
    double Best = FMath::Square(1000.);
    for (TActorIterator<AFGResourceNodeBase> It(&World); It; ++It)
        if (const double Sq = FVector::DistSquared(It->GetActorLocation(), Hit.ImpactPoint); Sq < Best)
        {
            Best = Sq;
            Node = *It;
        }
    if (Node)
        return FResult::Ok(TEXT("The player points at or right beside: ") + DescribeNode(*Node, *From));
    TArray<TPair<double, const AFGBuildable *>> Close;
    ForEach(World, [&](const AFGBuildable &Building) {
        if (const double Sq = FVector::DistSquared(Building.GetActorLocation(), Hit.ImpactPoint); Sq < FMath::Square(1500.))
            Close.Emplace(Sq, &Building);
    });
    Close.Sort([](const auto &A, const auto &B) { return A.Key < B.Key; });
    TArray<FString> Lines;
    for (int32 Index = 0; Index < FMath::Min(Close.Num(), 5); ++Index)
        Lines.Add(TEXT("- ") + Called(*Close[Index].Value) + TEXT(", ") + Metres(FMath::Sqrt(Close[Index].Key)) + TEXT(" from that point"));
    return FResult::List(FString::Printf(TEXT("The player points at terrain, a foundation, a wall or the like, at %s, %s away. %s"), *PlaceText(Hit.ImpactPoint), *Metres(Hit.Distance),
                                         Lines.IsEmpty() ? TEXT("No building within 15 m of that point.") : TEXT("Nearest to that point:")), Lines);
}

FResult SeeNodes(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input)
{
    const TOptional<FVector> From = PlaceOf(Caller);
    if (!From)
        return NoBody();
    const FString Want = GetText(Input, TEXT("resource"));
    bool bFree = true;
    Input.TryGetBoolField(TEXT("free_only"), bFree);
    // Only what the player's own scanner can find: this is a quicker scanner, not a map of secrets.
    const auto *Unlocks = AFGUnlockSubsystem::Get(&World);
    const TArray<TSubclassOf<UFGResourceDescriptor>> Known = Unlocks ? Unlocks->GetScannableResources() : TArray<TSubclassOf<UFGResourceDescriptor>>();
    TArray<TPair<double, const AFGResourceNodeBase *>> Found;
    for (TActorIterator<AFGResourceNodeBase> It(&World); It; ++It)
    {
        const EResourceNodeType Type = It->GetResourceNodeType();
        if (Type != EResourceNodeType::Deposit && Type != EResourceNodeType::FrackingSatellite && Type != EResourceNodeType::Invalid && Known.Contains(It->GetResourceClass()) &&
            Named(FItem(It->GetResourceClass()), Want) && !(bFree && It->IsOccupied()))
            Found.Emplace(FVector::DistSquared(*From, It->GetActorLocation()), *It);
    }
    TArray<FString> Lines, Names;
    for (const TSubclassOf<UFGResourceDescriptor> &Each : Known)
        Names.Add(NameOf(FItem(Each)));
    const FString Scanner = TEXT("The player's scanner knows: ") + (Names.IsEmpty() ? FString(TEXT("nothing yet")) : FString::Join(Names, TEXT(", "))) + TEXT(".");
    if (Found.IsEmpty())
        return FResult::Ok(TEXT("No node fits that. ") + Scanner);
    Found.Sort([](const auto &A, const auto &B) { return A.Key < B.Key; });
    const int32 Show = FMath::Min(Found.Num(), int32(GetNumber(Input, TEXT("limit"), 8.)));
    for (int32 Index = 0; Index < Show; ++Index)
        Lines.Add(TEXT("- ") + DescribeNode(*Found[Index].Value, *From));
    return FResult::List(FString::Printf(TEXT("%d nodes fit; the nearest %d. %s"), Found.Num(), Show, *Scanner), Lines);
}

// --- Sums ------------------------------------------------------------------------------------------------------------------

/** Works out a production line, so that the AI needn't: they are bad at long sums, the small ones above all. */
FResult PlanProduction(const FVibeCaller &, UWorld &World, const FJsonObject &Input)
{
    const auto *Manager = AFGRecipeManager::Get(&World);
    if (!Manager)
        return FResult::Error(TEXT("The game's recipes are not loaded yet. Try again in a moment."));
    const FString Want = GetText(Input, TEXT("item"));
    const double Rate = GetNumber(Input, TEXT("per_minute"), 0.);
    if (Want.IsEmpty() || !(Rate > 0.))
        return FResult::Error(TEXT("Say which item, and how many a minute."));
    TArray<FString> Asked;
    GetText(Input, TEXT("recipes")).ParseIntoArray(Asked, TEXT(","));
    for (FString &Each : Asked)
        Each.TrimStartAndEndInline();

    struct FWay
    {
        TSubclassOf<UFGRecipe> Recipe;
        const AFGBuildableManufacturer *Machine = nullptr;
        double Cycles = 0.; // a minute, of one machine
        double Machines = 0.;
        int32 Depth = 0;
    };
    TArray<FWay> Ways;
    TArray<FString> Unknown = Asked;
    FItem Goal;
    bool bExact = false;
    for (const TSubclassOf<UFGRecipe> &Recipe : Manager->GetAllAvailableRecipes())
    {
        FWay Way;
        Way.Recipe = Recipe;
        for (const TSubclassOf<UObject> &Producer : Recipe ? UFGRecipe::GetProducedIn(Recipe) : TArray<TSubclassOf<UObject>>())
            if (UClass *Class = Producer.Get(); Class && !Way.Machine && Class->IsChildOf<AFGBuildableManufacturer>() && Manager->IsBuildingAvailable(TSubclassOf<AFGBuildable>(Class)))
                Way.Machine = Class->GetDefaultObject<AFGBuildableManufacturer>();
        const double Seconds = Way.Machine ? UFGRecipe::GetManufacturingDuration(Recipe) : 0.;
        if (Seconds <= 0. || Way.Machine->GetManufacturingSpeed() <= 0.f)
            continue;
        Way.Cycles = 60. * Way.Machine->GetManufacturingSpeed() / Seconds;
        Ways.Add(Way);
        Unknown.RemoveAll([&Recipe](const FString &Each) { return Each.Equals(NameOf(Recipe), ESearchCase::IgnoreCase); });
        for (const FItemAmount &Gives : UFGRecipe::GetProducts(Recipe))
        {
            const bool bIts = NameOf(Gives.ItemClass).Equals(Want, ESearchCase::IgnoreCase) || (Gives.ItemClass && Gives.ItemClass->GetName().Equals(Want, ESearchCase::IgnoreCase));
            if (bIts || (!Goal && Named(Gives.ItemClass, Want)))
                Goal = bIts || !bExact ? Gives.ItemClass : Goal;
            bExact |= bIts;
        }
    }
    if (!Goal)
        return FResult::Error(FString::Printf(TEXT("No unlocked machine recipe makes \"%s\". It may be locked, a raw resource, or have another name."), *OneLine(Want, 80)));
    if (Unknown.Num())
        return FResult::Error(FString::Printf(TEXT("There is no unlocked machine recipe \"%s\". The recipes tool gives the full names."), *OneLine(Unknown[0], 80)));

    // The recipe that was asked for, else the plain one.
    const auto Best = [&](FItem Item) {
        int32 Found = INDEX_NONE, Top = MIN_int32;
        for (int32 Index = 0; Index < Ways.Num(); ++Index)
        {
            const TSubclassOf<UFGRecipe> Recipe = Ways[Index].Recipe;
            const TArray<FItemAmount> Products = UFGRecipe::GetProducts(Recipe);
            if (!Products.ContainsByPredicate([Item](const FItemAmount &Gives) { return Gives.ItemClass == Item && Gives.Amount > 0; }))
                continue;
            const FString Name = NameOf(Recipe), Class = Recipe->GetName();
            const int32 Score = 1000 * Asked.ContainsByPredicate([&Name](const FString &Each) { return Each.Equals(Name, ESearchCase::IgnoreCase); }) + 10 * (Products[0].ItemClass == Item) + 5 * Name.Equals(NameOf(Item)) -
                                20 * Class.Contains(TEXT("Alternate")) - 50 * Class.Contains(TEXT("Unpackage"));
            if (Score > Top)
            {
                Top = Score;
                Found = Index;
            }
        }
        return Found;
    };
    TMap<UClass *, double> Raw, Spare;
    TArray<UClass *> Path;
    bool bLoop = false;
    int32 Steps = 0;
    TFunction<void(FItem, double)> Need = [&](FItem Item, double Amount) {
        const bool bAgain = Path.Contains(Item.Get());
        const int32 Index = bAgain || ++Steps > 20000 || (Item->IsChildOf<UFGResourceDescriptor>() && Path.Num()) ? INDEX_NONE : Best(Item);
        bLoop |= bAgain;
        if (Index == INDEX_NONE)
        {
            Raw.FindOrAdd(Item.Get()) += Amount;
            return;
        }
        FWay &Way = Ways[Index];
        double Each = 0.;
        const TArray<FItemAmount> Products = UFGRecipe::GetProducts(Way.Recipe);
        for (const FItemAmount &Gives : Products)
            Each += Gives.ItemClass == Item ? Gives.Amount : 0;
        const double Cycles = Amount / Each;
        Way.Machines += Cycles / Way.Cycles;
        Way.Depth = FMath::Max(Way.Depth, Path.Num());
        for (const FItemAmount &Gives : Products)
            if (Gives.ItemClass != Item)
                Spare.FindOrAdd(Gives.ItemClass.Get()) += Cycles * Gives.Amount;
        Path.Push(Item.Get());
        for (const FItemAmount &Takes : UFGRecipe::GetIngredients(&World, Way.Recipe))
            Need(Takes.ItemClass, Cycles * Takes.Amount);
        Path.Pop();
    };
    Need(Goal, IsFluid(Goal) ? Rate * 1000. : Rate);
    if (Steps > 20000)
        return FResult::Error(TEXT("That chain is too long to work out in one go. Ask for one of its parts."));

    Ways.RemoveAll([](const FWay &Way) { return Way.Machines <= 0.; });
    Ways.StableSort([](const FWay &A, const FWay &B) { return A.Depth > B.Depth; });
    TArray<FString> Lines;
    double Power = 0.;
    const auto List = [](const TMap<UClass *, double> &Items) {
        TArray<FString> Out;
        for (const auto &[Class, Amount] : Items)
            Out.Add(AmountText(FItem(Class), Amount) + TEXT("/min"));
        return FString::Join(Out, TEXT(", "));
    };
    Lines.Add(TEXT("Raw materials: ") + List(Raw));
    for (const FWay &Way : Ways)
    {
        const int32 Count = FMath::Max(1, FMath::CeilToInt32(Way.Machines - 1e-4));
        const double Clock = Way.Machines / Count;
        const double Full = Way.Machine->IsA<AFGBuildableManufacturerVariablePower>() ? Way.Recipe.GetDefaultObject()->GetPowerConsumptionConstant() + Way.Recipe.GetDefaultObject()->GetPowerConsumptionFactor() / 2. : Way.Machine->GetDefaultProducingPowerConsumption();
        const double Draws = Count * AFGBuildableFactory::CalcOverclockPowerConsumption(Full, Clock, 1.321929f);
        Power += Draws;
        const auto Sum = [&Way](const TArray<FItemAmount> &Items) {
            TArray<FString> Out;
            for (const FItemAmount &Item : Items)
                Out.Add(AmountText(Item.ItemClass, Item.Amount * Way.Cycles * Way.Machines) + TEXT("/min"));
            return FString::Join(Out, TEXT(" + "));
        };
        Lines.Add(FString::Printf(TEXT("- %d x %s with \"%s\", each at %s%% clock: %s -> %s; %s MW"), Count, *NameOf(*Way.Machine), *NameOf(Way.Recipe), *FString::SanitizeFloat(FMath::CeilToDouble(Clock * 1e6) / 1e4, 0),
                                  *Sum(UFGRecipe::GetIngredients(&World, Way.Recipe)), *Sum(UFGRecipe::GetProducts(Way.Recipe)), *Num(Draws)));
    }
    Lines.Add(FString::Printf(TEXT("Power for these machines: %s MW, without miners and pumps."), *Num(Power)));
    if (Spare.Num())
        Lines.Add(TEXT("Also comes out, and has to go somewhere (it is not used in the sums above): ") + List(Spare));
    if (bLoop)
        Lines.Add(TEXT("Part of the raw materials is something the chain makes itself: it goes round in a loop."));
    return FResult::List(FString::Printf(TEXT("To make %s/min, from raw materials up:"), *AmountText(Goal, IsFluid(Goal) ? Rate * 1000. : Rate)), Lines);
}

// --- Hands -----------------------------------------------------------------------------------------------------------------
// Each is one function for both steps, so what the player is told and what is done have passed the same checks. bDo: do it.

/** The building of the input's id, if it is a T; else null, and Error says why. */
template <typename T> T *Target(UWorld &World, const FJsonObject &Input, const TCHAR *What, FResult &Error)
{
    const FString Id = GetText(Input, TEXT("id"));
    AFGBuildable *Building = VibeIds::Find(&World, Id);
    if (!Building)
        Error = FResult::Error(FString::Printf(TEXT("There is no building \"%s\", or not any more. Get ids from machines or nearby."), *OneLine(Id, 20)));
    else if (!Cast<T>(Building))
        Error = FResult::Error(FString::Printf(TEXT("%s is not %s."), *Called(*Building), What));
    return Cast<T>(Building);
}

/** The same for a tool that changes the building: by hand the player would have to go there, so it has to be near. */
template <typename T> T *InReach(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, const TCHAR *What, FResult &Error)
{
    T *Its = Target<T>(World, Input, What, Error);
    const TOptional<FVector> From = PlaceOf(Caller);
    if (!Its)
        return nullptr;
    if (!From)
        Error = NoBody();
    else if (const double Far = FVector::Dist(*From, Its->GetActorLocation()); Far > VibeTools::Reach)
        Error = FResult::Error(FString::Printf(TEXT("%s is %s from the player, and the most is %s. The player has to go nearer first."), *Called(*Its), *Metres(Far), *Metres(VibeTools::Reach)));
    else
        return Its;
    return nullptr;
}

FResult SetRecipe(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, bool bDo)
{
    FResult Out;
    auto *Maker = InReach<AFGBuildableManufacturer>(Caller, World, Input, TEXT("a machine that takes a recipe"), Out);
    if (!Maker)
        return Out;
    AFGCharacterPlayer *Character = Caller.Character();
    if (!Character || !Character->GetInventory())
        return NoBody();
    const FString Want = GetText(Input, TEXT("recipe"));
    TArray<TSubclassOf<UFGRecipe>> Fits; // the machine's own list: unlocked, and made in it
    Maker->GetAvailableRecipes(Fits);
    TSubclassOf<UFGRecipe> Recipe;
    TArray<FString> Names;
    for (const TSubclassOf<UFGRecipe> &Each : Fits)
    {
        if (!Each)
            continue;
        Names.Add(NameOf(Each));
        if (!Recipe && (Names.Last().Equals(Want, ESearchCase::IgnoreCase) || Each->GetName().Equals(Want, ESearchCase::IgnoreCase)))
            Recipe = Each;
    }
    if (!Recipe)
        return FResult::Error(FString::Printf(TEXT("%s has no unlocked recipe \"%s\". It can make: %s."), *Called(*Maker), *OneLine(Want, 100), Names.IsEmpty() ? TEXT("nothing yet") : *FString::Join(Names, TEXT(", "))));
    if (Maker->GetCurrentRecipe() == Recipe)
        return FResult::Error(FString::Printf(TEXT("%s already makes %s."), *Called(*Maker), *NameOf(Recipe)));

    TArray<FInventoryStack> Back;
    for (const UFGInventoryComponent *Box : {Maker->GetInputInventory(), Maker->GetOutputInventory()})
        if (Box)
        {
            TArray<FInventoryStack> Held;
            Box->GetInventoryStacks(Held);
            Back.Append(Held);
        }
    TArray<FInventoryStack> Lost = Back.FilterByPredicate([](const FInventoryStack &Stack) { return IsFluid(Stack.Item.GetItemClass()); });
    UFGInventoryLibrary::RemoveAllItemsNotOfResourceForm(Back, EResourceForm::RF_SOLID);
    UFGInventoryLibrary::ConsolidateInventoryItems(Back);
    // The game would drop what doesn't fit in a crate. That is a mess to make for somebody who stands elsewhere.
    if (Back.Num() && !Character->GetInventory()->HasEnoughSpaceForStacks(Back))
        return FResult::Error(FString::Printf(TEXT("%s holds %s, which would go to the player's inventory, and there is no room for it."), *Called(*Maker), *ListItems(Back)));
    const FString Was = NameOf(Maker->GetCurrentRecipe());
    const FString Items = ListItems(Back), Fluids = ListItems(Lost);
    if (bDo)
    {
        // What the game does for a player who picks a recipe in the machine's window.
        Maker->MoveOrDropInputInventory(Character);
        Maker->MoveOrDropOutputInventory(Character);
        Maker->SetRecipe(Recipe);
        if (Maker->GetCurrentRecipe() != Recipe)
            return FResult::Error(FString::Printf(TEXT("The game did not accept that recipe: %s still has %s. What was in it is in the player's inventory."), *Called(*Maker), *NameOf(Maker->GetCurrentRecipe())));
    }
    FString Says = FString::Printf(TEXT("%s %s from \"%s\" to \"%s\"."), bDo ? TEXT("Changed") : TEXT("Change"), *Called(*Maker), *Was, *NameOf(Recipe));
    if (!Items.IsEmpty())
        Says += FString::Printf(TEXT(" %s from inside it %s to the player's inventory."), *Items, bDo ? TEXT("went") : TEXT("goes"));
    if (!Fluids.IsEmpty())
        Says += FString::Printf(TEXT(" %s inside it %s lost."), *Fluids, bDo ? TEXT("was") : TEXT("is"));
    return FResult::Ok(MoveTemp(Says));
}

FResult SetClock(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, bool bDo)
{
    FResult Out;
    auto *Its = InReach<AFGBuildableFactory>(Caller, World, Input, TEXT("a machine with a clock speed"), Out);
    if (!Its)
        return Out;
    if (!AsMachine(*Its) || !Its->GetCanChangePotential() || Its->IsA<AFGBuildableFrackingExtractor>())
        return FResult::Error(Called(*Its) + TEXT(" has no clock speed to set."));
    const auto *Unlocks = AFGUnlockSubsystem::Get(&World);
    if (!Unlocks || !Unlocks->GetIsBuildingOverclockUnlocked())
        return FResult::Error(TEXT("Clock speeds are not unlocked yet: the player needs to research Overclocking (Power Slugs) in the MAM."));
    const double Percent = GetNumber(Input, TEXT("percent"), 0.), Min = Its->GetCurrentMinPotential() * 100., Max = Its->GetCurrentMaxPotential() * 100., Was = Its->GetPendingPotential() * 100.;
    if (!FMath::IsFinite(Percent) || Percent < Min - .001 || Percent > Max + .001)
        return FResult::Error(FString::Printf(TEXT("%s can run from %s%% to %s%% with the power shards in it now. For more, the player has to put in shards by hand."), *Called(*Its), *Num(Min), *Num(Max)));
    if (FMath::IsNearlyEqual(Percent, Was, .001))
        return FResult::Error(FString::Printf(TEXT("%s is already at %s%%."), *Called(*Its), *Num(Was)));
    FString Says = FString::Printf(TEXT("Set the clock of %s (%s) from %s%% to %s%%."), *Called(*Its), *Making(*Its), *Num(Was), *Num(Percent));
    const float Now = Its->GetPendingPotential(), Then = float(Percent / 100.);
    if (const auto *Generator = Cast<AFGBuildableGenerator>(Its))
        Says += FString::Printf(TEXT(" It can give %s MW instead of %s."), *Num(Generator->CalcPowerProductionCapacityForPotential(Then)), *Num(Generator->CalcPowerProductionCapacityForPotential(Now)));
    else if (Its->RunsOnPower())
        Says += FString::Printf(TEXT(" It draws %s MW while it runs instead of %s."), *Num(Its->CalcProducingPowerConsumptionForPotential(Then)), *Num(Its->CalcProducingPowerConsumptionForPotential(Now)));
    if (bDo)
    {
        Its->SetPendingPotential(Then);
        if (!FMath::IsNearlyEqual(Its->GetPendingPotential(), Then, .0001f))
            return FResult::Error(FString::Printf(TEXT("The game set %s to %s%% instead."), *Called(*Its), *Num(Its->GetPendingPotential() * 100.)));
        Says += TEXT(" It takes effect with the machine's next cycle.");
    }
    return FResult::Ok(MoveTemp(Says));
}

FResult SetRunning(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, bool bDo)
{
    FResult Out;
    auto *Its = InReach<AFGBuildableFactory>(Caller, World, Input, TEXT("a machine"), Out);
    if (!Its)
        return Out;
    if (!AsMachine(*Its) || Its->IsA<AFGBuildableFrackingExtractor>())
        return FResult::Error(Called(*Its) + TEXT(" has no standby button."));
    bool bRun = false;
    if (!Input.TryGetBoolField(TEXT("running"), bRun))
        return FResult::Error(TEXT("Say running: true or false."));
    if (Its->IsProductionPaused() != bRun)
        return FResult::Error(FString::Printf(TEXT("%s is already %s."), *Called(*Its), bRun ? TEXT("switched on") : TEXT("on standby")));
    if (bDo)
        Its->SetIsProductionPaused(!bRun);
    const TCHAR *const Verb = bRun ? (bDo ? TEXT("Switched on") : TEXT("Switch on")) : TEXT("Put on standby:");
    return FResult::Ok(FString::Printf(TEXT("%s %s (%s)."), Verb, *Called(*Its), *Making(*Its)));
}

/** The vanilla layouts that don't show the sign's main text, and one of the same shape that does. Read off the game's widgets. */
const TCHAR *LayoutWithText(const FString &Layout)
{
    static const TPair<const TCHAR *, const TCHAR *> Instead[] = {
        {TEXT("BPW_Sign1x1_0"), TEXT("BPW_Sign1x1_2")},  {TEXT("BPW_Sign1x1_1"), TEXT("BPW_Sign1x1_2")},  {TEXT("BPW_Sign1x1_3"), TEXT("BPW_Sign1x1_2")},
        {TEXT("BPW_Sign2x1_5"), TEXT("BPW_Sign2x1_1")},  {TEXT("BPW_Sign2x1_12"), TEXT("BPW_Sign2x1_1")}, {TEXT("BPW_Sign2x1_13"), TEXT("BPW_Sign2x1_1")},
        {TEXT("BPW_Sign2x1_14"), TEXT("BPW_Sign2x1_1")}, {TEXT("BPW_Sign2x3_4"), TEXT("BPW_Sign2x3_3")},
    };
    for (const auto &[Mute, Speaks] : Instead)
        if (Layout.Equals(Mute))
            return Speaks;
    return nullptr;
}
FString LayoutName(const TSoftClassPtr<UFGSignPrefabWidget> &Layout)
{
    FString Out = Layout.GetAssetName(); // without loading it, which a server never does
    Out.RemoveFromEnd(TEXT("_C"));
    return Out;
}

FResult SetSign(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, bool bDo)
{
    FResult Out;
    auto *Sign = InReach<AFGBuildableWidgetSign>(Caller, World, Input, TEXT("a sign with text"), Out);
    if (!Sign)
        return Out;
    const AFGPlayerController *Editor = Caller.Player.Get();
    if (!Editor)
        return NoBody();
    const FString Says = OneLine(GetText(Input, TEXT("text")), 256); // the most the sign's own window takes
    FPrefabSignData Data;
    Sign->GetSignPrefabData(Data);
    const FString Was = OneLine(Data.TextElementData.FindRef(TEXT("Name")), 256);
    bool bLayout = false;
    if (const TCHAR *Better = LayoutWithText(LayoutName(Data.PrefabLayout)))
    {
        const TSubclassOf<UFGSignTypeDescriptor> Type = Data.SignTypeDesc ? Data.SignTypeDesc : IFGSignInterface::Execute_GetSignTypeDescriptor(Sign);
        TArray<TSoftClassPtr<UFGSignPrefabWidget>> Layouts;
        if (Type)
            UFGSignLibrary::GetPrefabLayoutsFromSignDescriptor(Type, Layouts);
        const auto *Found = Layouts.FindByPredicate([Better](const auto &Each) { return LayoutName(Each).Equals(Better); });
        if (!Found)
            return FResult::Error(Called(*Sign) + TEXT(" has a layout without text. The player has to pick another layout first."));
        Data.PrefabLayout = *Found;
        bLayout = true;
    }
    if (Says.Equals(Was) && !bLayout)
        return FResult::Error(FString::Printf(TEXT("%s already says \"%s\"."), *Called(*Sign), *Was));
    if (bDo)
    {
        Data.TextElementData.Add(TEXT("Name"), Says);
        Data.LastEditedByHandle = Editor->GetPlatformPlayerInfoHandle();
        Data.IsFromCopyLoadOperation = true; // else a host's game puts the host's name on it
        Sign->SetPrefabSignData(Data);
    }
    return FResult::Ok(FString::Printf(TEXT("%s %s from \"%s\" to \"%s\".%s"), bDo ? TEXT("Changed") : TEXT("Change"), *Called(*Sign), *Was, *Says,
                                       bLayout ? TEXT(" Its layout has no text, so it gets one that does.") : TEXT("")));
}

FResult PingMap(const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, bool bDo)
{
    const TOptional<FVector> From = PlaceOf(Caller);
    if (!From)
        return NoBody();
    auto *Map = AFGMapManager::Get(&World);
    if (!Map || !Map->CanAddNewMapMarker())
        return FResult::Error(TEXT("The map can't take another marker. The player has to remove some first."));
    const FString Label = OneLine(GetText(Input, TEXT("name")), 64); // the most the map's own window takes
    if (Label.IsEmpty())
        return FResult::Error(TEXT("The marker needs a name."));
    FVector At = *From;
    FString Where;
    const bool bX = Input.HasField(TEXT("x")), bY = Input.HasField(TEXT("y"));
    if (Input.HasField(TEXT("id")))
    {
        if (bX || bY)
            return FResult::Error(TEXT("Give an id, or x and y, not both."));
        FResult Error;
        const AFGBuildable *Building = Target<AFGBuildable>(World, Input, TEXT("a building"), Error);
        if (!Building)
            return Error;
        At = Building->GetActorLocation();
        Where = Called(*Building) + TEXT(", ");
    }
    else
    {
        if (!bX || !bY)
            return FResult::Error(TEXT("Say where: the id of a building, or x and y in metres."));
        At = FVector(GetNumber(Input, TEXT("x"), 0.), GetNumber(Input, TEXT("y"), 0.), GetNumber(Input, TEXT("z"), At.Z / 100.)) * 100.;
    }
    if (At.ContainsNaN())
        return FResult::Error(TEXT("That is no place on the map."));
    if (bDo)
    {
        FMapMarker Marker;
        Marker.MarkerGUID = FGuid::NewGuid();
        Marker.Location = At;
        Marker.Name = Label;
        Marker.MapMarkerType = ERepresentationType::RT_MapMarker;
        Marker.IconID = 350; // the icon and size the game gives a new marker
        Marker.Scale = 1.f;
        Marker.Color = FLinearColor(1.f, .35f, .05f);
        Marker.CompassViewDistance = ECompassViewDistance::CVD_Always;
        Marker.LastEditedBy = Caller.Player->GetPlatformPlayerInfoHandle();
        Map->Authority_UpdateMapMarker(Marker);
    }
    return FResult::Ok(FString::Printf(TEXT("Put a marker named \"%s\" on the map and compass, at %s%s, %s from the player. Every player sees it."), *Label, *Where, *PlaceText(At),
                                       *Metres(FVector::Dist(*From, At))));
}

// --- The list --------------------------------------------------------------------------------------------------------------

/** For a tool that is done at once. */
template <typename F> FVibeTool::FBody AtOnce(F Body)
{
    return [Body](const FVibeCaller &Caller, const TSharedRef<FJsonObject> &Input, FVibeDone Done) {
        UWorld *World = Caller.World.Get();
        Done(World ? Body(Caller, *World, *Input) : FResult::Error(TEXT("There is no world.")));
    };
}

FVibeTool Tool(const TCHAR *Name, const TCHAR *Description, const TCHAR *Properties, const TCHAR *Required = TEXT(""))
{
    FVibeTool Out;
    Out.Name = Name;
    Out.Description = Description;
    Out.InputSchema = FString::Printf(TEXT(R"({"type":"object","additionalProperties":false,"properties":{%s},"required":[%s]})"), Properties, Required);
    return Out;
}
template <typename F> void AddEye(TArray<FVibeTool> &Tools, FVibeTool Out, F Body)
{
    Out.Run = AtOnce(Body);
    Tools.Add(MoveTemp(Out));
}
/** The same for each of the ids in "m12, m13": all or, if one can't, none, so one yes covers a whole row of machines. */
template <typename F> auto ForEachId(F Body)
{
    return [Body](const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input, bool bDo) {
        TArray<FString> Ids, Says;
        FString Given = GetText(Input, TEXT("id"));
        Given.ParseIntoArray(Ids, TEXT(","));
        for (FString &Id : Ids)
            Id.TrimStartAndEndInline();
        if (Ids.Num() < 2)
            return Body(Caller, World, Input, bDo);
        if (Ids.Num() > 50 || TSet<FString>(Ids).Num() != Ids.Num())
            return FResult::Error(TEXT("At most 50 ids in one call, each of them once."));
        FJsonObject One = Input;
        for (const bool bNow : {false, true})
        {
            int32 Bad = 0;
            Says.Reset();
            if (bNow && !bDo)
                break;
            for (const FString &Id : Ids)
            {
                One.SetStringField(TEXT("id"), Id);
                FResult Its = Body(Caller, World, One, bNow);
                Bad += Its.bError;
                Says.Add((Its.bError ? TEXT("- NOT DONE: ") : TEXT("- ")) + Its.Text);
            }
            if (Bad)
                return FResult::Error(FString::Printf(TEXT("%s: %d of %d can't be done.\n%s"), bNow ? TEXT("Only some were changed") : TEXT("Nothing was changed; leave the bad ones out"), Bad, Ids.Num(), *FString::Join(Says, TEXT("\n"))));
            if (!bDo)
                break;
        }
        return FResult::List(FString::Printf(TEXT("%d buildings:"), Ids.Num()), Says);
    };
}
template <typename F> void AddHand(TArray<FVibeTool> &Tools, FVibeTool Out, F Body)
{
    Out.bChanges = true;
    Out.Describe = AtOnce([Body](const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input) { return Body(Caller, World, Input, false); });
    Out.Run = AtOnce([Body](const FVibeCaller &Caller, UWorld &World, const FJsonObject &Input) { return Body(Caller, World, Input, true); });
    Tools.Add(MoveTemp(Out));
}

void AddAll(TArray<FVibeTool> &Tools)
{
    Tools.Add(VibeToolsLook::Tool());
    AddEye(Tools,
           Tool(TEXT("factory_overview"),
                TEXT("The whole factory at a glance: stopped machines grouped by cause with a few ids each, power per circuit, and every kind of building with counts, status and average productivity. ")
                TEXT("Start here for \"what's wrong\", \"how is my factory doing\" or anything about the factory as a whole; then use machines or power for detail."),
                TEXT("")),
           SeeFactory);
    AddEye(Tools,
           Tool(TEXT("machines"),
                TEXT("Lists production machines, miners, extractors and generators, nearest to the player first. For each: id, what it makes, status and why it stopped, clock speed in percent and the most its power ")
                TEXT("shards allow, productivity in percent over the last minutes, what it uses and makes per minute at its present clock when never waiting (fluids in m3), MW, and position. ")
                TEXT("All filters are optional and all given ones must fit. Ids such as \"m12\" are what the other tools take; they last until the game closes. ")
                TEXT("Machines pause briefly between cycles, so judge by productivity, not by one \"idle\"."),
                TEXT(R"("id":{"type":"string","maxLength":20,"description":"Only this machine, e.g. m12. Other filters are then ignored."},)")
                TEXT(R"("name":{"type":"string","maxLength":100,"description":"Part of the building's name, e.g. Constructor"},)")
                TEXT(R"("recipe":{"type":"string","maxLength":100,"description":"Part of the name of its recipe, product, resource or fuel, e.g. Iron Plate"},)")
                TEXT(R"("status":{"type":"string","enum":["running","idle","paused","no_power","stopped"],"description":"stopped is every one that is not running; paused is on standby"},)")
                TEXT(R"("within":{"type":"number","minimum":1,"maximum":20000,"description":"Only within this many metres of the player"},)")
                TEXT(R"("limit":{"type":"integer","minimum":1,"maximum":100,"description":"How many to list, 25 if left out"})")),
           SeeMachines);
    AddEye(Tools,
           Tool(TEXT("power"),
                TEXT("Every power circuit with something on it: MW made, capacity, MW used, the most it could use at once, whether its fuse has blown, batteries, its biggest users by kind, and buildings that need power but have no wire. ")
                TEXT("Use it for blackouts, blown fuses, or to see whether there is power to spare before adding or overclocking machines."),
                TEXT("")),
           SeePower);
    AddEye(Tools,
           Tool(TEXT("storage"),
                TEXT("What is stored in containers and fluid tanks near the player, with the ids of those that hold most, and in the Dimensional Depot, which can be used from anywhere. ")
                TEXT("Use it for \"do I have enough\" and \"where is my\". It does not count the player's inventory (see player) or what is on belts and in machines."),
                TEXT(R"("item":{"type":"string","maxLength":100,"description":"Only items with this in their name; all if left out"},)")
                TEXT(R"("radius":{"type":"number","minimum":1,"maximum":20000,"description":"Metres around the player, 100 if left out; 20000 is the whole map"})")),
           SeeStorage);
    AddEye(Tools,
           Tool(TEXT("player"),
                TEXT("The player's position and heading, inventory, the Space Elevator phase and the milestone picked in the HUB with what each still needs. Use it for \"what should I do next\" and before promising that the player can afford something."),
                TEXT("")),
           SeePlayer);
    AddEye(Tools,
           Tool(TEXT("recipes"),
                TEXT("The recipes the player has unlocked that make an item (or use it): ingredients, amounts per cycle, rates per minute for one machine at 100% clock, and which unlocked machines run it. ")
                TEXT("For a building it gives the cost of placing it. Use it before working out ratios or calling set_recipe or build: this save may have alternate or modded recipes, so don't rely on memory."),
                TEXT(R"("item":{"type":"string","maxLength":100,"description":"The item's name, e.g. Iron Plate. A full name finds just that item, part of one finds all that have it."},)")
                TEXT(R"("find":{"type":"string","enum":["makes","uses"],"description":"makes, if left out: recipes that make the item. uses: recipes that need it."})"),
                TEXT(R"("item")")),
           SeeRecipes);
    AddEye(Tools,
           Tool(TEXT("about"),
                TEXT("What a building or item is, of the game or of any mod, unlocked or not: which mod it is from, its description, how that mod works, what unlocks it, its cost, how many stand, and its name, room and ports for plans. ")
                TEXT("Use it whenever the player names something you don't know for certain, before saying that you don't know it, and before you put a mod's building in a plan. The player's own words will do: \"item input teleporter\". ")
                TEXT("With only mod it tells how that mod is used and lists what it adds. With neither it lists the mods."),
                TEXT(R"("name":{"type":"string","maxLength":100,"description":"The building or item, as the player says it"},)")
                TEXT(R"("mod":{"type":"string","maxLength":100,"description":"Only from this mod, e.g. Teleport Logistics"})")),
           SeeAbout);
    AddEye(Tools,
           Tool(TEXT("nearby"),
                TEXT("Buildings of every kind around the player, nearest first: id, position in metres (x is east, y is south, z is up), which way they are turned in degrees, distance, and what signs say. ")
                TEXT("Use it to find out what \"this\" or \"that one\" is, to get the id of a sign or container, or to see what is in the way. Foundations, walls and beams are not listed. ")
                TEXT("For how machines are doing, use machines."),
                TEXT(R"("radius":{"type":"number","minimum":1,"maximum":1000,"description":"Metres around the player, 30 if left out"},)")
                TEXT(R"("name":{"type":"string","maxLength":100,"description":"Part of the building's name, e.g. Sign; all if left out"},)")
                TEXT(R"("limit":{"type":"integer","minimum":1,"maximum":150,"description":"How many to list, 40 if left out"})")),
           SeeNearby);
    AddEye(Tools,
           Tool(TEXT("inspect"),
                TEXT("Everything about one building, and where each of its belts and pipes leads: the machines or containers at the other end, through all splitters and mergers, loose ends, and the slowest belt on the way. ")
                TEXT("Without an id it is what the player points at right now: use that first for \"this\", \"that\" or \"what am I looking at\". With an id, use it to find out why a machine gets nothing or can't get rid of what it makes, going from one machine to the next."),
                TEXT(R"("id":{"type":"string","maxLength":20,"description":"The building, e.g. m12. Left out: what the player points at."})")),
           Inspect);
    AddEye(Tools,
           Tool(TEXT("resource_nodes"),
                TEXT("Resource nodes, wells and geysers nearest to the player, as far as their scanner knows the resource: purity, whether something is built on it, place, distance and direction. ")
                TEXT("Use it for \"where is the nearest\" and before planning a new factory. ping_map can then mark one."),
                TEXT(R"("resource":{"type":"string","maxLength":100,"description":"Part of its name, e.g. Copper Ore; all if left out"},)")
                TEXT(R"("free_only":{"type":"boolean","description":"Leave out nodes that are in use; true if left out"},)")
                TEXT(R"("limit":{"type":"integer","minimum":1,"maximum":50,"description":"How many to list, 8 if left out"})")),
           SeeNodes);
    AddEye(Tools,
           Tool(TEXT("plan_production"),
                TEXT("Works out a whole production line for so many of an item a minute, down to raw materials, with the recipes that are unlocked: how many of each machine, their clock speed, what goes in and out, and the power. ")
                TEXT("Always use it instead of doing such sums yourself. It takes the plain recipes unless you name others, builds nothing, and doesn't look at what the factory already makes."),
                TEXT(R"("item":{"type":"string","maxLength":100,"description":"The item's name, e.g. Reinforced Iron Plate"},)")
                TEXT(R"("per_minute":{"type":"number","minimum":0.001,"maximum":1000000,"description":"How many a minute; m3 for fluids"},)")
                TEXT(R"("recipes":{"type":"string","maxLength":1000,"description":"Full names of other recipes to use, with commas between them, e.g. Alternate: Pure Iron Ingot"})"),
                TEXT(R"("item","per_minute")")),
           PlanProduction);
    AddHand(Tools,
            Tool(TEXT("set_recipe"),
                 TEXT("Sets what one or more production machines make. The recipe must be unlocked and fit the machine; a wrong name is answered with the ones that do. Solid items in the machine go to the player's inventory, and it is refused if they ")
                 TEXT("don't fit; fluids in it are lost. Belts still bring the old ingredients, so think of what feeds it and what it feeds."),
                 TEXT(R"("id":{"type":"string","maxLength":500,"description":"The machine, e.g. m12, or several: m12, m13, m14"},)")
                 TEXT(R"("recipe":{"type":"string","maxLength":100,"description":"The recipe's full name as recipes gives it, e.g. Alternate: Pure Iron Ingot"})"),
                 TEXT(R"("id","recipe")")),
            ForEachId(SetRecipe));
    AddHand(Tools,
            Tool(TEXT("set_clock"),
                 TEXT("Sets the clock speed of machines, miners or generators in percent. 100 is normal. More than 100 needs power shards in the machine, which only the player can put in: machines says how much its shards allow. ")
                 TEXT("Power use rises faster than speed, so check power first. Lower it to save power where a machine is often idle because its output is full."),
                 TEXT(R"("id":{"type":"string","maxLength":500,"description":"The machine, e.g. m12, or several: m12, m13, m14"},)")
                 TEXT(R"("percent":{"type":"number","minimum":1,"maximum":1000,"description":"For example 75, or 133.3333"})"),
                 TEXT(R"("id","percent")")),
            ForEachId(SetClock));
    AddHand(Tools,
            Tool(TEXT("set_running"),
                 TEXT("Switches machines, miners or generators on, or puts them on standby, as their standby button does. On standby a machine makes nothing and keeps what is in it. ")
                 TEXT("It doesn't help a machine that is stopped for want of items, power or room."),
                 TEXT(R"("id":{"type":"string","maxLength":500,"description":"The machine, e.g. m12, or several: m12, m13, m14"},)")
                 TEXT(R"("running":{"type":"boolean","description":"true: on. false: standby."})"),
                 TEXT(R"("id","running")")),
            ForEachId(SetRunning));
    AddHand(Tools,
            Tool(TEXT("set_sign"),
                 TEXT("Changes the main text of a sign that is already there, keeping its colours. Find signs and their ids with nearby (name: Sign). A sign whose layout shows only an icon gets a layout with text. ")
                 TEXT("Keep it to a few words, or it is too small to read."),
                 TEXT(R"("id":{"type":"string","maxLength":20,"description":"The sign, e.g. m12"},)")
                 TEXT(R"("text":{"type":"string","maxLength":256,"description":"What it will say, on one line"})"),
                 TEXT(R"("id","text")")),
            SetSign);
    AddHand(Tools,
            Tool(TEXT("ping_map"),
                 TEXT("Puts a named marker on the map and the compass that every player sees, at a building or a place. Use it to show the player the way to something that is not in view. ")
                 TEXT("Give an id, or x and y. Markers stay until a player removes them, so one or two are enough."),
                 TEXT(R"("name":{"type":"string","maxLength":64,"description":"What the marker is called"},)")
                 TEXT(R"("id":{"type":"string","maxLength":20,"description":"The building to mark, e.g. m12"},)")
                 TEXT(R"("x":{"type":"number","minimum":-5000,"maximum":5000,"description":"Metres, east is positive"},)")
                 TEXT(R"("y":{"type":"number","minimum":-5000,"maximum":5000,"description":"Metres, south is positive"},)")
                 TEXT(R"("z":{"type":"number","minimum":-1000,"maximum":5000,"description":"Metres up; the player's height if left out"})"),
                 TEXT(R"("name")")),
            PingMap);
}
} // namespace VibeToolsWorld

void VibeTools::AddTools(TArray<FVibeTool> &Tools) { VibeToolsWorld::AddAll(Tools); }
