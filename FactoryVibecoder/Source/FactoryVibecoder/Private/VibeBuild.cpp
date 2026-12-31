// Vibe building: from a plan as the AI wrote it to buildings that stand. All of it is on the game thread, and a whole build is one call: nothing
// else (another player, a belt, somebody leaving) can happen between the last check and the last part. The materials are taken after everything
// stands, so a build that fails has nothing to give back.
//
// A plan is laid out in metres: x to the right and y ahead, as the player looks at it. In the game that is the site: its local +Y is ahead and
// its local +X is LEFT. So a machine with no turn has its own +Y, where nearly all have their outputs, pointing away from the player.
#include "VibeBuild.h"
#include "Algo/StableSort.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableBlueprintDesigner.h"
#include "Buildables/FGBuildableConveyorAttachment.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Buildables/FGBuildableConveyorLift.h"
#include "Buildables/FGBuildableFoundation.h"
#include "Buildables/FGBuildableGeneratorFuel.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Buildables/FGBuildablePipeline.h"
#include "FGBuildablePipelineFlowIndicator.h"
#include "Buildables/FGBuildablePipelineAttachment.h"
#include "Buildables/FGBuildablePipelineJunction.h"
#include "Buildables/FGBuildablePipeReservoir.h"
#include "Buildables/FGBuildablePowerPole.h"
#include "Buildables/FGBuildableRamp.h"
#include "Buildables/FGBuildableResourceSink.h"
#include "Buildables/FGBuildableStorage.h"
#include "Buildables/FGBuildableWall.h"
#include "Buildables/FGBuildableWire.h"
#include "Components/CapsuleComponent.h"
#include "Components/LineBatchComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGBlueprintSubsystem.h"
#include "FGBuildableSubsystem.h"
#include "FGCentralStorageSubsystem.h"
#include "FGCharacterPlayer.h"
#include "FGClearanceInterface.h"
#include "FGDismantleInterface.h"
#include "FGFactoryConnectionComponent.h"
#include "FGInventoryComponent.h"
#include "FGInventoryLibrary.h"
#include "FGLightweightBuildableSubsystem.h"
#include "FGPipeConnectionComponent.h"
#include "FGPipeSubsystem.h"
#include "FGPlayerController.h"
#include "FGPlayerState.h"
#include "FGPowerConnectionComponent.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGUnlockSubsystem.h"
#include "FGVehicle.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Resources/FGBuildingDescriptor.h"
#include "Resources/FGItemDescriptor.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TimerManager.h"
#include "FactoryVibecoder.h"

namespace VibePlan
{
using FItem = TSubclassOf<UFGItemDescriptor>;
using FRecipeClass = TSubclassOf<UFGRecipe>;
using FBuildClass = TSubclassOf<AFGBuildable>;

constexpr double Metre = 100.;
constexpr double Storey = 400.;       // a level: the height of a wall
using VibeTools::Reach;               // from the player
constexpr double Ahead = 1200.;       // where a plan's 0, 0 is, from the player: on a foundation it can be 4 m nearer
constexpr double BeltHeight = 100.;   // of a machine's belt ports, and so of a splitter's middle
constexpr double Bend = 200.;         // the belt and pipe holograms' radius is 199
constexpr double MaxRun = 5600.;      // their longest
constexpr double MaxSlope = .7;       // their steepest is 35 degrees
constexpr int32 LeastTiles = 4;       // as the smallest one. The game takes a file with less for an old one, and forgets its size
constexpr int32 MostTiles = 12;       // of 8 m, each way: twice the game's largest Blueprint Designer. A row of machines soon needs more than that one
constexpr double Aloft = 30000.;      // a blueprint's parts stand this far above the player, for a moment
constexpr double OwnRoom = 350.;      // a port sits up to 3 m inside its own building
constexpr double Tile = 8.;           // metres: a foundation
constexpr int32 MostBodies = 500;     // with every piece of the halls
constexpr int32 MostLinks = 200;

#if FACTORYVIBECODER_SELFTEST
/** The part or link that fails to build, counted from 0. For the check of the roll-back. */
int32 FailAt = INDEX_NONE;
#endif

/** The example in the layout guide. The self-test builds it. */
const TCHAR *const Example =
    TEXT(R"({"name":"Iron plates","parts":[{"id":"ore","buildable":"StorageContainerMk1","x":0,"y":0},)"
         R"({"id":"smelt","buildable":"SmelterMk1","x":0,"y":14,"recipe":"IngotIron"},{"id":"press","buildable":"ConstructorMk1","x":0,"y":27,"recipe":"IronPlate"},)"
         R"({"id":"plates","buildable":"StorageContainerMk1","x":0,"y":41},{"id":"pole","buildable":"PowerPoleMk1","x":6,"y":20},)"
         R"({"id":"burner","buildable":"GeneratorBiomass_Automated","x":14,"y":20}],)"
         R"("links":[{"type":"belt","from":"ore","to":"smelt"},{"type":"belt","from":"smelt","to":"press"},{"type":"belt","from":"press","to":"plates"},)"
         R"({"type":"power","from":"burner","to":"pole"},{"type":"power","from":"pole","to":"smelt"},{"type":"power","from":"pole","to":"press"}]})");

// --- What a building is like, from its class ---------------------------------------------------------------------------------

enum class EKind : uint8
{
    Belt,
    Pipe,
    Power
};

struct FPort
{
    FString Name;      // for the AI: "in1", numbered from the left as it stands without a turn
    FString Component; // in the actor
    EKind Kind = EKind::Belt;
    int32 Way = 0; // -1 takes in, 1 gives out, 0 either
    int32 Left = 0; // how many more links it takes
    FTransform Local;
};

/** A box to keep clear of. A soft one is only half its size: the game lets those overlap, with a warning, and so far that is fine. */
struct FSolid
{
    FVector Middle = FVector::ZeroVector;
    FQuat Turn = FQuat::Identity;
    FVector Half = FVector::ZeroVector;
    bool bHard = false;
    bool bFloor = false, bLift = false; // a lift goes through floors
    bool bWall = false;                 // thin, but as wide and high as it looks
    bool bHole = false;                 // a wall for belts to go through
    int32 Body = INDEX_NONE;        // of the plan
    const AActor *Actor = nullptr;  // or a building, player or vehicle in the world
    const UClass *Class = nullptr;  // or something without an actor, such as a foundation

    FBox Bounds() const
    {
        const FVector Out = Turn.GetAxisX().GetAbs() * Half.X + Turn.GetAxisY().GetAbs() * Half.Y + Turn.GetAxisZ().GetAbs() * Half.Z;
        return FBox(Middle - Out, Middle + Out);
    }
};

const AFGBuildable &Defaults(FBuildClass Class) { return *Class->GetDefaultObject<AFGBuildable>(); }

/** "ConstructorMk1" for Build_ConstructorMk1_C, "IronPlate" for Recipe_IronPlate_C. */
FString Stem(FString Name)
{
    Name.TrimStartAndEndInline();
    Name.RemoveFromEnd(TEXT("_C"));
    if (!Name.RemoveFromStart(TEXT("Build_")))
        Name.RemoveFromStart(TEXT("Recipe_"));
    return Name;
}
FString NameOf(FItem Item) { return UFGItemDescriptor::GetItemName(Item).ToString(); }
FString NameOf(const UClass *Building)
{
    const FText &Shown = Defaults(const_cast<UClass *>(Building)).mDisplayName;
    return Shown.IsEmpty() ? Stem(Building->GetName()) : Shown.ToString();
}

/** The floor pieces that are flat on top. */
bool IsFloor(const UClass *Class) { return Class->IsChildOf<AFGBuildableFoundation>() && !Class->IsChildOf<AFGBuildableRamp>(); }

/** The plain slopes, one foundation long: a ramp or stairs. The corners and double ones have their middle elsewhere. */
bool IsRamp(const UClass *Class)
{
    const FString Name = Stem(Class->GetName());
    return Class->IsChildOf<AFGBuildableRamp>() && (Name.StartsWith(TEXT("Ramp_")) || Name.StartsWith(TEXT("Stair_"))) && Name.Contains(TEXT("_8x")) && !Name.Contains(TEXT("Corner")) && !Name.Contains(TEXT("Up")) &&
           !Name.Contains(TEXT("Down")) && !Name.Contains(TEXT("Inv"));
}
bool IsLift(const UClass *Class) { return Class->IsChildOf<AFGBuildableConveyorLift>(); }

/** From our "no turn", facing ahead, to the game's. A wall faces its +X, a ramp's high end is at its -X, and a lift's +X is where it is fed from. */
double YawOf(const UClass *Class) { return Class->IsChildOf<AFGBuildableWall>() ? 90. : IsRamp(Class) || IsLift(Class) ? -90. : 0.; }

/** Ports of a class (bLive false: Of is its defaults) or of a building in the world. */
TArray<FPort> PortsOf(const AFGBuildable &Of, bool bLive)
{
    TArray<FPort> Out;
    const auto Each = [&Of, bLive, &Out]<class T>(TArray<T *> Found, TFunctionRef<bool(const T &, FPort &)> Read) {
        if (bLive)
            Of.GetComponents(Found);
        else
            Of.GetDefaultComponents(Found);
        for (const T *One : Found)
        {
            FPort Port;
            if (!One || !Read(*One, Port))
                continue;
            Port.Component = One->GetName();
            Port.Component.RemoveFromEnd(TEXT("_GEN_VARIABLE"));
            // In a class, ports hang straight under the root in every building of the game. Join checks it on the real one.
            Port.Local = bLive ? One->GetComponentTransform().GetRelativeTransform(Of.GetActorTransform()) : One->GetRelativeTransform();
            Port.Local.SetScale3D(FVector::OneVector);
            Out.Add(MoveTemp(Port));
        }
    };
    Each(TArray<UFGFactoryConnectionComponent *>(), TFunctionRef<bool(const UFGFactoryConnectionComponent &, FPort &)>([](const UFGFactoryConnectionComponent &One, FPort &Port) {
             const EFactoryConnectionDirection Way = One.GetDirection();
             Port.Way = Way == EFactoryConnectionDirection::FCD_INPUT ? -1 : Way == EFactoryConnectionDirection::FCD_OUTPUT ? 1 : 0;
             Port.Left = One.IsConnected() ? 0 : 1;
             return Port.Way != 0 || Way == EFactoryConnectionDirection::FCD_ANY;
         }));
    Each(TArray<UFGPipeConnectionComponent *>(), TFunctionRef<bool(const UFGPipeConnectionComponent &, FPort &)>([](const UFGPipeConnectionComponent &One, FPort &Port) {
             const EPipeConnectionType Way = One.GetPipeConnectionType();
             Port.Kind = EKind::Pipe;
             Port.Way = Way == EPipeConnectionType::PCT_CONSUMER ? -1 : Way == EPipeConnectionType::PCT_PRODUCER ? 1 : 0;
             Port.Left = One.IsConnected() ? 0 : 1;
             return Port.Way != 0 || Way == EPipeConnectionType::PCT_ANY;
         }));
    Each(TArray<UFGPowerConnectionComponent *>(), TFunctionRef<bool(const UFGPowerConnectionComponent &, FPort &)>([bLive](const UFGPowerConnectionComponent &One, FPort &Port) {
             Port.Kind = EKind::Power;
             if (bLive)
                 Port.Left = One.GetNumFreeConnections();
             else
             {
                 // GetMaxNumConnections needs a world. The two numbers it goes by are protected, but they are properties.
                 static const auto *Most = FindFProperty<FIntProperty>(UFGCircuitConnectionComponent::StaticClass(), TEXT("mMaxNumConnectionLinks"));
                 static const auto *Chains = FindFProperty<FBoolProperty>(UFGCircuitConnectionComponent::StaticClass(), TEXT("mAllowDaisyChaining"));
                 Port.Left = Most ? Most->GetPropertyValue_InContainer(&One) : 1;
                 if (Chains && Chains->GetPropertyValue_InContainer(&One))
                     Port.Left = -Port.Left; // MakePlan knows whether that is unlocked
             }
             return !One.IsHidden() && One.GetPowerConnectionType() != EPowerConnectionType::PCT_PowerTower;
         }));
    Out.StableSort([](const FPort &A, const FPort &B) {
        if (A.Kind != B.Kind)
            return A.Kind < B.Kind;
        if (A.Way != B.Way)
            return A.Way < B.Way;
        const FVector To = B.Local.GetLocation() - A.Local.GetLocation();
        // The site's +X is left. Rounded: some of the game's ports are a hair off.
        return FMath::Abs(To.X) > 1. ? To.X < 0. : FMath::Abs(To.Y) > 1. ? To.Y > 0. : To.Z > 1.;
    });
    TMap<FString, int32> Count;
    for (FPort &Port : Out)
    {
        const TCHAR *Way = Port.Way < 0 ? TEXT("in") : Port.Way > 0 ? TEXT("out") : TEXT("any");
        const FString Base = Port.Kind == EKind::Power ? FString(TEXT("power")) : Port.Kind == EKind::Pipe ? FString(TEXT("pipe_")) + Way : FString(Way);
        Port.Name = FString::Printf(TEXT("%s%d"), *Base, ++Count.FindOrAdd(Base));
    }
    return Out;
}

void AddSolids(const TArray<FFGClearanceData> &Clearance, const UClass *Of, const FTransform &At, const FSolid &Like, TArray<FSolid> &Out)
{
    for (const FFGClearanceData &Each : Clearance)
        if (Each.IsValid())
        {
            FSolid &Solid = Out.Add_GetRef(Like);
            const FTransform Box = Each.RelativeTransform * At;
            Solid.Middle = Box.TransformPosition(Each.ClearanceBox.GetCenter());
            Solid.Turn = Box.GetRotation();
            Solid.bHard = Each.Type != EClearanceType::CT_Soft;
            // 2 cm off, so neighbours may touch.
            Solid.Half = Each.ClearanceBox.GetExtent() * Box.GetScale3D().GetAbs() * (Solid.bHard ? 1. : .5) - FVector(2.);
            Solid.bFloor = Of->IsChildOf<AFGBuildableFoundation>();
            Solid.bLift = IsLift(Of);
            Solid.bWall = Of->IsChildOf<AFGBuildableWall>();
            Solid.bHole = Solid.bWall && Of->GetName().Contains(TEXT("Conveyor"));
            if (Solid.bWall) // 30 cm off each end: two walls meet in a corner
                Solid.Half = FVector(10., Each.ClearanceBox.GetExtent().Y - 30., Each.ClearanceBox.GetExtent().Z - 2.);
            Solid.Half = Solid.Half.ComponentMax(FVector::ZeroVector);
        }
}
TArray<FFGClearanceData> ClearanceOf(FBuildClass Class)
{
    TArray<FFGClearanceData> Out;
    Defaults(Class).GetClearanceData_Implementation(Out);
    return Out;
}

/** Two boxes at any angle overlap: no line between them on any of the 15 axes that could show one. */
bool Overlap(const FSolid &A, const FSolid &B)
{
    const FVector Off = B.Middle - A.Middle;
    if (Off.SizeSquared() > FMath::Square(A.Half.Size() + B.Half.Size()))
        return false;
    const FVector Sides[2][3] = {{A.Turn.GetAxisX(), A.Turn.GetAxisY(), A.Turn.GetAxisZ()}, {B.Turn.GetAxisX(), B.Turn.GetAxisY(), B.Turn.GetAxisZ()}};
    const auto Apart = [&](const FVector &Axis) {
        double Room = 0.;
        for (int32 Index = 0; Index < 3; ++Index)
            Room += FMath::Abs(Sides[0][Index] | Axis) * A.Half[Index] + FMath::Abs(Sides[1][Index] | Axis) * B.Half[Index];
        return Axis.SizeSquared() > UE_KINDA_SMALL_NUMBER && FMath::Abs(Off | Axis) >= Room;
    };
    if ((A.bLift && B.bFloor) || (B.bLift && A.bFloor))
        return false;
    for (int32 One = 0; One < 3; ++One)
    {
        if (Apart(Sides[0][One]) || Apart(Sides[1][One]))
            return false;
        for (int32 Other = 0; Other < 3; ++Other)
            if (Apart(Sides[0][One] ^ Sides[1][Other]))
                return false;
    }
    return true;
}

/** Another mod's own kind of building, such as a teleporter or a tank: made straight from the game's plainest one, so it needs no node, track or
 *  partner to stand, with a belt or pipe port and a known size. */
bool IsPlainOfMod(FBuildClass Class)
{
    const UClass *Base = Class;
    while (Base && VibeTools::ModOf(Base))
        Base = Base->GetSuperClass();
    return Base != Class.Get() && Base == AFGBuildableFactory::StaticClass() && PortsOf(Defaults(Class), false).ContainsByPredicate([](const FPort &Port) { return Port.Kind != EKind::Power; }) &&
           ClearanceOf(Class).ContainsByPredicate([](const FFGClearanceData &Each) { return Each.IsValid(); });
}

/** Why a class can't be in a plan; empty if it can. */
FString NotInPlans(FBuildClass Class)
{
    const UClass *Kind = Class;
    if (Kind->IsChildOf<AFGBuildablePowerPole>())
        return GetDefault<AFGBuildablePowerPole>(Class)->GetPowerPoleType() == EPowerPoleType::PPT_POLE ? TEXT("") : TEXT("only power poles that stand on the floor can be in a plan");
    if (IsFloor(Kind) || IsRamp(Kind) || IsLift(Kind) || Kind->IsChildOf<AFGBuildableWall>() || Kind->IsChildOf<AFGBuildableManufacturer>() || Kind->IsChildOf<AFGBuildableStorage>() || Kind->IsChildOf<AFGBuildableConveyorAttachment>() ||
        Kind->IsChildOf<AFGBuildablePipelineJunction>() || Kind->IsChildOf<AFGBuildablePipeReservoir>() || Kind->IsChildOf<AFGBuildableGeneratorFuel>() || Kind->IsChildOf<AFGBuildableResourceSink>() || IsPlainOfMod(Class))
        return FString();
    if (Kind->IsChildOf<AFGBuildableConveyorBase>() || Kind->IsChildOf<AFGBuildablePipeBase>() || Kind->IsChildOf<AFGBuildableWire>())
        return TEXT("belts, pipes and power lines go in \"links\", not \"parts\"");
    return TEXT("a plan can only hold machines, fuel generators, containers, tanks, splitters, mergers, pipe junctions, power poles, the AWESOME Sink, conveyor lifts, foundations, straight ramps and walls; "
                "ask the player to place this one by hand");
}

/** How far a class's origin is above the floor it stands on. */
double LiftOf(FBuildClass Class, const TArray<FPort> &Ports)
{
    if (IsFloor(Class))
        return GetDefault<AFGBuildableFoundation>(Class)->mHeight * -.5; // a floor's level is its top
    if (IsRamp(Class))
        return GetDefault<AFGBuildableFoundation>(Class)->mHeight * .5; // and a ramp's is its low end
    if (IsLift(Class))
        return BeltHeight;
    if (Ports.Num() && Class->IsChildOf<AFGBuildableConveyorAttachment>())
        return BeltHeight - Ports[0].Local.GetLocation().Z;
    if (Ports.Num() && Class->IsChildOf<AFGBuildablePipelineAttachment>())
        return AFGBuildablePipeBase::DEFAULT_PIPE_HEIGHT - Ports[0].Local.GetLocation().Z;
    return 0.;
}

// --- Names -------------------------------------------------------------------------------------------------------------------

/** Something the player has unlocked, by the two names the AI may use. */
struct FNamed
{
    FString Stem, Shown;
    FRecipeClass Recipe;
    FBuildClass Building; // for a building
};

TArray<FNamed> UnlockedBuildings(const AFGRecipeManager &Recipes)
{
    TArray<FNamed> Out;
    TSet<UClass *> Known;
    for (const FRecipeClass &Recipe : Recipes.GetAllAvailableRecipes())
    {
        if (!Recipe)
            continue;
        const TArray<FItemAmount> Products = UFGRecipe::GetProducts(Recipe);
        if (Products.Num() != 1 || !Products[0].ItemClass || !Products[0].ItemClass->IsChildOf<UFGBuildingDescriptor>())
            continue;
        const FBuildClass Building = UFGBuildingDescriptor::GetBuildableClass(TSubclassOf<UFGBuildingDescriptor>(Products[0].ItemClass.Get()));
        if (Building && !Known.Contains(Building))
        {
            Known.Add(Building);
            Out.Add({Stem(Building->GetName()), NameOf(Building.Get()), Recipe, Building});
        }
    }
    return Out;
}

/** The one that Want names. Null with the reason, and names that are close, if there is none or more than one. */
const FNamed *Pick(const TArray<FNamed> &All, const FString &Want, const TCHAR *What, FString &Why)
{
    const FString Name = Stem(Want);
    TArray<const FNamed *> Same, Close;
    for (const FNamed &Each : All)
    {
        if (Each.Stem.Equals(Name, ESearchCase::IgnoreCase))
            return &Each;
        if (Each.Shown.Equals(Name, ESearchCase::IgnoreCase))
            Same.Add(&Each);
        else if (Name.Len() > 2 && (Each.Stem.Contains(Name) || Each.Shown.Contains(Name) || Name.Contains(Each.Stem)))
            Close.Add(&Each);
    }
    if (Same.Num() == 1)
        return Same[0];
    const auto List = [](const TArray<const FNamed *> &Of) {
        TArray<FString> Names;
        for (const FNamed *Each : Of)
            if (Names.Num() < 8)
                Names.Add(Each->Stem);
        return FString::Join(Names, TEXT(", "));
    };
    if (Same.Num())
        Why = FString::Printf(TEXT("\"%s\" is the name of more than one %s: use one of %s"), *Want, What, *List(Same));
    else
        Why = FString::Printf(TEXT("there is no %s \"%s\", or it is not unlocked%s"), What, *Want, Close.Num() ? *(TEXT("; close to it: ") + List(Close)) : TEXT(""));
    return nullptr;
}

// --- The way of a belt or pipe -------------------------------------------------------------------------------------------------

struct FRoute
{
    FString Why; // it can't be done
    TArray<FSplinePointData> Points; // from the start, along the world's axes
    double Length = 0.;
    TArray<FVector> Steps; // every half metre or less, in the world
    TArray<double> Along;  // how far along each is
};

/** Straight pieces and bends of 2 m radius from a port to another, both given with where they face. It has the shapes a player gets most: straight,
 *  one bend, sideways and U-turn. Height changes over the longest straight piece.
 *  ponytail: no way round an obstacle; the AI moves the part or adds a splitter instead. A path search could go here. */
FRoute Lay(const FVector &From, const FVector &Out, const FVector &To, const FVector &Into)
{
    FRoute Route;
    const auto No = [&Route](FString Why) {
        Route.Why = MoveTemp(Why);
        return Route;
    };
    if (FMath::Abs(Out.Z) > .05 || FMath::Abs(Into.Z) > .05)
        return No(TEXT("a port there faces up or down"));
    const FVector Fwd = Out.GetSafeNormal2D(), Right(-Fwd.Y, Fwd.X, 0.), Off = To - From, End = -Into.GetSafeNormal2D();
    const double Far = Off | Fwd, Side = Off | Right, Rise = Off.Z, Straight = End | Fwd, Turn = End | Right;
    const double Hand = Side < 0. ? -1. : 1.;
    /** A straight length or a turn, to the right if positive. */
    struct FPiece
    {
        double Run, Angle;
    };
    TArray<FPiece> Pieces;
    if (Straight > .998)
    {
        if (FMath::Abs(Side) < 1.)
        {
            if (Far < 100.)
                return No(Far < 0. ? TEXT("it would have to go backwards: the parts are the wrong way round") : TEXT("the ports are less than 1 m apart"));
            Pieces = {{Far, 0.}};
        }
        else
        {
            const double Angle = FMath::Abs(Side) >= 2. * Bend ? UE_DOUBLE_HALF_PI : FMath::Acos(1. - FMath::Abs(Side) / (2. * Bend));
            const double Spare = Far - 2. * Bend * FMath::Sin(Angle);
            if (Spare < 0.)
                return No(FString::Printf(TEXT("to go sideways it needs %.1f m more between the ports"), -Spare / Metre));
            Pieces = {{Spare / 2., 0.}, {0., Angle * Hand}, {FMath::Max(0., FMath::Abs(Side) - 2. * Bend), 0.}, {0., -Angle * Hand}, {Spare / 2., 0.}};
        }
    }
    else if (Straight < -.998)
    {
        if (FMath::Abs(Side) < 2. * Bend)
            return No(TEXT("for a U-turn the ports have to be at least 4 m apart sideways"));
        // 3 m further than it must, to come out of the building first.
        Pieces = {{FMath::Max(Far, 0.) + 300., 0.}, {0., UE_DOUBLE_HALF_PI * Hand}, {FMath::Abs(Side) - 2. * Bend, 0.}, {0., UE_DOUBLE_HALF_PI * Hand}, {FMath::Max(-Far, 0.) + 300., 0.}};
    }
    else if (FMath::Abs(Straight) < .05)
    {
        const double Way = Turn < 0. ? -1. : 1.;
        if (Far < Bend || Side * Way < Bend)
            return No(TEXT("for one bend the second port has to be at least 2 m ahead of the first and 2 m to the side it turns to; move or turn a part"));
        Pieces = {{Far - Bend, 0.}, {0., UE_DOUBLE_HALF_PI * Way}, {Side * Way - Bend, 0.}};
    }
    else
        return No(TEXT("the two buildings are not square to each other"));

    Pieces.RemoveAll([](const FPiece &Piece) { return FMath::Abs(Piece.Angle) < UE_KINDA_SMALL_NUMBER && Piece.Run < 1.; });
    int32 Longest = INDEX_NONE;
    for (int32 Index = 0; Index < Pieces.Num(); ++Index)
        if (Pieces[Index].Run > (Longest == INDEX_NONE ? 0. : Pieces[Longest].Run))
            Longest = Index;
    const double Room = Longest == INDEX_NONE ? 0. : Pieces[Longest].Run;
    // It eases in and out, so the middle is half as steep again as the whole.
    const double Needed = 1.5 * FMath::Abs(Rise) / MaxSlope;
    if (FMath::Abs(Rise) > 1. && Room < Needed)
        return No(FString::Printf(TEXT("it is too steep: to go %.1f m %s it needs a straight run of %.1f m, and has %.1f"), FMath::Abs(Rise) / Metre, Rise > 0. ? TEXT("up") : TEXT("down"), Needed / Metre,
                                  Room / Metre));

    FVector At = FVector::ZeroVector;
    double Heading = 0.;
    Route.Points.Emplace(At, Fwd);
    for (int32 Index = 0; Index < Pieces.Num(); ++Index)
    {
        const auto &[Run, Angle] = Pieces[Index];
        const auto Facing = [&] { return Fwd * FMath::Cos(Heading) + Right * FMath::Sin(Heading); };
        const auto Sideways = [&] { return Right * FMath::Cos(Heading) - Fwd * FMath::Sin(Heading); };
        const double Size = Run > 0. ? Run : 4. * FMath::Tan(FMath::Abs(Angle) / 4.) * Bend; // as the game's CalcArcTangentMagnitude
        Route.Points.Last().LeaveTangent = Facing() * Size;
        if (Run > 0.)
            At += Facing() * Run + (Index == Longest ? FVector(0., 0., Rise) : FVector::ZeroVector);
        else
            At += (Facing() * FMath::Sin(FMath::Abs(Angle)) + Sideways() * FMath::Sign(Angle) * (1. - FMath::Cos(Angle))) * Bend;
        Heading += Angle;
        Route.Points.Emplace(At, Facing() * Size);
    }
    Route.Points[0].ArriveTangent = Route.Points[0].LeaveTangent;
    Route.Points.Last().Location = Off; // less than 1 cm of side or height is left out above

    // The same sums as the spline component's, so that the price is the one the game refunds.
    FSplineCurves Curves;
    for (int32 Index = 0; Index < Route.Points.Num(); ++Index)
    {
        const FSplinePointData &Point = Route.Points[Index];
        Curves.Position.Points.Emplace(float(Index), Point.Location, Point.ArriveTangent, Point.LeaveTangent, CIM_CurveUser);
        Curves.Rotation.Points.Emplace(float(Index), FQuat::Identity, FQuat::Identity, FQuat::Identity, CIM_CurveAuto);
        Curves.Scale.Points.Emplace(float(Index), FVector::OneVector, FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);
    }
    Curves.UpdateSpline();
    Route.Length = Curves.GetSplineLength();
    if (Route.Length > MaxRun)
        return No(FString::Printf(TEXT("it would be %.0f m long, and the most is %.0f"), Route.Length / Metre, MaxRun / Metre));

    Route.Steps = {From};
    Route.Along = {0.};
    for (int32 Index = 0; Index + 1 < Route.Points.Num(); ++Index)
    {
        const FSplinePointData &A = Route.Points[Index], &B = Route.Points[Index + 1];
        const int32 Count = FMath::CeilToInt32(FVector::Dist(A.Location, B.Location) * 1.2 / 50.);
        for (int32 Step = 1; Step <= Count; ++Step)
        {
            const FVector Next = From + FMath::CubicInterp(A.Location, A.LeaveTangent, B.Location, B.ArriveTangent, double(Step) / Count);
            Route.Along.Add(Route.Along.Last() + FVector::Dist(Route.Steps.Last(), Next));
            Route.Steps.Add(Next);
        }
    }
    return Route;
}

// --- A plan --------------------------------------------------------------------------------------------------------------------

/** A part, or a building in the world that a link goes to. */
struct FBody
{
    FString Id;
    FBuildClass Class;
    FRecipeClass BuiltWith; // null for one that stands already
    FRecipeClass Makes;
    int32 Level = 0;
    int32 Up = 0; // levels, for a lift; down if negative
    bool bHall = false; // one of a hall's many pieces
    FTransform At;
    TArray<FPort> Ports;
    AFGBuildable *Real = nullptr; // valid within the call only

    FString Who() const { return FString::Printf(TEXT("%s (%s)"), *Id, *NameOf(Class.Get())); }
};

struct FLink
{
    FString Name; // "belt smelt to press"
    EKind Kind = EKind::Belt;
    FBuildClass Class;
    FRecipeClass BuiltWith;
    int32 From = INDEX_NONE, To = INDEX_NONE; // bodies
    int32 FromPort = INDEX_NONE, ToPort = INDEX_NONE;
    FString WantFrom, WantTo;
    FRoute Route;
};

struct FPlan
{
    FString Name;
    FTransform Site; // of 0, 0 on level 0
    TArray<FString> Problems, Notes;
    TArray<FBody> Bodies;
    int32 Parts = 0; // the first so many bodies are to be built
    TArray<FLink> Links;
    TMap<FItem, int32> Cost;
    bool bFree = false;
    FString Place; // where it is, in words
    // To be saved for the player to place, not built: it stands on nothing and links to nothing.
    bool bBlueprint = false;
    FVector Origin = FVector::ZeroVector; // its middle, on the underside of its lowest floor
    FIntVector Tiles = FIntVector::ZeroValue;
};

/** What a part keeps clear. A lift's class doesn't know its height. */
void SolidsOf(const FBody &Body, const FSolid &Like, TArray<FSolid> &Out)
{
    if (!Body.Up)
        return AddSolids(ClearanceOf(Body.Class), Body.Class, Body.At, Like, Out);
    FSolid &Solid = Out.Add_GetRef(Like);
    const double Rise = Body.Up * Storey;
    Solid.Middle = Body.At.TransformPosition(FVector(0., 0., Rise / 2.));
    Solid.Turn = Body.At.GetRotation();
    Solid.Half = FVector(98., 98., FMath::Abs(Rise) / 2. + 90.);
    Solid.bHard = Solid.bLift = true;
}

/** The two ends of a lift that goes Up levels, which the class can't tell. */
TArray<FPort> LiftPorts(FBuildClass Class, int32 Up)
{
    const auto *Lift = GetDefault<AFGBuildableConveyorLift>(Class);
    TArray<FPort> Out;
    for (const bool bIn : {true, false})
    {
        const UFGFactoryConnectionComponent *Its = bIn ? Lift->GetConnection0() : Lift->GetConnection1();
        FPort &Port = Out.AddDefaulted_GetRef();
        Port.Name = bIn ? TEXT("in1") : TEXT("out1");
        Port.Component = Its ? Its->GetName() : FString();
        Port.Way = bIn ? -1 : 1;
        Port.Left = 1;
        Port.Local = bIn ? FTransform::Identity : FTransform(FRotator(0., 180., 0.), FVector(0., 0., Up * Storey));
    }
    return Out;
}

FTransform PortAt(const FPlan &Plan, int32 Body, int32 Port) { return Plan.Bodies[Body].Ports[Port].Local * Plan.Bodies[Body].At; }

/** What the player can build with: the inventory, and the Dimensional Depot. */
struct FPockets
{
    UFGInventoryComponent *Inventory = nullptr;
    AFGCentralStorageSubsystem *Depot = nullptr;
    bool bInventoryFirst = true;

    explicit FPockets(AFGCharacterPlayer &Of) : Inventory(Of.GetInventory()), Depot(AFGCentralStorageSubsystem::Get(Of.GetWorld()))
    {
        if (const auto *Its = Of.GetPlayerState<AFGPlayerState>())
            bInventoryFirst = Its->GetTakeFromInventoryBeforeCentralStorage();
    }
    int64 Count(FItem Item) const { return int64(Inventory->GetNumItems(Item)) + (Depot ? Depot->GetNumItemsFromCentralStorage(Item) : 0); }
};

TOptional<double> GroundAt(const UWorld &World, const FVector &At, double Above, double Below)
{
    FHitResult Hit;
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(VibeBuildGround), false);
    // Where two floor pieces meet, a line can fall between them, so then once more 3 cm aside, in a direction that no floor is turned to.
    for (const FVector &Aside : {FVector::ZeroVector, FVector(3., 1., 0.)})
        if (World.LineTraceSingleByObjectType(Hit, At + Aside + FVector(0., 0., Above), At + Aside - FVector(0., 0., Below), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
            return Hit.ImpactPoint.Z;
    return {};
}

/** The corners and middle of what a part stands on, in the world, at its origin's height. */
TArray<FVector> FeetOf(const FBody &Body)
{
    if (Body.Up)
        return {Body.At.GetLocation()};
    TArray<FSolid> Solids;
    AddSolids(ClearanceOf(Body.Class), Body.Class, FTransform::Identity, FSolid(), Solids);
    FBox Foot(ForceInit);
    for (const FSolid &Solid : Solids)
        Foot += Solid.Bounds();
    TArray<FVector> Out = {Body.At.GetLocation()};
    if (Foot.IsValid && Foot.GetExtent().X > 100. && Foot.GetExtent().Y > 100.)
        for (const double X : {Foot.Min.X + 50., Foot.Max.X - 50.})
            for (const double Y : {Foot.Min.Y + 50., Foot.Max.Y - 50.})
                Out.Add(Body.At.TransformPosition(FVector(X, Y, 0.)));
    return Out;
}

/** An entry in the lightweight subsystem that is in use; the others are left over from what was dismantled. */
bool Stands(const FRuntimeBuildableInstanceData &Piece) { return Piece.BuiltWithRecipe || Piece.Handles.Num(); }

/** The flat floor piece whose top is under At, less than 20 cm off. */
bool FloorAt(UWorld *World, const FVector &At, FTransform &Out)
{
    const auto *Light = AFGLightweightBuildableSubsystem::Get(World);
    if (!Light)
        return false;
    for (const auto &[Class, Pieces] : Light->GetAllLightweightBuildableInstances())
    {
        if (!Class || !IsFloor(Class))
            continue;
        const auto *Floor = GetDefault<AFGBuildableFoundation>(Class);
        for (const FRuntimeBuildableInstanceData &Piece : Pieces)
        {
            const FVector Local = Piece.Transform.InverseTransformPositionNoScale(At);
            if (Stands(Piece) && FMath::Abs(Local.X) <= Floor->mWidth / 2. && FMath::Abs(Local.Y) <= Floor->mDepth / 2. && FMath::Abs(Local.Z - Floor->mHeight / 2.) < 20.)
            {
                Out = FTransform(Piece.Transform.GetRotation(), Piece.Transform.TransformPositionNoScale(FVector(0., 0., Floor->mHeight / 2.)));
                return true;
            }
        }
    }
    return false;
}

/** Puts every part where it goes, seen from Plan.Site. */
void Place(FPlan &Plan, const TArray<FVector> &Spots, const TArray<int32> &Turns)
{
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
    {
        FBody &Body = Plan.Bodies[Index];
        const FVector Local(-Spots[Index].X * Metre, Spots[Index].Y * Metre, Body.Level * Storey + LiftOf(Body.Class, Body.Ports));
        // Turned one after the other, by yaw alone: exact quarters.
        const double Yaw = FRotator::NormalizeAxis(Plan.Site.Rotator().Yaw + 90. * Turns[Index] + YawOf(Body.Class));
        Body.At = FTransform(FRotator(0., Yaw, 0.), Plan.Site.TransformPositionNoScale(Local));
    }
}

/** Where a new plan goes: ahead of the player, square to the world or to the foundation there, on the floor or on the highest ground under it. */
void ChooseSite(UWorld *World, const AFGPlayerController &Player, const AFGCharacterPlayer &Character, FPlan &Plan, const TArray<FVector> &Spots, const TArray<int32> &Turns)
{
    const double View = Player.GetControlRotation().Yaw;
    const double Feet = Character.GetActorLocation().Z - Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    FVector At = Character.GetActorLocation() + FRotator(0., View, 0.).Vector() * Ahead;
    At.Z = Feet;
    FTransform Floor;
    TOptional<double> Ground;
    // The floor the player stands on first: a look down from above could end on the roof of a machine.
    bool bFloor = FloorAt(World, At, Floor);
    if (!bFloor)
    {
        Ground = GroundAt(*World, At, 300., 5000.);
        At.Z = Ground.Get(Feet);
        bFloor = FloorAt(World, At, Floor);
    }
    const double Base = bFloor ? Floor.Rotator().Yaw : 0.;
    const double Yaw = Base + FMath::RoundToDouble((View - Base) / 90.) * 90.;
    if (bFloor)
        At = Floor.GetLocation();
    else
        At = FVector(FMath::GridSnap(At.X, Metre), FMath::GridSnap(At.Y, Metre), At.Z);
    Plan.Site = FTransform(FRotator(0., FRotator::NormalizeAxis(Yaw - 90.), 0.), At);
    if (bFloor || !Ground)
        return;
    Place(Plan, Spots, Turns);
    double Highest = At.Z;
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
        if (Plan.Bodies[Index].Level == 0)
            for (const FVector &Foot : FeetOf(Plan.Bodies[Index]))
                Highest = FMath::Max(Highest, GroundAt(*World, FVector(Foot.X, Foot.Y, At.Z), 400., 1000.).Get(Highest));
    Plan.Site.SetLocation(FVector(At.X, At.Y, Highest));
}

/** Everything in the world in Area that a part or belt could run into. */
TArray<FSolid> SolidsIn(UWorld *World, const FBox &Area)
{
    TArray<FSolid> Out;
    // ponytail: buildings with their middle over 60 m outside the plan are not looked at; only the Space Elevator comes near that size.
    const FBox Wide = Area.ExpandBy(6000.);
    if (auto *Buildings = AFGBuildableSubsystem::Get(World))
        for (AFGBuildable *Each : Buildings->GetAllBuildablesRef())
            if (IsValid(Each) && !Each->GetIsDismantled() && !Each->IsA<AFGBuildableWire>() && Wide.IsInside(Each->GetActorLocation()))
            {
                TArray<FFGClearanceData> Clearance;
                IFGClearanceInterface::Execute_GetClearanceData(Each, Clearance);
                FSolid Like;
                Like.Actor = Each;
                AddSolids(Clearance, Each->GetClass(), Each->GetActorTransform(), Like, Out);
            }
    if (const auto *Light = AFGLightweightBuildableSubsystem::Get(World))
        for (const auto &[Class, Pieces] : Light->GetAllLightweightBuildableInstances())
        {
            if (!Class)
                continue;
            const TArray<FFGClearanceData> Clearance = ClearanceOf(Class);
            FSolid Like;
            Like.Class = Class;
            for (const FRuntimeBuildableInstanceData &Piece : Pieces)
                if (Stands(Piece) && Wide.IsInside(Piece.Transform.GetLocation()))
                    AddSolids(Clearance, Class, Piece.Transform, Like, Out);
        }
    Out.RemoveAllSwap([&Area](const FSolid &Solid) { return !Solid.Bounds().Intersect(Area); });
    for (TActorIterator<APawn> It(World); It; ++It)
        if (It->IsA<AFGCharacterPlayer>() || It->IsA<AFGVehicle>())
        {
            FSolid &Solid = Out.AddDefaulted_GetRef();
            Solid.Actor = *It;
            Solid.Middle = It->GetActorLocation();
            Solid.Half = It->IsA<AFGVehicle>() ? FVector(150., 150., 100.) : FVector(40., 40., 80.);
        }
    return Out;
}

FString WhoIs(const FPlan &Plan, const FSolid &Solid, const AActor *Player)
{
    if (Solid.Body != INDEX_NONE)
        return Plan.Bodies[Solid.Body].Who();
    if (Solid.Actor == Player)
        return TEXT("the player, who stands there");
    if (const auto *Building = Cast<AFGBuildable>(Solid.Actor))
        return FString::Printf(TEXT("%s (%s), which stands there already"), *VibeIds::Of(Building), *NameOf(Building->GetClass()));
    if (Solid.Class)
        return NameOf(Solid.Class) + TEXT(", which stands there already");
    return Solid.Actor && Solid.Actor->IsA<AFGVehicle>() ? TEXT("a vehicle") : TEXT("another player");
}

/** Reads the parts: names, recipes and numbers. Spots and Turns are for Place. */
void ReadParts(UWorld *World, const FJsonObject &Input, AFGRecipeManager &Recipes, const TArray<FNamed> &Buildings, FPlan &Plan, TArray<FVector> &Spots, TArray<int32> &Turns)
{
    const auto *Unlocks = AFGUnlockSubsystem::Get(World);
    const bool bChains = Unlocks && Unlocks->IsCircuitDaisyChainingUnlocked();
    const TArray<TSharedPtr<FJsonValue>> *List = nullptr;
    if (!Input.TryGetArrayField(TEXT("parts"), List))
        return;
    TSet<FString> Ids;
    for (int32 Index = 0; Index < List->Num(); ++Index)
    {
        const FJsonObject &Part = *(*List)[Index]->AsObject();
        FBody Body;
        Body.Id = Part.GetStringField(TEXT("id")).TrimStartAndEnd();
        const FString Label = Body.Id.IsEmpty() ? FString::Printf(TEXT("parts[%d]"), Index) : Body.Id;
        const auto Problem = [&Plan, &Label](const FString &What) { Plan.Problems.Add(Label + TEXT(": ") + What); };
        if (Body.Id.IsEmpty())
            Problem(TEXT("it needs an id"));
        else if (Ids.Contains(Body.Id))
            Problem(TEXT("there is another part with this id"));
        Ids.Add(Body.Id);
        FString Why;
        const FNamed *Found = Pick(Buildings, Part.GetStringField(TEXT("buildable")), TEXT("building"), Why);
        if (Found)
            Why = NotInPlans(Found->Building);
        if (!Found || !Why.IsEmpty())
        {
            Problem(Why);
            continue;
        }
        Body.Class = Found->Building;
        Body.BuiltWith = Found->Recipe;
        Body.Ports = PortsOf(Defaults(Body.Class), false);
        for (FPort &Port : Body.Ports)
            if (Port.Left < 0) // may be chained
                Port.Left = FMath::Max(-Port.Left, bChains ? 2 : 1);
        Part.TryGetNumberField(TEXT("up"), Body.Up);
        if (IsLift(Body.Class) != (Body.Up != 0))
        {
            Problem(Body.Up ? FString::Printf(TEXT("only a conveyor lift has \"up\", and this is a %s"), *Found->Shown) : FString(TEXT("a lift needs \"up\": how many levels it goes up, or down if negative")));
            continue;
        }
        if (Body.Up)
            Body.Ports = LiftPorts(Body.Class, Body.Up);
        FString Makes;
        if (Part.TryGetStringField(TEXT("recipe"), Makes) && !Makes.TrimStartAndEnd().IsEmpty())
        {
            if (!Body.Class->IsChildOf<AFGBuildableManufacturer>())
                Problem(FString::Printf(TEXT("a %s takes no recipe"), *Found->Shown));
            else
            {
                TArray<FRecipeClass> Can;
                Recipes.GetAvailableRecipesForProducer(TSubclassOf<UObject>(Body.Class.Get()), Can);
                TArray<FNamed> Known;
                for (const FRecipeClass &Each : Can)
                    if (Each)
                        Known.Add({Stem(Each->GetName()), UFGRecipe::GetRecipeName(Each).ToString(), Each, nullptr});
                const FNamed *Chosen = Pick(Known, Makes, *FString::Printf(TEXT("recipe for a %s called"), *Found->Shown), Why);
                if (Chosen)
                    Body.Makes = Chosen->Recipe;
                else
                    Problem(Why);
            }
        }
        else if (Body.Class->IsChildOf<AFGBuildableManufacturer>())
            Plan.Notes.Add(Label + TEXT(" has no recipe, so it will make nothing yet"));
        Part.TryGetNumberField(TEXT("level"), Body.Level);
        int32 Turn = 0;
        Part.TryGetNumberField(TEXT("turn"), Turn);
        Spots.Emplace(Part.GetNumberField(TEXT("x")), Part.GetNumberField(TEXT("y")), 0.);
        Turns.Add(Turn);
        Plan.Bodies.Add(MoveTemp(Body));
    }
}

/** Spells the halls out: floors, walls all round, a roof. The AI then has no need to count and place a hundred pieces. */
void ReadHalls(const FJsonObject &Input, const TArray<FNamed> &Buildings, FPlan &Plan, TArray<FVector> &Spots, TArray<int32> &Turns)
{
    const TArray<TSharedPtr<FJsonValue>> *List = nullptr;
    if (!Input.TryGetArrayField(TEXT("halls"), List))
        return;
    for (const TSharedPtr<FJsonValue> &Entry : *List)
    {
        const FJsonObject &Hall = *Entry->AsObject();
        const FString Id = Hall.GetStringField(TEXT("id")).TrimStartAndEnd();
        const auto Problem = [&Plan, &Id](const FString &What) { Plan.Problems.AddUnique(Id + TEXT(": ") + What); };
        const auto Number = [&Hall](const TCHAR *Name, int32 Else) {
            Hall.TryGetNumberField(Name, Else);
            return Else;
        };
        const double X = Hall.GetNumberField(TEXT("x")), Y = Hall.GetNumberField(TEXT("y"));
        const int32 Wide = Number(TEXT("wide"), 1), Long = Number(TEXT("long"), 1), Level = Number(TEXT("level"), 0), Storeys = Number(TEXT("storeys"), 1), Rows = Number(TEXT("storey_height"), 3);
        /** The building a field names, or null: "none", or a problem. */
        const auto Kind = [&](const FJsonObject &In, const TCHAR *Field, const TCHAR *Else, bool bWall) -> const FNamed * {
            FString Want, Why;
            if (!In.TryGetStringField(Field, Want) || Want.TrimStartAndEnd().IsEmpty())
                Want = Else;
            if (Want.TrimStartAndEnd().Equals(TEXT("none"), ESearchCase::IgnoreCase))
                return nullptr;
            const FNamed *Found = Pick(Buildings, Want, bWall ? TEXT("wall") : TEXT("floor"), Why);
            if (Found && (bWall ? !Found->Building->IsChildOf<AFGBuildableWall>() || GetDefault<AFGBuildableWall>(Found->Building)->mWidth != Tile * Metre || GetDefault<AFGBuildableWall>(Found->Building)->mHeight != Storey
                                : !IsFloor(Found->Building)))
            {
                Why = FString::Printf(TEXT("a %s is not %s"), *Found->Shown, bWall ? TEXT("a wall of 8 by 4 m") : TEXT("a flat foundation"));
                Found = nullptr;
            }
            if (!Found)
                Problem(Why);
            return Found;
        };
        const FNamed *Floor = Kind(Hall, TEXT("floor"), TEXT("Foundation_8x1_01"), false), *Wall = Kind(Hall, TEXT("wall"), TEXT("Wall_8x4_01"), true);
        bool bRoof = true;
        Hall.TryGetBoolField(TEXT("roof"), bRoof);
        if (Plan.Bodies.Num() + (Storeys + 1) * Wide * Long + Storeys * Rows * 2 * (Wide + Long) > MostBodies)
        {
            Problem(FString::Printf(TEXT("the plan would have over %d pieces; make it smaller"), MostBodies));
            continue;
        }
        const auto Add = [&](const FNamed &What, const FString &Name, double AtX, double AtY, int32 AtLevel, int32 Turn) {
            FBody &Body = Plan.Bodies.AddDefaulted_GetRef();
            Body.Id = Id + TEXT(" ") + Name;
            Body.Class = What.Building;
            Body.BuiltWith = What.Recipe;
            Body.Ports = PortsOf(Defaults(Body.Class), false);
            for (FPort &Port : Body.Ports)
                Port.Left = FMath::Abs(Port.Left);
            Body.Level = AtLevel;
            Body.bHall = true;
            Spots.Emplace(AtX, AtY, 0.);
            Turns.Add(Turn);
        };

        struct FHole
        {
            FVector2D At;
            int32 Level;
            bool bUsed = false;
        };
        TArray<FHole> Holes;
        if (const TArray<TSharedPtr<FJsonValue>> *All = nullptr; Hall.TryGetArrayField(TEXT("holes"), All))
            for (const TSharedPtr<FJsonValue> &Each : *All)
                Holes.Add({FVector2D(Each->AsObject()->GetNumberField(TEXT("x")), Each->AsObject()->GetNumberField(TEXT("y"))), int32(Each->AsObject()->GetNumberField(TEXT("level")))});
        for (int32 Story = 0; Floor && Story < Storeys + bRoof; ++Story)
            for (int32 I = 0; I < Wide; ++I)
                for (int32 J = 0; J < Long; ++J)
                {
                    const FVector2D At(X + I * Tile, Y + J * Tile);
                    const int32 Its = Level + Story * Rows;
                    FHole *Hole = Holes.FindByPredicate([&](const FHole &Each) { return Each.Level == Its && FMath::Abs(Each.At.X - At.X) <= Tile / 2. && FMath::Abs(Each.At.Y - At.Y) <= Tile / 2. && !Each.bUsed; });
                    if (Hole)
                        Hole->bUsed = true;
                    else
                        Add(*Floor, FString::Printf(TEXT("floor %d-%d on level %d"), I + 1, J + 1, Its), At.X, At.Y, Its, 0);
                }
        for (const FHole &Hole : Holes)
            if (!Hole.bUsed && Floor)
                Problem(FString::Printf(TEXT("there is no floor of it at x %.1f, y %.1f on level %d to leave out; its floors are on level %d and every %d up"), Hole.At.X, Hole.At.Y, Hole.Level, Level, Rows));

        static const TCHAR *const Sides[] = {TEXT("far"), TEXT("right"), TEXT("near"), TEXT("left")}; // by the turn that faces out there
        TMap<FIntVector, const FNamed *> Other; // side, piece, row
        if (const TArray<TSharedPtr<FJsonValue>> *All = nullptr; Hall.TryGetArrayField(TEXT("openings"), All))
            for (const TSharedPtr<FJsonValue> &Each : *All)
            {
                const FJsonObject &Opening = *Each->AsObject();
                int32 Side = 0, Piece = 1, Its = Level;
                while (Side < 3 && Opening.GetStringField(TEXT("side")) != Sides[Side])
                    ++Side;
                Opening.TryGetNumberField(TEXT("piece"), Piece);
                Opening.TryGetNumberField(TEXT("level"), Its);
                if (Piece > (Side % 2 ? Long : Wide) || Its < Level || Its >= Level + Storeys * Rows)
                    Problem(FString::Printf(TEXT("there is no wall piece %d on the %s side on level %d"), Piece, Sides[Side], Its));
                else
                    Other.Add(FIntVector(Side, Piece, Its), Kind(Opening, TEXT("buildable"), TEXT("Wall_Door_8x4_01"), true));
            }
        for (int32 Its = Level; Wall && Its < Level + Storeys * Rows; ++Its)
            for (int32 Side = 0; Side < 4; ++Side)
                for (int32 Piece = 1; Piece <= (Side % 2 ? Long : Wide); ++Piece)
                {
                    const FNamed *const *Found = Other.Find(FIntVector(Side, Piece, Its));
                    const FNamed *What = Found ? *Found : Wall;
                    if (!What)
                        continue; // left open
                    const double Along = (Piece - 1) * Tile, Half = Tile / 2.;
                    Add(*What, FString::Printf(TEXT("%s wall %d on level %d"), Sides[Side], Piece, Its), Side % 2 ? (Side == 1 ? X + Wide * Tile - Half : X - Half) : X + Along,
                        Side % 2 ? Y + Along : (Side ? Y - Half : Y + Long * Tile - Half), Its, Side);
                }
    }
}

/** How far two boxes are into each other, in the plan's own directions, so that the AI moves a part far enough at once. */
FString Depth(const FPlan &Plan, FSolid A, FSolid B)
{
    for (FSolid *Each : {&A, &B})
    {
        Each->Middle = Plan.Site.InverseTransformPositionNoScale(Each->Middle);
        Each->Turn = Plan.Site.GetRotation().Inverse() * Each->Turn;
    }
    const FBox One = A.Bounds(), Other = B.Bounds();
    const auto Along = [&](int32 Axis) { return FMath::CeilToDouble(FMath::Min(One.Max[Axis] - Other.Min[Axis], Other.Max[Axis] - One.Min[Axis]) / 10.) / 10.; };
    return FString::Printf(TEXT(" (to clear it, move one %.1f m along x or %.1f m along y)"), Along(0), Along(1));
}

/** Room, reach and ground for every part. */
void CheckParts(UWorld *World, const AFGCharacterPlayer &Character, const TArray<FSolid> &Theirs, const TArray<FSolid> &Ours, FPlan &Plan)
{
    auto *Blueprints = AFGBlueprintSubsystem::Get(World);
    const bool bOwnFloor = Plan.Bodies.ContainsByPredicate([](const FBody &Body) { return !Body.Real && !Body.Level && IsFloor(Body.Class); });
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
    {
        const FBody &Body = Plan.Bodies[Index];
        const FVector At = Body.At.GetLocation();
        if (Plan.bBlueprint)
        {
            if (Blueprints && Blueprints->mBlacklistedDesignerBuildables.ContainsByPredicate([&Body](const FBuildClass &Each) { return Each && Body.Class->IsChildOf(Each); }))
                Plan.Problems.Add(Body.Who() + TEXT(": the game doesn't allow one in a blueprint"));
        }
        else if (const double Far = FVector::Dist(At, Character.GetActorLocation()); Far > Reach)
        {
            Plan.Problems.Add(FString::Printf(TEXT("%s is %.0f m from the player, and the most is %.0f"), *Body.Who(), Far / Metre, Reach / Metre));
            continue;
        }
        else if (Blueprints && Blueprints->IsLocationInsideABlueprintDesigner(At))
            Plan.Problems.Add(Body.Who() + TEXT(" is inside a Blueprint Designer"));
        // A blueprint without foundations of its own is for a floor that the player finds for it.
        if (Body.Class->IsChildOf<AFGBuildableFoundation>() || (Plan.bBlueprint && !Body.Level && !bOwnFloor))
            continue;
        const double Floor = Plan.Site.GetLocation().Z + Body.Level * Storey;
        bool bHangs = false, bBuried = false;
        const TArray<FVector> Feet = FeetOf(Body);
        for (int32 Foot = 0; Foot < Feet.Num(); ++Foot)
        {
            const FVector Point(Feet[Foot].X, Feet[Foot].Y, Floor);
            bool bPlanned = false;
            for (int32 Other = 0; Other < Plan.Parts && !bPlanned; ++Other)
                if (const FBody &Piece = Plan.Bodies[Other]; IsFloor(Piece.Class) && Piece.Level == Body.Level)
                {
                    const auto *Shape = GetDefault<AFGBuildableFoundation>(Piece.Class);
                    const FVector Local = Piece.At.InverseTransformPositionNoScale(Point);
                    bPlanned = FMath::Abs(Local.X) <= Shape->mWidth / 2. + 1. && FMath::Abs(Local.Y) <= Shape->mDepth / 2. + 1.;
                }
                else if (Body.Class->IsChildOf<AFGBuildableWall>() && Piece.Class->IsChildOf<AFGBuildableWall>()) // on the wall below
                    bPlanned = Piece.At.GetLocation().Equals(At - FVector(0., 0., Storey), 5.);
            if (bPlanned)
                continue;
            // The middle has to stand on something; a corner may hang a little over a slope.
            const TOptional<double> Ground = Plan.bBlueprint ? TOptional<double>() : GroundAt(*World, Point, 300., Foot ? 150. : 50.);
            bHangs |= !Ground;
            bBuried |= Ground && *Ground > Floor + 60.;
        }
        if (bBuried)
            Plan.Problems.Add(Body.Who() + TEXT(": the ground or something else is more than half a metre higher there than the floor it stands on"));
        else if (bHangs)
            Plan.Problems.Add(Body.Who() + TEXT(": there is no floor under all of it; put foundations there on the same level"));
    }
    for (int32 Index = 0; Index < Ours.Num(); ++Index)
    {
        const FString Who = Plan.Bodies[Ours[Index].Body].Who();
        for (int32 Other = Index + 1; Other < Ours.Num(); ++Other)
            if (Ours[Other].Body != Ours[Index].Body && Overlap(Ours[Index], Ours[Other]))
                Plan.Problems.AddUnique(FString::Printf(TEXT("%s overlaps %s"), *Who, *Plan.Bodies[Ours[Other].Body].Who()) + Depth(Plan, Ours[Index], Ours[Other]));
        for (const FSolid &Solid : Theirs)
            if (Overlap(Ours[Index], Solid))
                Plan.Problems.AddUnique(FString::Printf(TEXT("%s overlaps %s"), *Who, *WhoIs(Plan, Solid, &Character)) + Depth(Plan, Ours[Index], Solid));
    }
}

/** The body a link names: a part, or a building in the world by its id. INDEX_NONE with the reason. */
int32 BodyFor(UWorld *World, const AFGCharacterPlayer &Character, const FString &Id, const TSet<FString> &Broken, FPlan &Plan, FString &Why)
{
    const int32 Known = Plan.Bodies.IndexOfByPredicate([&Id](const FBody &Body) { return Body.Id == Id; });
    if (Known != INDEX_NONE)
        return Known;
    if (Broken.Contains(Id))
        return INDEX_NONE; // its own problem is in the list already
    if (Plan.bBlueprint)
    {
        Why = FString::Printf(TEXT("there is no part \"%s\", and a blueprint can't be linked to a building that stands already"), *Id);
        return INDEX_NONE;
    }
    AFGBuildable *Real = VibeIds::Find(World, Id);
    if (!Real)
        Why = FString::Printf(TEXT("there is no part or building \"%s\""), *Id);
    else if (Real->IsBuildableInsideBlueprintDesigner())
        Why = Id + TEXT(" is inside a Blueprint Designer");
    else if (FVector::Dist(Real->GetActorLocation(), Character.GetActorLocation()) > Reach)
        Why = FString::Printf(TEXT("%s is more than %.0f m from the player"), *Id, Reach / Metre);
    else
    {
        FBody &Body = Plan.Bodies.AddDefaulted_GetRef();
        Body.Id = Id;
        Body.Class = Real->GetClass();
        Body.At = FTransform(Real->GetActorQuat(), Real->GetActorLocation());
        Body.Ports = PortsOf(*Real, true);
        Body.Real = Real;
        return Plan.Bodies.Num() - 1;
    }
    return INDEX_NONE;
}

/** Chooses the two ports of a link, the free pair with the shortest way unless the plan names them, and lays it. Empty, or why not. */
FString Choose(FPlan &Plan, FLink &Link)
{
    static const TCHAR *const Kinds[] = {TEXT("belt"), TEXT("pipe"), TEXT("power")};
    // A named port that isn't there, or is the wrong way round, needs its own answer.
    for (const bool bFrom : {true, false})
    {
        const FBody &Body = Plan.Bodies[bFrom ? Link.From : Link.To];
        const FString &Want = bFrom ? Link.WantFrom : Link.WantTo;
        TArray<FString> Names;
        bool bAny = false, bFits = false, bFree = false;
        for (const FPort &Port : Body.Ports)
            if (Port.Kind == Link.Kind)
            {
                Names.Add(Port.Name);
                if (!Want.IsEmpty() && !Port.Name.Equals(Want, ESearchCase::IgnoreCase))
                    continue;
                const bool bWay = Link.Kind == EKind::Power || Port.Way != (bFrom ? -1 : 1);
                bAny = true;
                bFits |= bWay;
                bFree |= bWay && Port.Left > 0;
            }
        const FString All = Names.Num() ? TEXT("; it has ") + FString::Join(Names, TEXT(", ")) : FString();
        const FString Which = Want.IsEmpty() ? FString::Printf(TEXT("%s port"), Kinds[int32(Link.Kind)]) : FString::Printf(TEXT("%s port \"%s\""), Kinds[int32(Link.Kind)], *Want);
        if (!bAny)
            return FString::Printf(TEXT("%s has no %s%s"), *Body.Who(), *Which, *All);
        if (!bFits)
            return FString::Printf(TEXT("%s: a link goes from an output to an input, and there is no %s that %s%s"), *Body.Who(), *Which, bFrom ? TEXT("gives out") : TEXT("takes in"), *All);
        if (!bFree)
            return FString::Printf(TEXT("%s has no free %s; every fitting one is taken%s"), *Body.Who(), *Which, *All);
    }
    double Best = MAX_dbl, Nearest = MAX_dbl;
    FString Why;
    for (int32 A = 0; A < Plan.Bodies[Link.From].Ports.Num(); ++A)
        for (int32 B = 0; B < Plan.Bodies[Link.To].Ports.Num(); ++B)
        {
            const FPort &Out = Plan.Bodies[Link.From].Ports[A], &In = Plan.Bodies[Link.To].Ports[B];
            if (Out.Kind != Link.Kind || In.Kind != Link.Kind || Out.Left < 1 || In.Left < 1 || (Link.Kind != EKind::Power && (Out.Way < 0 || In.Way > 0)) ||
                (!Link.WantFrom.IsEmpty() && !Out.Name.Equals(Link.WantFrom, ESearchCase::IgnoreCase)) || (!Link.WantTo.IsEmpty() && !In.Name.Equals(Link.WantTo, ESearchCase::IgnoreCase)))
                continue;
            const FTransform Start = PortAt(Plan, Link.From, A), End = PortAt(Plan, Link.To, B);
            FRoute Route;
            if (Link.Kind == EKind::Power)
            {
                Route.Length = FVector::Dist(Start.GetLocation(), End.GetLocation());
                if (const double Most = GetDefault<AFGBuildableWire>(Link.Class)->mMaxLength; Route.Length > Most)
                    Route.Why = FString::Printf(TEXT("it would be %.0f m long, and the most is %.0f"), Route.Length / Metre, Most / Metre);
            }
            else
                Route = Lay(Start.GetLocation(), Start.GetUnitAxis(EAxis::X), End.GetLocation(), End.GetUnitAxis(EAxis::X));
            if (Route.Why.IsEmpty() && Route.Length < Best)
            {
                Best = Route.Length;
                Link.FromPort = A;
                Link.ToPort = B;
                Link.Route = MoveTemp(Route);
            }
            else if (const double Far = FVector::Dist(Start.GetLocation(), End.GetLocation()); !Route.Why.IsEmpty() && Far < Nearest)
            {
                Nearest = Far;
                Why = FString::Printf(TEXT("%s to %s: %s"), *Out.Name, *In.Name, *Route.Why);
            }
        }
    if (Link.FromPort == INDEX_NONE)
        return Why;
    --Plan.Bodies[Link.From].Ports[Link.FromPort].Left;
    --Plan.Bodies[Link.To].Ports[Link.ToPort].Left;
    return FString();
}

UFGPowerConnectionComponent *PowerPort(const FBody &Body, const FPort &Port);

void ReadLinks(UWorld *World, const AFGCharacterPlayer &Character, const FJsonObject &Input, const TArray<FNamed> &Buildings, FPlan &Plan)
{
    const TArray<TSharedPtr<FJsonValue>> *List = nullptr;
    if (!Input.TryGetArrayField(TEXT("links"), List))
        return;
    TSet<FString> Broken;
    if (const TArray<TSharedPtr<FJsonValue>> *Parts = nullptr; Input.TryGetArrayField(TEXT("parts"), Parts))
        for (const TSharedPtr<FJsonValue> &Part : *Parts)
            Broken.Add(Part->AsObject()->GetStringField(TEXT("id")).TrimStartAndEnd()); // those that are fine are found first
    TArray<FLink> Read;
    for (const TSharedPtr<FJsonValue> &Entry : *List)
    {
        const FJsonObject &Raw = *Entry->AsObject();
        const FString Type = Raw.GetStringField(TEXT("type")), From = Raw.GetStringField(TEXT("from")).TrimStartAndEnd(), To = Raw.GetStringField(TEXT("to")).TrimStartAndEnd();
        FLink Link;
        Link.Name = FString::Printf(TEXT("%s from %s to %s"), *Type, *From, *To);
        const auto Problem = [&Plan, &Link](const FString &What) {
            if (!What.IsEmpty())
                Plan.Problems.Add(Link.Name + TEXT(": ") + What);
        };
        Link.Kind = Type == TEXT("belt") ? EKind::Belt : Type == TEXT("pipe") ? EKind::Pipe : EKind::Power;
        Raw.TryGetStringField(TEXT("from_port"), Link.WantFrom);
        Raw.TryGetStringField(TEXT("to_port"), Link.WantTo);
        Link.WantFrom.TrimStartAndEndInline();
        Link.WantTo.TrimStartAndEndInline();
        FString Want, Why;
        if (!Raw.TryGetStringField(TEXT("buildable"), Want) || Want.TrimStartAndEnd().IsEmpty())
            Want = Link.Kind == EKind::Belt ? TEXT("ConveyorBeltMk1") : Link.Kind == EKind::Pipe ? TEXT("Pipeline") : TEXT("PowerLine");
        const FNamed *Found = Pick(Buildings, Want, *Type, Why);
        const UClass *Needed = Link.Kind == EKind::Belt ? AFGBuildableConveyorBelt::StaticClass() : Link.Kind == EKind::Pipe ? AFGBuildablePipeline::StaticClass() : AFGBuildableWire::StaticClass();
        if (Found && !Found->Building->IsChildOf(Needed))
            Why = FString::Printf(TEXT("a %s is not a %s"), *Found->Shown, *Type);
        Problem(Why);
        const bool bClass = Found && Why.IsEmpty();
        if (bClass)
        {
            Link.Class = Found->Building;
            Link.BuiltWith = Found->Recipe;
        }
        Why.Reset();
        Link.From = BodyFor(World, Character, From, Broken, Plan, Why);
        Problem(Why);
        Why.Reset();
        Link.To = BodyFor(World, Character, To, Broken, Plan, Why);
        Problem(Why);
        if (Link.From != INDEX_NONE && Link.From == Link.To)
            Problem(TEXT("it goes back to where it starts"));
        else if (bClass && Link.From != INDEX_NONE && Link.To != INDEX_NONE)
            Read.Add(MoveTemp(Link));
    }
    // Those that name both ports first, so that no other takes them.
    Algo::StableSortBy(Read, [](const FLink &Link) { return int32(Link.WantFrom.IsEmpty()) + int32(Link.WantTo.IsEmpty()); });
    for (FLink &Link : Read)
    {
        const FString Why = Choose(Plan, Link);
        if (!Why.IsEmpty())
        {
            Plan.Problems.Add(Link.Name + TEXT(": ") + Why);
            continue;
        }
        if (Link.Kind == EKind::Power)
        {
            const auto Same = [&Link](const FLink &Other) {
                return Other.Kind == EKind::Power && ((Other.From == Link.From && Other.To == Link.To) || (Other.From == Link.To && Other.To == Link.From));
            };
            const FBody &A = Plan.Bodies[Link.From], &B = Plan.Bodies[Link.To];
            TArray<UFGCircuitConnectionComponent *> Joined;
            if (A.Real && B.Real)
                if (const auto *Port = PowerPort(A, A.Ports[Link.FromPort]))
                    Port->GetConnections(Joined);
            if (Plan.Links.ContainsByPredicate(Same) || (Joined.Num() && Joined.Contains(PowerPort(B, B.Ports[Link.ToPort]))))
            {
                Plan.Problems.Add(Link.Name + TEXT(": those two have a power line between them already"));
                continue;
            }
        }
        Plan.Links.Add(MoveTemp(Link));
    }
}

/** Belts and pipes against buildings and each other. */
void CheckLinks(const AFGCharacterPlayer &Character, const TArray<FSolid> &Theirs, const TArray<FSolid> &Ours, FPlan &Plan)
{
    TArray<FBox> Bounds;
    for (const FLink &Link : Plan.Links)
        Bounds.Add(Link.Route.Steps.Num() ? FBox(Link.Route.Steps).ExpandBy(100.) : FBox(ForceInit)); // a power line has no steps
    for (int32 Index = 0; Index < Plan.Links.Num(); ++Index)
    {
        const FLink &Link = Plan.Links[Index];
        const FRoute &Route = Link.Route;
        for (const TArray<FSolid> *Solids : {&Ours, &Theirs})
            for (const FSolid &Solid : *Solids)
            {
                if (!Route.Steps.Num() || Solid.bHole || !Solid.Bounds().Intersect(Bounds[Index]))
                    continue;
                const auto Owns = [&Plan, &Solid](int32 Body) { return Solid.Body == Body || (Solid.Actor && Solid.Actor == Plan.Bodies[Body].Real); };
                const double Skip = Owns(Link.From) ? OwnRoom : 100., Stop = Route.Along.Last() - (Owns(Link.To) ? OwnRoom : 100.);
                // Most of half a belt to each side. Up and down a soft one counts in full: a pole is as tall as it is.
                const FVector Room = Solid.Half * FVector(1., 1., Solid.bHard || Solid.bWall ? 1. : 2.) + FVector(40., 40., 0.);
                for (int32 Step = 0; Step < Route.Steps.Num(); ++Step)
                    if (Route.Along[Step] > Skip && Route.Along[Step] < Stop)
                        if (const FVector Local = Solid.Turn.UnrotateVector(Route.Steps[Step] - Solid.Middle).GetAbs(); Local.X < Room.X && Local.Y < Room.Y && Local.Z < Room.Z)
                        {
                            Plan.Problems.AddUnique(FString::Printf(TEXT("%s runs through %s"), *Link.Name, *WhoIs(Plan, Solid, &Character)));
                            break;
                        }
            }
        for (int32 Other = Index + 1; Other < Plan.Links.Num(); ++Other)
        {
            if (!Route.Steps.Num() || !Plan.Links[Other].Route.Steps.Num() || !Bounds[Index].Intersect(Bounds[Other]))
                continue;
            const bool bCross = Route.Steps.ContainsByPredicate([&](const FVector &Mine) {
                return Plan.Links[Other].Route.Steps.ContainsByPredicate(
                    [&Mine](const FVector &Its) { return FMath::Abs(Mine.Z - Its.Z) < 60. && FVector::DistSquared2D(Mine, Its) < FMath::Square(90.); });
            });
            if (bCross)
                Plan.Problems.Add(FString::Printf(TEXT("%s runs into %s; name other ports or move a part"), *Link.Name, *Plan.Links[Other].Name));
        }
    }
}

/** What one more of a link costs, in times its recipe: what the game charges by length, and gives back. */
int32 UnitsOf(const FLink &Link)
{
    if (Link.Kind == EKind::Power)
        return AFGBuildable::GetCostMultiplierForLength(Link.Route.Length, GetDefault<AFGBuildableWire>(Link.Class)->mLengthPerCost);
    if (Link.Kind == EKind::Belt)
        return AFGBuildable::GetCostMultiplierForLength(Link.Route.Length, GetDefault<AFGBuildableConveyorBelt>(Link.Class)->GetMeshLength());
    return AFGBuildable::GetCostMultiplierForLength(Link.Route.Length, GetDefault<AFGBuildablePipeline>(Link.Class)->GetMeshLength() * AFGBuildablePipeBase::PIPE_COST_LENGTH_MULTIPLIER);
}

/** The same for a part: a lift is paid for by its height. */
int32 UnitsOf(const FBody &Body)
{
    return Body.Up ? AFGBuildable::GetCostMultiplierForLength(FMath::Abs(Body.Up) * Storey, GetDefault<AFGBuildableConveyorLift>(Body.Class)->mMeshHeight) : 1;
}

/** Power circuits of the world that the plan's lines would make one, also by way of new poles: an overload in one then trips the fuse of all. */
void NoteCircuits(FPlan &Plan)
{
    TArray<TSet<int32>> Groups; // what hangs together: a circuit's id, or -1 and down for a body that is on none yet
    for (const FLink &Link : Plan.Links)
    {
        if (Link.Kind != EKind::Power)
            continue;
        TSet<int32> Group;
        for (const auto &[Body, Port] : {TPair<int32, int32>(Link.From, Link.FromPort), TPair<int32, int32>(Link.To, Link.ToPort)})
        {
            const auto *Real = PowerPort(Plan.Bodies[Body], Plan.Bodies[Body].Ports[Port]);
            Group.Add(Real && Real->GetCircuitID() >= 0 ? Real->GetCircuitID() : -1 - Body);
        }
        for (int32 Index = Groups.Num() - 1; Index >= 0; --Index)
            if (Groups[Index].Intersect(Group).Num())
            {
                Group.Append(Groups[Index]);
                Groups.RemoveAt(Index);
            }
        Groups.Add(MoveTemp(Group));
    }
    for (const TSet<int32> &Group : Groups)
    {
        int32 Circuits = 0;
        for (const int32 Each : Group)
            Circuits += Each >= 0;
        if (Circuits > 1)
            Plan.Notes.Insert(FString::Printf(TEXT("This joins %d separate power circuits into one: from then on an overload trips the fuse for all of them"), Circuits), 0);
    }
}

/** Finds a blueprint's middle and size. The foundations decide the middle, as in the game's designer, so that it snaps to others like them. */
void Measure(FPlan &Plan, const TArray<FSolid> &Ours, const FBox &Area)
{
    FBox Floors(ForceInit);
    double Bottom = Plan.Site.GetLocation().Z;
    for (const FSolid &Solid : Ours)
        if (const FBody &Body = Plan.Bodies[Solid.Body]; IsFloor(Body.Class))
        {
            Floors += Solid.Bounds();
            if (!Body.Level)
                Bottom = FMath::Min(Bottom, Plan.Site.GetLocation().Z - GetDefault<AFGBuildableFoundation>(Body.Class)->mHeight);
        }
    Plan.Origin = Floors.IsValid ? Floors.GetCenter() : Area.GetCenter();
    Plan.Origin = FVector(FMath::GridSnap(Plan.Origin.X, Metre), FMath::GridSnap(Plan.Origin.Y, Metre), Bottom);
    const FVector Half = (Area.Max - Plan.Origin).ComponentMax(Plan.Origin - Area.Min);
    const auto Tiles = [](double Size) { return FMath::Max(LeastTiles, FMath::CeilToInt32((Size - 10.) / AFGBuildableBlueprintDesigner::TILE_SIZE)); };
    Plan.Tiles = FIntVector(Tiles(Half.X * 2.), Tiles(Half.Y * 2.), Tiles(Area.Max.Z - Bottom));
    if (Plan.Tiles.GetMax() > MostTiles)
        Plan.Problems.Add(FString::Printf(TEXT("it is %.0f m wide, %.0f m long and %.0f m high around its middle, and a blueprint can be %d m each way: make it smaller, or two blueprints"), Half.X * 2. / Metre,
                                          Half.Y * 2. / Metre, (Area.Max.Z - Bottom) / Metre, MostTiles * AFGBuildableBlueprintDesigner::TILE_SIZE / 100));
}

/** Lays the whole plan out and checks all of it. Changes nothing. Keep: the site it was shown at, or null to choose one. */
FPlan MakePlan(const FVibeCaller &Caller, const FJsonObject &Input, const FTransform *Keep, bool bBlueprint = false)
{
    FPlan Plan;
    Plan.bBlueprint = bBlueprint;
    Plan.Name = Input.GetStringField(TEXT("name")).ConvertTabsToSpaces(1).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" ")).TrimStartAndEnd();
    UWorld *World = Caller.World.Get();
    AFGPlayerController *Player = Caller.Player.Get();
    AFGCharacterPlayer *Character = Caller.Character();
    AFGRecipeManager *Recipes = World ? AFGRecipeManager::Get(World) : nullptr;
    if (!Player || !Character || !Character->GetInventory() || !Recipes || !AFGBuildableSubsystem::Get(World))
    {
        Plan.Problems.Add(TEXT("the player is not in the world right now"));
        return Plan;
    }
    const TArray<FNamed> Buildings = UnlockedBuildings(*Recipes);
    TArray<FVector> Spots;
    TArray<int32> Turns;
    ReadParts(World, Input, *Recipes, Buildings, Plan, Spots, Turns);
    ReadHalls(Input, Buildings, Plan, Spots, Turns);
    Plan.Parts = Plan.Bodies.Num();
    if (const TArray<TSharedPtr<FJsonValue>> *All = nullptr; Plan.Parts > MostBodies || (Input.TryGetArrayField(TEXT("links"), All) && All->Num() > MostLinks))
    {
        Plan.Problems = {FString::Printf(TEXT("it is too big: at most %d pieces and %d links"), MostBodies, MostLinks)};
        return Plan;
    }
    if (bBlueprint)
    {
        if (const auto *Unlocks = AFGUnlockSubsystem::Get(World); !Unlocks || !Unlocks->GetIsBlueprintsUnlocked())
            Plan.Problems.Add(TEXT("the player has not unlocked blueprints yet; the build tool works without them"));
        Plan.Site = FTransform((Character->GetActorLocation() + FVector(0., 0., Aloft)).GridSnap(Metre));
    }
    else if (Keep)
        Plan.Site = *Keep;
    else
        ChooseSite(World, *Player, *Character, Plan, Spots, Turns);
    Place(Plan, Spots, Turns);
    const FVector Off = Plan.Site.GetLocation() - Character->GetActorLocation();
    Plan.Place = FString::Printf(TEXT("%.0f m from you"), Off.Size2D() / Metre);
    ReadLinks(World, *Character, Input, Buildings, Plan);
    if (!Plan.Bodies.Num() && !Plan.Problems.Num())
        Plan.Problems.Add(TEXT("the plan is empty"));

    TArray<FSolid> Ours;
    FBox Area(ForceInit);
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
    {
        FSolid Like;
        Like.Body = Index;
        SolidsOf(Plan.Bodies[Index], Like, Ours);
        Area += Plan.Bodies[Index].At.GetLocation();
    }
    for (const FSolid &Solid : Ours)
        Area += Solid.Bounds();
    for (const FLink &Link : Plan.Links)
        Area += Link.Route.Steps.Num() ? FBox(Link.Route.Steps) : FBox(ForceInit);
    if (Area.IsValid)
    {
        const TArray<FSolid> Theirs = bBlueprint ? TArray<FSolid>() : SolidsIn(World, Area.ExpandBy(100.));
        if (bBlueprint)
            Measure(Plan, Ours, Area);
        CheckParts(World, *Character, Theirs, Ours, Plan);
        CheckLinks(*Character, Theirs, Ours, Plan);
    }

    for (int32 Index = 0; Index < Plan.Parts; ++Index)
    {
        const FBody &Body = Plan.Bodies[Index];
        for (const FItemAmount &Each : UFGRecipe::GetIngredients(World, Body.BuiltWith))
            Plan.Cost.FindOrAdd(Each.ItemClass) += Each.Amount * UnitsOf(Body);
        const bool bPower = Body.Ports.ContainsByPredicate([](const FPort &Port) { return Port.Kind == EKind::Power; });
        if (bPower && !Plan.Links.ContainsByPredicate([Index](const FLink &Link) { return Link.Kind == EKind::Power && (Link.From == Index || Link.To == Index); }))
            Plan.Notes.Add(Body.Id + TEXT(" has no power line"));
    }
    for (const FLink &Link : Plan.Links)
        for (const FItemAmount &Each : UFGRecipe::GetIngredients(World, Link.BuiltWith))
            Plan.Cost.FindOrAdd(Each.ItemClass) += Each.Amount * UnitsOf(Link);
    NoteCircuits(Plan);
    Plan.bFree = Character->GetInventory()->GetNoBuildCost();
    if (!Plan.bFree)
    {
        const FPockets Pockets(*Character);
        for (const auto &[Item, Amount] : Plan.Cost)
            if (const int64 Has = Item ? Pockets.Count(Item) : Amount; Has < Amount)
                (bBlueprint ? Plan.Notes : Plan.Problems).Add(FString::Printf(TEXT("not enough %s: it takes %d, and the player has %lld with the Dimensional Depot"), *NameOf(Item), Amount, Has));
    }
    return Plan;
}

FString CostOf(const FPlan &Plan)
{
    if (Plan.bFree)
        return TEXT("Building is free in this game.");
    TArray<FString> Out;
    for (const auto &[Item, Amount] : Plan.Cost)
        if (Item)
            Out.Add(FString::Printf(TEXT("%d %s"), Amount, *NameOf(Item)));
    return Out.Num() ? FString::Printf(TEXT("Takes %s."), *FString::Join(Out, TEXT(", "))) : FString(TEXT("Costs nothing."));
}

/** "2 x Smelter, 3 x Conveyor Belt Mk.1 (21 m)" */
FString ContentsOf(const FPlan &Plan)
{
    TMap<FString, TPair<int32, double>> Count;
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
        ++Count.FindOrAdd(NameOf(Plan.Bodies[Index].Class.Get())).Key;
    for (const FLink &Link : Plan.Links)
    {
        auto &Entry = Count.FindOrAdd(NameOf(Link.Class.Get()));
        ++Entry.Key;
        Entry.Value += Link.Route.Length;
    }
    TArray<FString> Out;
    for (const auto &[Name, Entry] : Count)
        Out.Add(FString::Printf(TEXT("%d x %s"), Entry.Key, *Name) + (Entry.Value > 0. ? FString::Printf(TEXT(" (%.0f m)"), Entry.Value / Metre) : FString()));
    return FString::Join(Out, TEXT(", "));
}

/** What the counts don't say: what the machines will make, and which buildings that stand already get a new belt, pipe or line. */
TArray<FString> DetailsOf(const FPlan &Plan)
{
    TMap<FString, int32> Makers;
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
        if (const FBody &Body = Plan.Bodies[Index]; Body.Makes)
            ++Makers.FindOrAdd(FString::Printf(TEXT("%s set to make \"%s\""), *NameOf(Body.Class.Get()), *UFGRecipe::GetRecipeName(Body.Makes).ToString()));
    TArray<FString> Out;
    for (const auto &[What, Count] : Makers)
        Out.Add(FString::Printf(TEXT("%d x %s"), Count, *What));
    const auto End = [](const FBody &Body) { return Body.Real ? FString::Printf(TEXT("%s %s, which stands there already"), *NameOf(Body.Class.Get()), *Body.Id) : TEXT("the new ") + Body.Who(); };
    for (const FLink &Link : Plan.Links)
        if (const FBody &From = Plan.Bodies[Link.From], &To = Plan.Bodies[Link.To]; From.Real || To.Real)
            Out.Add(FString::Printf(TEXT("%s from %s, to %s"), *NameOf(Link.Class.Get()), *End(From), *End(To)));
    return Out;
}

FVibeToolResult Faults(const FPlan &Plan)
{
    FVibeToolResult Out = FVibeToolResult::List(FString::Printf(TEXT("Nothing was made. %d problem(s) with \"%s\":"), Plan.Problems.Num(), *Plan.Name), Plan.Problems);
    Out.Text += TEXT("\nCall again with revise true and only the parts, halls and links that change; the rest is kept.");
    Out.bError = true;
    return Out;
}

// --- Building it -----------------------------------------------------------------------------------------------------------------

/** What stands so far, to take away again if the rest fails. */
struct FMade
{
    TArray<AFGBuildable *> Actors;
    TArray<TPair<FBuildClass, int32>> Pieces; // foundations and such: no actor, an entry in the lightweight subsystem
    int32 Count = 0;
    AFGBuildableBlueprintDesigner *Designer = nullptr; // for a blueprint's parts: the game then keeps them out of the factory
};

/** Null if it could not be built, or has no actor any more: then bOk tells which. Before runs before it begins play. */
AFGBuildable *Put(AFGCharacterPlayer &By, FBuildClass Class, FRecipeClass Recipe, const FTransform &At, FMade &Made, bool &bOk, TFunctionRef<void(AFGBuildable *)> Before)
{
    bOk = false;
#if FACTORYVIBECODER_SELFTEST
    if (Made.Count++ == FailAt)
        return nullptr;
#endif
    UWorld *World = By.GetWorld();
    AFGBuildable *Out = AFGBuildableSubsystem::Get(World)->BeginSpawnBuildable(Class, At);
    if (!Out)
        return nullptr;
    // What it gives back when dismantled goes by this recipe.
    Out->SetBuiltWithRecipe(Recipe);
    Out->SetBuildEffectInstigator(&By);
    if (Made.Designer)
        Out->SetInsideBlueprintDesigner(Made.Designer); // before it begins play, or the game stops
    Before(Out);
    Out->FinishSpawning(At);
    if (IsValid(Out) && !Out->IsActorBeingDestroyed())
    {
        Made.Actors.Add(Out);
        bOk = true;
        return Out;
    }
    // A foundation hands itself over to the lightweight subsystem as it begins play, and its actor goes. The newest is near the end.
    if (const auto *Light = AFGLightweightBuildableSubsystem::Get(World))
        if (const TArray<FRuntimeBuildableInstanceData> *Pieces = Light->GetAllLightweightBuildableInstances().Find(Class))
            for (int32 Index = Pieces->Num() - 1; Index >= 0 && !bOk; --Index)
                if (Stands((*Pieces)[Index]) && (*Pieces)[Index].Transform.GetLocation().Equals(At.GetLocation(), 1.))
                {
                    Made.Pieces.Emplace(Class, Index);
                    bOk = true;
                }
    return nullptr;
}

void TakeAway(UWorld *World, FMade &Made)
{
    // Links last built go first; each lets go of its ports and circuits as it ends.
    for (int32 Index = Made.Actors.Num() - 1; Index >= 0; --Index)
        if (AFGBuildable *Each = Made.Actors[Index]; IsValid(Each))
        {
            // A longer pipe put up a gauge of its own, which only a dismantle by hand would take along.
            if (const auto *Pipe = Cast<AFGBuildablePipeline>(Each); Pipe && Pipe->GetFlowIndicator())
                Pipe->GetFlowIndicator()->Destroy();
            Each->Destroy();
        }
    if (auto *Light = AFGLightweightBuildableSubsystem::Get(World))
        for (int32 Index = Made.Pieces.Num() - 1; Index >= 0; --Index)
            Light->RemoveByInstanceIndex(Made.Pieces[Index].Key, Made.Pieces[Index].Value);
    Made = FMade();
}

template <class T> T *LivePort(const FBody &Body, const FPort &Port)
{
    TInlineComponentArray<T *> All(Body.Real);
    for (T *Each : All)
        if (Each->GetName() == Port.Component)
            return Each;
    return nullptr;
}
UFGPowerConnectionComponent *PowerPort(const FBody &Body, const FPort &Port) { return Body.Real ? LivePort<UFGPowerConnectionComponent>(Body, Port) : nullptr; }

/** Two ports that are to be joined are in the same place, and one faces the other. */
bool Meet(const USceneComponent *A, const USceneComponent *B)
{
    return A && B && FVector::Dist(A->GetComponentLocation(), B->GetComponentLocation()) < 5. && (A->GetForwardVector() | B->GetForwardVector()) < -.9;
}

/** Builds a link between two buildings that stand. */
bool Join(AFGCharacterPlayer &By, const FPlan &Plan, const FLink &Link, FMade &Made)
{
    const FBody &FromBody = Plan.Bodies[Link.From], &ToBody = Plan.Bodies[Link.To];
    const FPort &FromPort = FromBody.Ports[Link.FromPort], &ToPort = ToBody.Ports[Link.ToPort];
    if (!IsValid(FromBody.Real) || !IsValid(ToBody.Real))
        return false;
    const FTransform At(PortAt(Plan, Link.From, Link.FromPort).GetLocation());
    bool bOk = false;
    if (Link.Kind == EKind::Power)
    {
        auto *From = PowerPort(FromBody, FromPort), *To = PowerPort(ToBody, ToPort);
        if (!From || !To || From->GetNumFreeConnections() < 1 || To->GetNumFreeConnections() < 1)
            return false;
        auto *Wire = Cast<AFGBuildableWire>(Put(By, Link.Class, Link.BuiltWith, At, Made, bOk, [](AFGBuildable *) {}));
        if (!Wire || !Wire->Connect(From, To))
            return false;
        for (AFGBuildable *End : {FromBody.Real, ToBody.Real})
            if (auto *Pole = Cast<AFGBuildablePowerPole>(End))
                Pole->MarkConnectionsDirty(); // as the game's own hologram does
        return true;
    }
    if (Link.Kind == EKind::Belt)
    {
        auto *From = LivePort<UFGFactoryConnectionComponent>(FromBody, FromPort), *To = LivePort<UFGFactoryConnectionComponent>(ToBody, ToPort);
        if (!From || !To || From->IsConnected() || To->IsConnected())
            return false;
        auto *Belt = Cast<AFGBuildableConveyorBelt>(Put(By, Link.Class, Link.BuiltWith, At, Made, bOk, [&](AFGBuildable *New) {
            auto *Its = CastChecked<AFGBuildableConveyorBelt>(New);
            *Its->GetMutableSplinePointData() = Link.Route.Points;
            Its->GetConnection0()->SetDirection(EFactoryConnectionDirection::FCD_INPUT);
            Its->GetConnection1()->SetDirection(EFactoryConnectionDirection::FCD_OUTPUT);
            Its->GetConnection0()->SetConnection(From);
            Its->GetConnection1()->SetConnection(To);
        }));
        return Belt && Meet(From, Belt->GetConnection0()) && Meet(Belt->GetConnection1(), To) && From->IsConnected() && To->IsConnected();
    }
    auto *From = LivePort<UFGPipeConnectionComponent>(FromBody, FromPort), *To = LivePort<UFGPipeConnectionComponent>(ToBody, ToPort);
    AFGPipeSubsystem *Pipes = AFGPipeSubsystem::Get(By.GetWorld());
    if (!From || !To || From->IsConnected() || To->IsConnected() || !Pipes)
        return false;
    auto *Pipe = Cast<AFGBuildablePipeline>(
        Put(By, Link.Class, Link.BuiltWith, At, Made, bOk, [&Link](AFGBuildable *New) { *CastChecked<AFGBuildablePipeline>(New)->GetMutableSplinePointData() = Link.Route.Points; }));
    if (!Pipe || !Meet(From, Pipe->GetPipeConnection0()) || !Meet(Pipe->GetPipeConnection1(), To))
        return false;
    // It has begun play, and so registered, without its neighbours. Registered again when joined, it becomes one network with them, and what is
    // in theirs is left alone. In a blueprint nothing is registered.
    if (!Made.Designer)
        Pipes->UnregisterFluidIntegrant(Pipe);
    From->SetConnection(Pipe->GetPipeConnection0());
    Pipe->GetPipeConnection1()->SetConnection(To);
    if (!Made.Designer)
        Pipes->RegisterFluidIntegrant(Pipe);
    return From->IsConnected() && To->IsConnected();
}

/** Takes the plan's materials. False, with all of it given back, if they turn out not to be there after all. */
bool Pay(AFGCharacterPlayer &By, const FPlan &Plan)
{
    if (Plan.bFree)
        return true;
    const FPockets Pockets(By);
    for (const auto &[Item, Amount] : Plan.Cost)
        if (Item && Pockets.Count(Item) < Amount)
            return false;
    TArray<TPair<FItem, int32>> Taken;
    bool bAll = true;
    for (const auto &[Item, Amount] : Plan.Cost)
    {
        if (!Item || Amount < 1)
            continue;
        const int64 Before = Pockets.Count(Item);
        if (Pockets.Depot)
            UFGInventoryLibrary::GrabItemsFromInventoryAndCentralStorage(Pockets.Inventory, Pockets.Depot, Pockets.bInventoryFirst, Item, Amount);
        else
            Pockets.Inventory->Remove(Item, Amount);
        const int32 Got = int32(Before - Pockets.Count(Item));
        Taken.Emplace(Item, Got);
        if (Got < Amount)
        {
            bAll = false;
            break;
        }
    }
    if (bAll)
        return true;
    // Not expected: they were counted a moment ago. But nothing may be lost: to the inventory, and what doesn't fit in a crate.
    TArray<FInventoryStack> Rest;
    for (auto &[Item, Got] : Taken)
        for (const int32 Most = FMath::Max(1, UFGItemDescriptor::GetStackSize(Item)); Got > 0; Got -= Most)
        {
            const int32 Num = FMath::Min(Got, Most);
            if (const int32 Left = Num - Pockets.Inventory->AddStack(FInventoryStack(Num, Item), true); Left > 0)
                Rest.Emplace(Left, Item);
        }
    if (Rest.Num())
        FDismantleHelpers::DropRefundOnGroundNoActor(By.GetWorld(), By.GetActorLocation(), &By, Rest, &By);
    UE_LOG(LogFactoryVibecoder, Warning, TEXT("A plan's materials could not all be taken; they were given back"));
    return false;
}

/** Puts up all of a plan, free of charge. Returns what failed, with the rest still standing, or "". */
FString Raise(AFGCharacterPlayer &By, FPlan &Plan, FMade &Made)
{
    FString Failed;
    for (int32 Index = 0; Index < Plan.Parts && Failed.IsEmpty(); ++Index)
    {
        FBody &Body = Plan.Bodies[Index];
        bool bOk = false;
        Body.Real = Put(By, Body.Class, Body.BuiltWith, Body.At, Made, bOk, [&Body](AFGBuildable *New) {
            if (auto *Lift = Body.Up ? Cast<AFGBuildableConveyorLift>(New) : nullptr)
            {
                static const auto *Top = FindFProperty<FStructProperty>(AFGBuildableConveyorLift::StaticClass(), TEXT("mTopTransform"));
                *Top->ContainerPtrToValuePtr<FTransform>(Lift) = Body.Ports[1].Local;
                Lift->GetConnection0()->SetDirection(EFactoryConnectionDirection::FCD_INPUT);
                Lift->GetConnection1()->SetDirection(EFactoryConnectionDirection::FCD_OUTPUT);
            }
        });
        if (bOk && Body.Makes)
        {
            auto *Machine = Cast<AFGBuildableManufacturer>(Body.Real);
            if (Machine)
                Machine->SetRecipe(Body.Makes);
            bOk = Machine && Machine->GetCurrentRecipe() == Body.Makes;
        }
        if (!bOk)
            Failed = Body.Who();
    }
    for (int32 Index = 0; Index < Plan.Links.Num() && Failed.IsEmpty(); ++Index)
        if (!Join(By, Plan, Plan.Links[Index], Made))
            Failed = TEXT("the ") + Plan.Links[Index].Name;
    return Failed;
}

/** Builds a plan without problems: all of it, paid for, or nothing. */
FVibeToolResult Build(AFGCharacterPlayer &By, FPlan &Plan)
{
    FMade Made;
    const FString Failed = Raise(By, Plan, Made);
    const bool bBuilt = Failed.IsEmpty();
    if (!bBuilt || !Pay(By, Plan))
    {
        TakeAway(By.GetWorld(), Made);
        if (bBuilt)
            return FVibeToolResult::Error(TEXT("The materials could not be taken, so everything was removed again and nothing was used up."));
        UE_LOG(LogFactoryVibecoder, Warning, TEXT("A plan failed at %s and was removed again"), *Failed);
        return FVibeToolResult::Error(FString::Printf(TEXT("The game would not build %s, so everything was removed again. No materials were used."), *Failed));
    }
    TArray<FString> Lines;
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
        if (Plan.Bodies[Index].Real && !Plan.Bodies[Index].bHall)
            Lines.Add(FString::Printf(TEXT("%s is now %s"), *Plan.Bodies[Index].Who(), *VibeIds::Of(Plan.Bodies[Index].Real)));
    Lines.Append(Plan.Notes);
    return FVibeToolResult::List(FString::Printf(TEXT("Built \"%s\": %s. %s"), *Plan.Name, *ContentsOf(Plan), *CostOf(Plan)), Lines);
}

bool ChecksOnly(const FJsonObject &Input)
{
    bool bOnly = false;
    return Input.TryGetBoolField(TEXT("check_only"), bOnly) && bOnly;
}

// --- Mending a plan ---------------------------------------------------------------------------------------------------------------

/** Each player's last plan, whole, whether it was any good or not. */
TMap<TWeakObjectPtr<AFGPlayerController>, TSharedRef<FJsonObject>> Last;

FString LinkName(const FJsonObject &Link) { return FString::Printf(TEXT("%s from %s to %s"), *Link.GetStringField(TEXT("type")), *Link.GetStringField(TEXT("from")).TrimStartAndEnd(), *Link.GetStringField(TEXT("to")).TrimStartAndEnd()); }

/** The plan a call means: the last one with Input's changes if it says revise, else Input. Null, with Why, if there is none to change.
 *  Doing it twice gives the same as once: a build is described first and then run, with the same input. */
TSharedPtr<FJsonObject> Whole(const FVibeCaller &Caller, const TSharedRef<FJsonObject> &Input, FString &Why)
{
    bool bRevise = false;
    Input->TryGetBoolField(TEXT("revise"), bRevise);
    const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>(*Input);
    Out->RemoveField(TEXT("revise"));
    Out->RemoveField(TEXT("remove"));
    if (bRevise)
    {
        const TSharedRef<FJsonObject> *Old = Last.Find(Caller.Player);
        if (!Old)
        {
            Why = TEXT("There is no earlier plan to revise. Send the whole plan, without revise.");
            return nullptr;
        }
        TSet<FString> Gone;
        if (const TArray<TSharedPtr<FJsonValue>> *List = nullptr; Input->TryGetArrayField(TEXT("remove"), List))
            for (const TSharedPtr<FJsonValue> &Each : *List)
                Gone.Add(Each->AsString().TrimStartAndEnd());
        for (const TCHAR *Field : {TEXT("parts"), TEXT("halls"), TEXT("links")})
        {
            const bool bLinks = FCString::Strcmp(Field, TEXT("links")) == 0;
            const auto NameOfEntry = [bLinks](const TSharedPtr<FJsonValue> &Each) { return bLinks ? LinkName(*Each->AsObject()) : Each->AsObject()->GetStringField(TEXT("id")).TrimStartAndEnd(); };
            TArray<TSharedPtr<FJsonValue>> All;
            const TArray<TSharedPtr<FJsonValue>> *List = nullptr;
            if ((*Old)->TryGetArrayField(Field, List))
                for (const TSharedPtr<FJsonValue> &Each : *List)
                {
                    const FJsonObject &Entry = *Each->AsObject();
                    if (!Gone.Contains(NameOfEntry(Each)) && !(bLinks && (Gone.Contains(Entry.GetStringField(TEXT("from")).TrimStartAndEnd()) || Gone.Contains(Entry.GetStringField(TEXT("to")).TrimStartAndEnd()))))
                        All.Add(Each);
                }
            if (Input->TryGetArrayField(Field, List))
                for (const TSharedPtr<FJsonValue> &Each : *List)
                {
                    const int32 Index = All.IndexOfByPredicate([&](const TSharedPtr<FJsonValue> &Other) { return NameOfEntry(Other) == NameOfEntry(Each); });
                    if (Index == INDEX_NONE)
                        All.Add(Each);
                    else
                        All[Index] = Each;
                }
            Out->SetArrayField(Field, All);
        }
    }
    for (auto It = Last.CreateIterator(); It; ++It)
        if (!It->Key.IsValid())
            It.RemoveCurrent();
    const TSharedRef<FJsonObject> Keep = MakeShared<FJsonObject>(*Out);
    Keep->RemoveField(TEXT("check_only"));
    Last.Remove(Caller.Player);
    Last.Add(Caller.Player, Keep);
    return Out;
}

// --- As a blueprint ----------------------------------------------------------------------------------------------------------------

/** A name for a file that no blueprint has yet: one of the player's is never written over. */
FString FreeName(const AFGBlueprintSubsystem &Blueprints, const FString &Want)
{
    FString Base = AFGBlueprintSubsystem::SanitizeBlueprintFileName(Want).TrimStartAndEnd().Left(40).TrimEnd();
    if (Base.IsEmpty())
        Base = TEXT("Vibe");
    FString Name = Base;
    for (int32 Number = 2; Blueprints.DoesBlueprintExist(Name); ++Number)
        Name = FString::Printf(TEXT("%s %d"), *Base, Number);
    return Name;
}

/** Saves a plan without problems as one of the game's blueprints. Its parts stand high up for the length of this call, so no client ever sees them. */
FVibeToolResult Save(AFGCharacterPlayer &By, FPlan &Plan)
{
    UWorld *World = By.GetWorld();
    auto *Blueprints = AFGBlueprintSubsystem::Get(World);
    FMade Made;
    // The parts only need to know of a designer. This one never begins play, so it has no floor, no storage and no place in the game's list.
    Made.Designer = World->SpawnActorDeferred<AFGBuildableBlueprintDesigner>(AFGBuildableBlueprintDesigner::StaticClass(), FTransform(Plan.Origin), nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Blueprints || !Made.Designer)
        return FVibeToolResult::Error(TEXT("The game can't save blueprints right now."));
    AFGBuildableBlueprintDesigner *const Designer = Made.Designer;
    const FString Failed = Raise(By, Plan, Made);
    FBlueprintRecord Record;
    const UFGBlueprintDescriptor *Saved = nullptr;
    if (Failed.IsEmpty())
    {
        Record.BlueprintName = FreeName(*Blueprints, Plan.Name);
        Record.BlueprintDescription = TEXT("Made by the Factory Vibecoder.");
        Record.ConfigVersion = FBlueprintConfigVersion::LatestVersion;
        FBlueprintHeader Header = Blueprints->WriteBlueprintToArchive(Record, FTransform(Plan.Origin), Made.Actors, Plan.Tiles); // to the file, too
        if (Header.IsValid())
            Saved = Blueprints->CreateBlueprintDescriptor(Record, Header);
    }
    TakeAway(World, Made);
    Designer->Destroy();
    if (!Saved)
    {
        UE_LOG(LogFactoryVibecoder, Warning, TEXT("A blueprint could not be saved: %s"), Failed.IsEmpty() ? TEXT("the game did not write it") : *Failed);
        return FVibeToolResult::Error(Failed.IsEmpty() ? FString(TEXT("The game could not save the blueprint.")) : FString::Printf(TEXT("The game would not build %s, so there is no blueprint."), *Failed));
    }
    FVibeToolResult Out = FVibeToolResult::List(
        FString::Printf(TEXT("Saved the blueprint \"%s\": %s. %s Nothing stands yet: when you have finished your answer the player gets it in the build gun, and aims, turns and places it. It also stays in their build menu, under Blueprints."),
                        *Record.BlueprintName, *ContentsOf(Plan), *CostOf(Plan)),
        Plan.Notes);
    Out.Blueprint = Record.BlueprintName;
    return Out;
}

void RunBlueprint(const FVibeCaller &Caller, const TSharedRef<FJsonObject> &Asked, FVibeDone Done)
{
    // It asks nothing, since the player places it, but it does write to the save's blueprints.
    if (!FactoryVibecoder::HandsAllowed(Caller.World.Get()))
        return Done(FVibeToolResult::Error(TEXT("The host has turned off \"Let the AI change things\" in this save, so no blueprint was made.")));
    FString Why;
    const TSharedPtr<FJsonObject> Input = Whole(Caller, Asked, Why);
    if (!Input)
        return Done(FVibeToolResult::Error(Why));
    FPlan Plan = MakePlan(Caller, *Input, nullptr, true);
    if (!Plan.Problems.Num() && ChecksOnly(*Input))
        return Done(FVibeToolResult::List(FString::Printf(TEXT("\"%s\" can be a blueprint: %s. %s Nothing was made yet."), *Plan.Name, *ContentsOf(Plan), *CostOf(Plan)), Plan.Notes));
    Done(Plan.Problems.Num() ? Faults(Plan) : Save(*Caller.Character(), Plan));
}

// --- What was shown --------------------------------------------------------------------------------------------------------------

struct FShown
{
    TWeakObjectPtr<AFGPlayerController> Player;
    FString Plan;
    FTransform Site;
};
/** Where Describe put each plan, until it is built. */
TArray<FShown> Shown;
constexpr int32 MaxShown = 8; // for one player

FString KeyOf(const FJsonObject &Input)
{
    const TSharedRef<FJsonObject> Bare = MakeShared<FJsonObject>(Input);
    Bare->RemoveField(TEXT("check_only"));
    FString Out;
    FJsonSerializer::Serialize(Bare, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
    return Out;
}

void Remember(const FVibeCaller &Caller, const FString &Key, const FTransform &Site)
{
    Shown.RemoveAll([&](const FShown &Each) { return !Each.Player.IsValid() || (Each.Player == Caller.Player && Each.Plan == Key); });
    const auto Theirs = [&Caller](const FShown &Each) { return Each.Player == Caller.Player; };
    int32 Count = 0;
    for (const FShown &Each : Shown)
        Count += Theirs(Each);
    if (Count >= MaxShown)
        Shown.RemoveAt(Shown.IndexOfByPredicate(Theirs));
    Shown.Add({Caller.Player, Key, Site});
}

void Describe(const FVibeCaller &Caller, const TSharedRef<FJsonObject> &Asked, FVibeDone Done)
{
    FString Why;
    const TSharedPtr<FJsonObject> Input = Whole(Caller, Asked, Why);
    if (!Input)
        return Done(FVibeToolResult::Error(Why));
    const FPlan Plan = MakePlan(Caller, *Input, nullptr);
    if (Plan.Problems.Num())
        return Done(Faults(Plan));
    Remember(Caller, KeyOf(*Input), Plan.Site);
    TArray<FString> Lines = Plan.Notes;
    Lines.Append(DetailsOf(Plan));
    FVibeToolResult Out = FVibeToolResult::List(FString::Printf(TEXT("Build \"%s\", %s: %s.\n%s"), *Plan.Name, *Plan.Place, *ContentsOf(Plan), *CostOf(Plan)), Lines);
    for (int32 Index = 0; Index < Plan.Parts; ++Index)
    {
        const FBody &Body = Plan.Bodies[Index];
        FVibeGhost &Ghost = Out.Ghosts.AddDefaulted_GetRef();
        Ghost.Buildable = Body.Class;
        Ghost.At = Body.At.GetLocation();
        Ghost.To = Body.At.GetLocation() + FVector(0., 0., Body.Up * Storey);
        Ghost.Yaw = Body.At.Rotator().Yaw;
    }
    for (const FLink &Link : Plan.Links)
    {
        FVibeGhost &Ghost = Out.Ghosts.AddDefaulted_GetRef();
        Ghost.Buildable = Link.Class;
        Ghost.At = PortAt(Plan, Link.From, Link.FromPort).GetLocation();
        Ghost.To = PortAt(Plan, Link.To, Link.ToPort).GetLocation();
    }
    Done(MoveTemp(Out));
}

void Run(const FVibeCaller &Caller, const TSharedRef<FJsonObject> &Asked, FVibeDone Done)
{
    FString Why;
    const TSharedPtr<FJsonObject> Input = Whole(Caller, Asked, Why);
    if (!Input)
        return Done(FVibeToolResult::Error(Why));
    if (ChecksOnly(*Input))
    {
        const FPlan Plan = MakePlan(Caller, *Input, nullptr);
        if (Plan.Problems.Num())
            return Done(Faults(Plan));
        TArray<FString> Lines;
        for (const FLink &Link : Plan.Links)
            Lines.Add(FString::Printf(TEXT("%s: %s to %s, %.0f m"), *Link.Name, *Plan.Bodies[Link.From].Ports[Link.FromPort].Name, *Plan.Bodies[Link.To].Ports[Link.ToPort].Name, Link.Route.Length / Metre));
        Lines.Append(Plan.Notes);
        return Done(FVibeToolResult::List(FString::Printf(TEXT("\"%s\" can be built where the player looks now: %s. %s Nothing was built yet."), *Plan.Name, *ContentsOf(Plan), *CostOf(Plan)), Lines));
    }
    // What the player said yes to is the place that was shown. Nothing was shown when the player doesn't want to be asked: then it goes ahead of them
    // now, also if they once said no to the same plan somewhere else.
    TOptional<FTransform> Site;
    if (Caller.bShown)
    {
        const FString Key = KeyOf(*Input);
        const int32 Index = Shown.IndexOfByPredicate([&](const FShown &Each) { return Each.Player == Caller.Player && Each.Plan == Key; });
        if (Index == INDEX_NONE)
            return Done(FVibeToolResult::Error(TEXT("The place that was shown to the player is no longer known, so nothing was built. Call build again.")));
        Site = Shown[Index].Site;
        Shown.RemoveAt(Index);
    }
    FPlan Plan = MakePlan(Caller, *Input, Site.GetPtrOrNull());
    if (Plan.Problems.Num())
        return Done(Faults(Plan));
    Done(Build(*Caller.Character(), Plan));
}

// --- For the system prompt ---------------------------------------------------------------------------------------------------------

/** "SmelterMk1: x -2.5..2.5, y -5..5, 9 high; in1 (0, -3) back; out1 (0, 2) ahead" */
FString ShapeOf(FBuildClass Class)
{
    FBox Room(ForceInit);
    for (const FFGClearanceData &Each : ClearanceOf(Class))
        if (Each.IsValid())
            Room += Each.GetTransformedClearanceBox();
    const auto Num = [](double Value) { return FString::SanitizeFloat(FMath::RoundToDouble(Value / 10.) / 10. + 0., 0); };
    const TArray<FPort> Ports = PortsOf(Defaults(Class), false);
    const double Lift = LiftOf(Class, Ports);
    FString Out = FString::Printf(TEXT("%s: x %s..%s, y %s..%s, %s high"), *Stem(Class->GetName()), *Num(-Room.Max.X), *Num(-Room.Min.X), *Num(Room.Min.Y), *Num(Room.Max.Y), *Num(Room.Max.Z + Lift));
    for (const FPort &Port : Ports)
    {
        if (Port.Kind == EKind::Power)
        {
            if (Class->IsChildOf<AFGBuildablePowerPole>())
                Out += FString::Printf(TEXT("; %d power lines"), FMath::Abs(Port.Left));
            continue;
        }
        const FVector At = Port.Local.GetLocation(), Way = Port.Local.GetUnitAxis(EAxis::X);
        const TCHAR *Side = FMath::Abs(Way.Y) > .7 ? (Way.Y > 0. ? TEXT("ahead") : TEXT("back")) : Way.X > 0. ? TEXT("left") : TEXT("right");
        Out += FString::Printf(TEXT("; %s (%s, %s) %s"), *Port.Name, *Num(-At.X), *Num(At.Y), Side);
        // Most are at one height; a belt between two that aren't needs room to climb.
        if (const double Height = At.Z + Lift; FMath::Abs(Height - (Port.Kind == EKind::Pipe ? double(AFGBuildablePipeBase::DEFAULT_PIPE_HEIGHT) : BeltHeight)) > 5.)
            Out += FString::Printf(TEXT(" %s up"), *Num(Height));
    }
    return Out;
}

/** The buildings in the guide, under /Game/FactoryGame/Buildable/. */
const TCHAR *const GuideBuildings[] = {
    TEXT("Factory/SmelterMk1/Build_SmelterMk1"),
    TEXT("Factory/ConstructorMk1/Build_ConstructorMk1"),
    TEXT("Factory/FoundryMk1/Build_FoundryMk1"),
    TEXT("Factory/AssemblerMk1/Build_AssemblerMk1"),
    TEXT("Factory/ManufacturerMk1/Build_ManufacturerMk1"),
    TEXT("Factory/OilRefinery/Build_OilRefinery"),
    TEXT("Factory/Packager/Build_Packager"),
    TEXT("Factory/Blender/Build_Blender"),
    TEXT("Factory/GeneratorBiomass/Build_GeneratorBiomass_Automated"),
    TEXT("Factory/GeneratorCoal/Build_GeneratorCoal"),
    TEXT("Factory/GeneratorFuel/Build_GeneratorFuel"),
    TEXT("Factory/ResourceSink/Build_ResourceSink"),
    TEXT("Factory/StorageContainerMk1/Build_StorageContainerMk1"),
    TEXT("Factory/StorageContainerMk2/Build_StorageContainerMk2"),
    TEXT("Factory/IndustrialFluidContainer/Build_IndustrialTank"),
    TEXT("Factory/CA_Splitter/Build_ConveyorAttachmentSplitter"),
    TEXT("Factory/CA_Merger/Build_ConveyorAttachmentMerger"),
    TEXT("Factory/PipeJunction/Build_PipelineJunction_Cross"),
    TEXT("Factory/PowerPoleMk1/Build_PowerPoleMk1"),
    TEXT("Factory/PowerPoleMk2/Build_PowerPoleMk2"),
    TEXT("Building/Foundation/Build_Foundation_8x1_01"),
};

/** Of the input of build and of blueprint. */
const TCHAR *const Schema =
        TEXT(R"({"type":"object","additionalProperties":false,"required":["name"],"properties":{)"
             R"("name":{"type":"string","maxLength":60,"description":"What it is, in a few words, for the player"},)"
             R"("check_only":{"type":"boolean","description":"Only check the plan and list its problems and cost"},)"
             R"("revise":{"type":"boolean","description":"Change your last plan, of either tool, instead of sending a whole one: parts and halls with an id it has, and links with the same type, from and to, replace those; others are added; the rest stays"},)"
             R"("remove":{"type":"array","maxItems":80,"items":{"type":"string","maxLength":80},"description":"With revise: ids of parts and halls to take out, with their links, or single links as 'belt from a to b'"},)"
             R"("halls":{"type":"array","maxItems":6,"description":"Whole buildings: floors, walls all round and a flat roof, without listing each piece","items":{"type":"object","additionalProperties":false,"required":["id","x","y","wide","long"],"properties":{)"
             R"("id":{"type":"string","maxLength":24},)"
             R"("x":{"type":"number","minimum":-200,"maximum":200,"description":"Middle of its near left foundation, in metres to the right"},)"
             R"("y":{"type":"number","minimum":-200,"maximum":200,"description":"Middle of its near left foundation, in metres ahead"},)"
             R"("wide":{"type":"integer","minimum":1,"maximum":12,"description":"Foundations of 8 m, to the right"},)"
             R"("long":{"type":"integer","minimum":1,"maximum":12,"description":"Foundations of 8 m, ahead"},)"
             R"("level":{"type":"integer","minimum":0,"maximum":20,"description":"Of its lowest floor. 0 if left out"},)"
             R"("storeys":{"type":"integer","minimum":1,"maximum":6,"description":"1 if left out"},)"
             R"("storey_height":{"type":"integer","minimum":1,"maximum":6,"description":"Levels of 4 m from one floor to the next. 3 if left out, which fits most machines"},)"
             R"("floor":{"type":"string","maxLength":80,"description":"Foundation_8x1_01 if left out, or none"},)"
             R"("wall":{"type":"string","maxLength":80,"description":"Wall_8x4_01 if left out, or none"},)"
             R"("roof":{"type":"boolean","description":"true if left out"},)"
             R"("openings":{"type":"array","maxItems":60,"description":"Wall pieces that are something else: a door, a window, a wall with a belt hole","items":{"type":"object","additionalProperties":false,"required":["side"],"properties":{)"
             R"("side":{"type":"string","enum":["near","far","left","right"],"description":"near is towards the player"},)"
             R"("piece":{"type":"integer","minimum":1,"maximum":12,"description":"Counted from the left on near and far, from near on left and right. 1 if left out"},)"
             R"("level":{"type":"integer","minimum":0,"maximum":60,"description":"The hall's own level if left out"},)"
             R"("buildable":{"type":"string","maxLength":80,"description":"Wall_Door_8x4_01 if left out, or none for a gap"}}}},)"
             R"("holes":{"type":"array","maxItems":20,"description":"Foundations to leave out of a floor or the roof, for a ramp to come up","items":{"type":"object","additionalProperties":false,"required":["x","y","level"],"properties":{)"
             R"("x":{"type":"number"},"y":{"type":"number"},"level":{"type":"integer"}}}}}}},)"
             R"("parts":{"type":"array","maxItems":80,"items":{"type":"object","additionalProperties":false,"required":["id","buildable","x","y"],"properties":{)"
             R"("id":{"type":"string","maxLength":24,"description":"Your own short name for it, for the links"},)"
             R"("buildable":{"type":"string","maxLength":80,"description":"As in the layout guide, or the name in the build menu"},)"
             R"("x":{"type":"number","minimum":-200,"maximum":200,"description":"Metres to the right"},)"
             R"("y":{"type":"number","minimum":-200,"maximum":200,"description":"Metres ahead, away from the player"},)"
             R"("level":{"type":"integer","minimum":0,"maximum":20,"description":"Storeys of 4 m up. 0 if left out"},)"
             R"("turn":{"type":"integer","minimum":0,"maximum":3,"description":"Quarter turns clockwise, seen from above. 0 if left out"},)"
             R"("up":{"type":"integer","minimum":-12,"maximum":12,"description":"Only for a conveyor lift: levels from its in1 to its out1, negative to go down"},)"
             R"("recipe":{"type":"string","maxLength":80,"description":"What a machine makes: a recipe's name"}}}},)"
             R"("links":{"type":"array","maxItems":160,"items":{"type":"object","additionalProperties":false,"required":["type","from","to"],"properties":{)"
             R"("type":{"type":"string","enum":["belt","pipe","power"]},)"
             R"("from":{"type":"string","maxLength":24,"description":"A part's id, or the id of a building that stands already, such as m12. Things flow from here"},)"
             R"("to":{"type":"string","maxLength":24,"description":"A part's id or a building's"},)"
             R"("from_port":{"type":"string","maxLength":24,"description":"Such as out1. Left out: the free one with the shortest way"},)"
             R"("to_port":{"type":"string","maxLength":24,"description":"Such as in2. Left out: the free one with the shortest way"},)"
             R"("buildable":{"type":"string","maxLength":80,"description":"Left out: ConveyorBeltMk1, Pipeline or PowerLine"}}}}}})");

/** The client's lines around a plan. */
TWeakObjectPtr<ULineBatchComponent> Outline;
} // namespace VibePlan

FVibeTool VibeBuild::Tool()
{
    FVibeTool Out;
    Out.Name = TEXT("build");
    Out.Description = TEXT("Builds a plan of parts and the belts, pipes and power lines between them, a few metres in front of the player, from the player's own materials. Read the layout guide in "
                           "your instructions first. It is all or nothing: every problem comes back in one list and nothing is built, so fix them all and call it again. With check_only it only "
                           "checks, without asking the player; do that until a plan is good, then call it with the same plan without check_only. The player sees the outline and the cost and says yes or no.");
    Out.InputSchema = VibePlan::Schema;
    Out.bChanges = true;
    Out.OnlyLooks = VibePlan::ChecksOnly;
    Out.Describe = VibePlan::Describe;
    Out.Run = VibePlan::Run;
    return Out;
}

FVibeTool VibeBuild::BlueprintTool()
{
    FVibeTool Out;
    Out.Name = TEXT("blueprint");
    Out.Description = TEXT("Makes one of the game's blueprints from a plan, and puts it in the player's build gun when your answer is finished: they choose the place, turn it and click. Use this for anything new "
                           "that stands by itself. It takes the same plans as build, with the layout guide's rules, but it can't link to buildings that stand already, and it is at most 96 m each way. Without "
                           "foundations in the plan it is for a floor the player has. It is all or nothing: every problem comes back in one list. The player is not asked first and pays when placing it. "
                           "Make one for a request, and only make another when they want it different.");
    Out.InputSchema = VibePlan::Schema;
    Out.Run = VibePlan::RunBlueprint;
    return Out;
}

bool VibeBuild::KnowsBlueprint(UWorld *World, const FString &Name)
{
    const auto *Blueprints = AFGBlueprintSubsystem::Get(World);
    return Blueprints && Blueprints->DoesBlueprintExist(Name);
}

void VibeBuild::HandOver(AFGPlayerController *Player, const FString &Name)
{
    if (!Player)
        return;
    // The window gives the controls back as it goes. This is what a blueprint on the hotbar does.
    FTimerHandle Handle;
    Player->GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(Player, [Player, Name] {
                                                if (auto *Character = Cast<AFGCharacterPlayer>(Player->GetPawn()))
                                                    Character->HotKeyBlueprint(Name);
                                            }),
                                            .2f, false);
}

FString VibeBuild::ForPlans(TSubclassOf<AFGBuildable> Class)
{
    using namespace VibePlan;
    const FString Why = NotInPlans(Class);
    if (!Why.IsEmpty())
        return TEXT("Not a part in plans: ") + Why;
    return (IsLift(Class) ? Stem(Class->GetName()) + TEXT(": a lift, as in the layout guide") : ShapeOf(Class));
}

FString VibeBuild::LayoutGuide()
{
    using namespace VibePlan;
    static FString Guide;
    if (!Guide.IsEmpty())
        return Guide;
    FString Shapes;
    for (const TCHAR *Path : GuideBuildings)
    {
        const FString Name = FPaths::GetCleanFilename(Path);
        if (UClass *Class = LoadClass<AFGBuildable>(nullptr, *FString::Printf(TEXT("/Game/FactoryGame/Buildable/%s.%s_C"), Path, *Name)))
            Shapes += TEXT("- ") + ShapeOf(Class) + TEXT("\n");
        else
            UE_LOG(LogFactoryVibecoder, Warning, TEXT("No %s for the layout guide"), Path);
    }
    Guide = FString::Printf(TEXT("# Layout guide for the build and blueprint tools\n"
                                 "Metres. x is to the right and y ahead, as the player looks; for build 0, 0 is about 12 m in front of them, and a blueprint goes where the player puts it. On a foundation, 0, 0 is the middle of that foundation and the plan is "
                                 "square to it. A part's x, y is its middle. A level is 4 m up.\n"
                                 "Room and ports of the common buildings with turn 0. A port is at (x, y) from the middle and faces the side given; belts leave and arrive straight. Things flow ahead, except "
                                 "in those with their inputs ahead: give them turn 2 to match.\n%s"
                                 "A quarter turn clockwise takes ahead to right, right to back, back to left and left to ahead: (x, y) becomes (y, -x). Port names stay with their ports.\n"
                                 "Rules:\n"
                                 "- Rooms may touch but not overlap. Leave 3 m or more between machines in a row for the belt.\n"
                                 "- Everything stands on the ground or on foundations of the same level. Ground is rarely flat, so put foundations under a plan, unless the player stands on some already: 8 x 8 m, "
                                 "centres 8 m apart, their top is the level. Above level 0 there have to be foundations.\n"
                                 "- A belt or pipe goes straight, makes one bend, shifts sideways or makes a U-turn, with bends of 2 m radius. For one bend the ports are 2 m or more apart both ways; to shift sideways "
                                 "4 m or more they need 4 m ahead. At most 56 m. One level up or down needs a straight run of 9 m. They can't cross other belts, pipes or buildings, and go to one port each.\n"
                                 "- One output feeds several machines through splitters, several outputs join through mergers. A row of machines side by side: put a line of splitters across in front of the inputs, each "
                                 "straight behind its machine's input and 5 m or more from it, turned so that the line runs through in to out and one side output faces the machine; the last machine can be fed by a belt with "
                                 "one bend. Do the same with mergers behind the outputs. Machines side by side need 1 m between their rooms; splitters in a line need 4 m between their middles.\n"
                                 "- Every machine needs a power line, to a pole or generator. A machine takes one line, a pole as many as given above. At most 100 m each.\n"
                                 "- Conveyor lifts are parts: ConveyorLiftMk1 with up, the levels it climbs. It takes 2 x 2 m and goes through floors by itself. in1 is in its middle at the bottom, 1 m up, facing back; out1 is above it at "
                                 "the other end, facing ahead. Put it 2 m or more ahead of the port that feeds it, and the next port 2 m or more ahead of it on the other floor, with belts between. Use one for every change of floor.\n"
                                 "- Halls make buildings: say where, how wide and long in foundations, how many storeys, and which wall pieces are doors, windows (Wall_Window_8x4_01) or walls with a belt hole in the middle at belt height "
                                 "(Wall_Conveyor_8x4_03). Don't list their foundations as parts. Machines go inside, clear of the walls, on the hall's levels: with storey_height 3 those are 0, 3, 6. Give every hall a door. Look at the heights above to choose storey_height, and count 1 m for the floor "
                                 "above. Single walls can be parts too: x, y is the middle of its foot, on a foundation's edge, and turn 0 faces ahead.\n"
                                 "- Ramp_8x4_01 as a part goes up one level ahead over 8 m; its level is that of its low end, and the next one is 8 m ahead and one level up. Leave holes in a hall's floor over it.\n"
                                 "- When there are problems, call again with revise and only what changes. Never send a whole plan twice.\n"
                                 "- Miners, water extractors, trains and vehicles can't be in a plan. The player places those; with build, link to them by their id, such as m12.\n"
                                 "- buildable and recipe take the names used here, or those of the game.\n"
                                 "- Buildings of mods work too: about gives the name, room and ports of any that can be a part. Belts and pipes of mods go in a link's buildable.\n"
                                 "Example, a working line. The player fills the first container with ore and the burner with biomass:\n%s\n"),
                            *Shapes, Example);
    return Guide;
}

void VibeBuild::ShowGhosts(UWorld *World, const TArray<FVibeGhost> &Ghosts)
{
    using namespace VibePlan;
    HideGhosts();
    if (!World || World->GetNetMode() == NM_DedicatedServer || !Ghosts.Num() || !World->GetWorldSettings())
        return;
    // Our own, not the world's: those are for debugging, and others clear them. It needs no material or model of the game's.
    auto *Lines = NewObject<ULineBatchComponent>(World->GetWorldSettings(), NAME_None, RF_Transient);
    Lines->RegisterComponentWithWorld(World);
    VibePlan::Outline = Lines;
    const FLinearColor Part(1.f, .45f, .05f), Link(.1f, 1.f, .35f);
    for (const FVibeGhost &Each : Ghosts)
    {
        if (!Each.Buildable)
            continue;
        if (!FVector(Each.To).Equals(Each.At, 1.))
        {
            Lines->DrawDirectionalArrow(Each.At, Each.To, 40.f, Link, 0.f, SDPG_Foreground, 6.f);
            continue;
        }
        const FTransform At(FRotator(0., Each.Yaw, 0.), Each.At);
        for (const FFGClearanceData &Box : ClearanceOf(Each.Buildable))
            if (Box.IsValid())
            {
                const FTransform Its = Box.RelativeTransform * At;
                Lines->DrawBox(Its.TransformPosition(Box.ClearanceBox.GetCenter()), Box.ClearanceBox.GetExtent() * Its.GetScale3D(), Its.GetRotation(), Part, 0.f, SDPG_World, 5.f);
            }
    }
}

void VibeBuild::HideGhosts()
{
    if (ULineBatchComponent *Lines = VibePlan::Outline.Get())
        Lines->DestroyComponent();
    VibePlan::Outline.Reset();
}
