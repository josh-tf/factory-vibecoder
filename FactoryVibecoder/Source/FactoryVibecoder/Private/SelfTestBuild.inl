// The build part's checks, in its own corner of the sky: the tool lays its own floor, builds the example from the layout guide on it, and ore put in
// at one end has to come out as plates at the other. Before that, everything it has to refuse, and builds made to fail half-way.
#include "Buildables/FGBuildableGeneratorFuel.h"
#include "Buildables/FGBuildableStorage.h"
#include "FGBlueprintSubsystem.h"
#include "FGDismantleInterface.h"
#include "FGLightweightBuildableSubsystem.h"

struct FVibeBuildTest : public TSharedFromThis<FVibeBuildTest>
{
    TSharedRef<FVibeSelfTest> Test;
    TFunction<void()> Next;
    TSet<AFGBuildable *> Old; // only compared, never used
    AFGBuildableStorage *Ore = nullptr, *Plates = nullptr;
    AFGBuildable *Pole = nullptr, *More = nullptr, *Apart = nullptr; // the last is on a circuit of its own
    int32 Waited = 0;

    FVibeBuildTest(const TSharedRef<FVibeSelfTest> &On, TFunction<void()> Then) : Test(On), Next(MoveTemp(Then)) {}

    static UClass *Recipe(const TCHAR *Path) { return LoadClass<UFGRecipe>(nullptr, *FString::Printf(TEXT("/Game/FactoryGame/Recipes/%s.%s_C"), Path, *FPaths::GetBaseFilename(Path))); }

    FVibeToolResult Ask(const FString &Input, EVibeStep Step = EVibeStep::Run)
    {
        TOptional<FVibeToolResult> Got;
        VibeTools::RunHere({Test->World, Test->Player}, TEXT("build"), Input, Step, [&Got](FVibeToolResult Result) { Got = MoveTemp(Result); });
        return Got ? *Got : FVibeToolResult::Error(TEXT("(no answer in the same call)"));
    }
    static FString Line(const FVibeToolResult &Got) { return Got.Text.Left(600).Replace(TEXT("\n"), TEXT(" / ")); }
    static FString Plan(const FString &Parts, const FString &Links = FString(), bool bCheckOnly = false)
    {
        return FString::Printf(TEXT("{\"name\":\"test\",\"check_only\":%s,\"parts\":[%s],\"links\":[%s]}"), bCheckOnly ? TEXT("true") : TEXT("false"), *Parts, *Links);
    }
    static FString Part(const TCHAR *Id, const TCHAR *Buildable, int32 X, int32 Y, const TCHAR *Rest = TEXT(""))
    {
        return FString::Printf(TEXT("{\"id\":\"%s\",\"buildable\":\"%s\",\"x\":%d,\"y\":%d%s}"), Id, Buildable, X, Y, Rest);
    }
    static FString Link(const TCHAR *Type, const FString &From, const TCHAR *To, const TCHAR *Rest = TEXT(""))
    {
        return FString::Printf(TEXT("{\"type\":\"%s\",\"from\":\"%s\",\"to\":\"%s\"%s}"), Type, *From, To, Rest);
    }

    /** Everything that stands in the world, foundations included. */
    int32 Standing() const
    {
        int32 Count = 0;
        for (const AFGBuildable *Each : AFGBuildableSubsystem::Get(Test->World)->GetAllBuildablesRef())
            Count += IsValid(Each) && !Each->IsActorBeingDestroyed();
        for (const auto &Pair : AFGLightweightBuildableSubsystem::Get(Test->World)->GetAllLightweightBuildableInstances())
            for (const FRuntimeBuildableInstanceData &Piece : Pair.Value)
                Count += VibePlan::Stands(Piece);
        return Count;
    }
    TMap<UClass *, int32> Pockets() const
    {
        TArray<FInventoryStack> Stacks;
        Test->Character->GetInventory()->GetInventoryStacks(Stacks);
        TMap<UClass *, int32> Out;
        for (const FInventoryStack &Stack : Stacks)
            Out.FindOrAdd(Stack.Item.GetItemClass()) += Stack.NumItems;
        return Out;
    }
    /** Runs What and checks that it left the world and the pockets as they were. */
    void Untouched(const FString &Name, TFunctionRef<void()> What)
    {
        const int32 Before = Standing();
        const TMap<UClass *, int32> Had = Pockets();
        What();
        const int32 After = Standing();
        Test->Check(After == Before && Pockets().OrderIndependentCompareEqual(Had), FString::Printf(TEXT("%s: nothing built and nothing taken (%d buildings, before %d)"), *Name, After, Before));
    }
    /** Both steps refuse it with all of Why in the same answer. */
    void Refuses(const FString &Input, std::initializer_list<const TCHAR *> Why)
    {
        Untouched(TEXT("refused"), [&] {
            for (const EVibeStep Step : {EVibeStep::Describe, EVibeStep::Run})
            {
                const FVibeToolResult Got = Ask(Input, Step);
                bool bAll = Got.bError;
                FString Wanted;
                for (const TCHAR *Each : Why)
                {
                    bAll &= Got.Text.Contains(Each);
                    Wanted += FString(Each) + TEXT("; ");
                }
                Test->Check(bAll, FString::Printf(TEXT("refuses a plan (%s): %s"), *Wanted, *Line(Got)));
            }
        });
    }
    AFGBuildable *At(const FVibeGhost &Ghost) const
    {
        for (AFGBuildable *Each : AFGBuildableSubsystem::Get(Test->World)->GetAllBuildablesRef())
            if (IsValid(Each) && Each->GetClass() == Ghost.Buildable.Get() && Each->GetActorLocation().Equals(FVector(Ghost.At), 2.))
                return Each;
        return nullptr;
    }

    void Start()
    {
        Test->Character->SetActorLocation(FVibeSelfTest::Base + FVector(30000., 0., 0.));
        Test->Player->SetControlRotation(FRotator::ZeroRotator);
        const FString Guide = VibeBuild::LayoutGuide();
        for (const TCHAR *Path : VibePlan::GuideBuildings)
        {
            const FString Name = VibePlan::Stem(FPaths::GetCleanFilename(Path));
            Test->Check(Guide.Contains(TEXT("- ") + Name + TEXT(": x ")), FString::Printf(TEXT("the guide has %s"), *Name));
        }
        TArray<FString> GuideLines;
        Guide.ParseIntoArrayLines(GuideLines);
        for (const FString &Each : GuideLines)
            UE_LOG(LogFactoryVibecoder, Display, TEXT("GUIDE %s"), *Each);

        // Pockets with room for plenty of all that the plans take.
        UFGInventoryComponent *Inventory = Test->Character->GetInventory();
        Inventory->Resize(200);
        Refuses(Plan(Part(TEXT("a"), TEXT("ManufacturerMk1"), 0, 0)), {TEXT("not unlocked")});
        TSet<UClass *> Items;
        for (const TCHAR *Path :
             {TEXT("Buildings/Recipe_SmelterBasicMk1"), TEXT("Buildings/Recipe_ConstructorMk1"), TEXT("Buildings/Recipe_GeneratorBiomass_Automated"), TEXT("Buildings/Recipe_ConveyorBeltMk1"),
              TEXT("Buildings/Recipe_PowerLine"), TEXT("Buildings/Recipe_PowerPoleMk1"), TEXT("Buildings/Recipe_StorageContainerMk1"), TEXT("Buildings/Foundations/Recipe_Foundation_8x1_01"),
              TEXT("Buildings/Recipe_Pipeline"), TEXT("Buildings/Recipe_IndustrialTank"), TEXT("Smelter/Recipe_IngotIron"), TEXT("Constructor/Recipe_IronPlate"),
              TEXT("Buildings/Walls/Recipe_Wall_8x4_01"), TEXT("Buildings/Walls/Recipe_Wall_Door_8x4_01"), TEXT("Buildings/Walls/Recipe_Wall_Conveyor_8x4_03"), TEXT("Buildings/Ramps/Recipe_Ramp_8x4_01"),
              TEXT("Buildings/Recipe_ConveyorLiftMk1")})
        {
            UClass *Its = Recipe(Path);
            if (!Test->Check(Its != nullptr, FString::Printf(TEXT("the game has %s"), Path)))
                return Next();
            AFGRecipeManager::Get(Test->World)->AddAvailableRecipe(Its);
            for (const FItemAmount &Each : UFGRecipe::GetIngredients(Test->World, Its))
                Items.Add(Each.ItemClass);
        }

        FString Floor;
        for (int32 X = -8; X <= 16; X += 8)
            for (int32 Y = -8; Y <= 48; Y += 8)
                Floor += (Floor.IsEmpty() ? TEXT("") : TEXT(",")) + Part(*FString::Printf(TEXT("f%d_%d"), X, Y), TEXT("Foundation_8x1_01"), X, Y);
        Inventory->Empty();
        Refuses(Plan(Floor), {TEXT("not enough")});
        for (UClass *Item : Items)
            for (int32 Left = 1000; Left > 0; Left -= 50)
                Inventory->AddStack(FInventoryStack(50, Item), true);
        Refuses(VibePlan::Example, {TEXT("there is no floor")});

        Untouched(TEXT("a check"), [&] {
            const FVibeToolResult Checked = Ask(Plan(Floor, FString(), true)), Shown = Ask(Plan(Floor), EVibeStep::Describe);
            Test->Check(!Checked.bError && !Shown.bError && Shown.Ghosts.Num() == 32, TEXT("a floor can be built: ") + Line(Checked));
        });
        // A floor that fails half-way: its pieces have no actors to destroy.
        VibePlan::FailAt = 5;
        Untouched(TEXT("a floor that fails"), [&] { Test->Check(Ask(Plan(Floor)).bError, TEXT("a floor that fails says so")); });
        VibePlan::FailAt = INDEX_NONE;
        const int32 Before = Standing();
        const FVibeToolResult Built = Ask(Plan(Floor));
        Test->Check(!Built.bError && Standing() == Before + 32, FString::Printf(TEXT("a floor is built (%d pieces, want 32): %s"), Standing() - Before, *Line(Built)));
        Test->Later(2.f, [Self = AsShared()] {
            const int32 Before = Self->Standing();
            Self->Modded();
            Self->Test->Later(2.f, [Self, Before] { // some buildings take a moment to go
                Self->Test->Check(Self->Standing() == Before, FString::Printf(TEXT("the teleporter plan is taken down again: %d stand (want %d)"), Self->Standing(), Before));
                Self->Refusals();
            });
        });
    }

    /** A teleporter of Teleport Logistics as a part, on the floor: a plan takes it, with a belt into it, and it stands. */
    void Modded()
    {
        UClass *Its = LoadClass<UFGRecipe>(nullptr, TEXT("/Script/TeleportLogistics.TeleportLogisticsItemInputRecipe"));
        if (!Test->Check(Its != nullptr, TEXT("Teleport Logistics is there")))
            return;
        AFGRecipeManager::Get(Test->World)->AddAvailableRecipe(Its);
        for (const FItemAmount &Each : UFGRecipe::GetIngredients(Test->World, Its))
            for (int32 Left = Each.Amount; Left > 0; Left -= UFGItemDescriptor::GetStackSize(Each.ItemClass))
                Test->Character->GetInventory()->AddStack(FInventoryStack(FMath::Min(Left, UFGItemDescriptor::GetStackSize(Each.ItemClass)), Each.ItemClass), true);
        const int32 Before = Standing();
        const TSet<AFGBuildable *> Stood(AFGBuildableSubsystem::Get(Test->World)->GetAllBuildablesRef());
        const FVibeToolResult Got = Ask(Plan(Part(TEXT("box"), TEXT("StorageContainerMk1"), 0, 0) + TEXT(",") + Part(TEXT("port"), TEXT("TeleportLogisticsItemInput"), 8, 12), Link(TEXT("belt"), TEXT("box"), TEXT("port"))));
        Test->Check(!Got.bError && Standing() == Before + 3, FString::Printf(TEXT("a container with a belt into a teleporter: %d more stand (want 3): %s"), Standing() - Before, *Line(Got)));
        const TArray<AFGBuildable *> Now = AFGBuildableSubsystem::Get(Test->World)->GetAllBuildablesRef(); // a copy: taking one down changes the list
        for (AFGBuildable *Each : Now)
            if (IsValid(Each) && !Stood.Contains(Each))
                IFGDismantleInterface::Execute_Dismantle(Each);
    }

    void Refusals()
    {
        const TCHAR *Box = TEXT("StorageContainerMk1"), *Smelter = TEXT("SmelterMk1"), *Press = TEXT("ConstructorMk1"), *PoleName = TEXT("PowerPoleMk1"), *Lift = TEXT("ConveyorLiftMk1");
        const FString Two = Part(TEXT("a"), Box, 0, 0) + TEXT(",") + Part(TEXT("b"), Smelter, 0, 14);
        Refuses(Plan(Part(TEXT("a"), TEXT("Unobtainium"), 0, 0) + TEXT(",") + Part(TEXT("a"), TEXT("ConveyorBeltMk1"), 0, 0)), {TEXT("there is no building \"Unobtainium\""), TEXT("another part with this id"), TEXT("go in \"links\"")});
        Refuses(Plan(Part(TEXT("a"), Smelter, 0, 0) + TEXT(",") + Part(TEXT("b"), Press, 2, 2)), {TEXT("overlaps")});
        Refuses(Plan(Part(TEXT("a"), Press, 0, -11)), {TEXT("the player, who stands there")});
        Refuses(Plan(Part(TEXT("a"), Smelter, 60, 0) + TEXT(",") + Part(TEXT("b"), Smelter, 0, 150)), {TEXT("there is no floor"), TEXT("m from the player")});
        Refuses(Plan(Part(TEXT("a"), Smelter, 0, 0, TEXT(",\"level\":1"))), {TEXT("there is no floor")});
        Refuses(Plan(Part(TEXT("a"), Smelter, 0, 0, TEXT(",\"recipe\":\"IronPlate\"")) + TEXT(",") + Part(TEXT("b"), Box, 0, 14, TEXT(",\"recipe\":\"IronPlate\""))), {TEXT("there is no recipe"), TEXT("takes no recipe")});
        Refuses(Plan(Two, Link(TEXT("belt"), TEXT("a"), TEXT("b"), TEXT(",\"from_port\":\"out9\"")) + TEXT(",") + Link(TEXT("pipe"), TEXT("a"), TEXT("b"))), {TEXT("no belt port \"out9\""), TEXT("has no pipe port")});
        Refuses(Plan(Two, Link(TEXT("belt"), TEXT("a"), TEXT("b"), TEXT(",\"from_port\":\"in1\""))), {TEXT("from an output to an input")});
        Refuses(Plan(Two, Link(TEXT("belt"), TEXT("a"), TEXT("m999999")) + TEXT(",") + Link(TEXT("belt"), TEXT("a"), TEXT("a"))), {TEXT("no part or building \"m999999\""), TEXT("back to where it starts")});
        Refuses(Plan(Two + TEXT(",") + Part(TEXT("c"), Smelter, 8, 14), Link(TEXT("belt"), TEXT("a"), TEXT("b")) + TEXT(",") + Link(TEXT("belt"), TEXT("a"), TEXT("c"))), {TEXT("no free belt port")});
        Refuses(Plan(Part(TEXT("a"), Box, 0, 0) + TEXT(",") + Part(TEXT("b"), Press, 0, 14, TEXT(",\"level\":1")), Link(TEXT("belt"), TEXT("a"), TEXT("b"))), {TEXT("too steep")});
        Refuses(Plan(Part(TEXT("a"), Box, 0, 0) + TEXT(",") + Part(TEXT("b"), Box, 0, 70), Link(TEXT("belt"), TEXT("a"), TEXT("b"))), {TEXT("the most is 56")});
        Refuses(Plan(Two, Link(TEXT("belt"), TEXT("b"), TEXT("a"))), {TEXT("belt from b to a")});
        Refuses(Plan(Two + TEXT(",") + Part(TEXT("c"), Box, 0, 28), Link(TEXT("belt"), TEXT("a"), TEXT("c"))), {TEXT("runs through b")});
        Refuses(Plan(Part(TEXT("a"), PoleName, 0, 0) + TEXT(",") + Part(TEXT("b"), PoleName, 0, 14), Link(TEXT("power"), TEXT("a"), TEXT("b")) + TEXT(",") + Link(TEXT("power"), TEXT("b"), TEXT("a"))),
                {TEXT("power line between them already")});
        Refuses(TEXT("{\"name\":\"nothing\",\"parts\":[]}"), {TEXT("the plan is empty")});
        // Halls, walls and lifts.
        const FString Box8 = Part(TEXT("a"), Box, 0, 0);
        Refuses(Plan(Part(TEXT("l"), Lift, 0, 0)), {TEXT("a lift needs \"up\"")});
        Refuses(Plan(Part(TEXT("l"), Smelter, 0, 0, TEXT(",\"up\":2"))), {TEXT("only a conveyor lift")});
        Refuses(Plan(Box8 + TEXT(",") + Part(TEXT("w"), TEXT("Wall_8x4_01"), 0, 0)), {TEXT("a (Storage Container) overlaps w"), TEXT("to clear it, move one")});
        Refuses(Plan(Two + TEXT(",") + Part(TEXT("w"), TEXT("Wall_8x4_01"), 3, 7), Link(TEXT("belt"), TEXT("a"), TEXT("b"))), {TEXT("runs through w")});
        Refuses(Plan(Part(TEXT("w"), TEXT("Wall_8x4_01"), 0, 0, TEXT(",\"level\":1"))), {TEXT("there is no floor")});
        Refuses(HallPlan(TEXT("\"wide\":1,\"long\":1,\"openings\":[{\"side\":\"near\",\"piece\":2}],\"holes\":[{\"x\":90,\"y\":0,\"level\":0}]")), {TEXT("no wall piece 2 on the near side"), TEXT("no floor of it at x 90.0")});
        Refuses(HallPlan(TEXT("\"wide\":12,\"long\":12,\"storeys\":4")), {TEXT("over 500 pieces")});
        Refuses(HallPlan(TEXT("\"wide\":1,\"long\":1,\"wall\":\"SmelterMk1\",\"floor\":\"Wall_8x4_01\"")), {TEXT("not a wall of 8 by 4 m"), TEXT("not a flat foundation")});
        Untouched(TEXT("a hole for the belt"), [&] {
            const FVibeToolResult Through = Ask(Plan(Two + TEXT(",") + Part(TEXT("w"), TEXT("Wall_Conveyor_8x4_03"), 0, 7), Link(TEXT("belt"), TEXT("a"), TEXT("b")), true));
            Test->Check(!Through.bError, TEXT("a belt goes through a wall that has a hole: ") + Line(Through));
        });
        Revisions();
        Test->SetHands(false);
        Untouched(TEXT("hands off"), [&] { Test->Check(Ask(VibePlan::Example).bError, TEXT("the host can turn building off")); });
        Test->SetHands(true);
        // At a machine, at a belt, and at the last power line.
        for (const int32 Fail : {2, 7, 11})
        {
            VibePlan::FailAt = Fail;
            Untouched(FString::Printf(TEXT("failed at %d"), Fail), [&] {
                const FVibeToolResult Got = Ask(VibePlan::Example);
                Test->Check(Got.bError && Got.Text.Contains(TEXT("everything was removed again")), TEXT("a build that fails says so: ") + Line(Got));
            });
            VibePlan::FailAt = INDEX_NONE;
        }
        Blueprints(); // then BuildPipe
    }

    static FString HallPlan(const FString &Hall, const FString &Parts = FString(), const FString &Links = FString(), int32 X = 0)
    {
        return FString::Printf(TEXT("{\"name\":\"hall\",\"parts\":[%s],\"links\":[%s],\"halls\":[{\"id\":\"h\",\"x\":%d,\"y\":0,%s}]}"), *Parts, *Links, X, *Hall);
    }

    /** Only what changes is sent again, and doing it twice, as a build that is shown first does, is the same as once. */
    void Revisions()
    {
        const TCHAR *Smelter = TEXT("SmelterMk1"), *Box = TEXT("StorageContainerMk1");
        VibePlan::Last.Empty();
        const auto Revise = [](const FString &Rest) { return FString::Printf(TEXT("{\"name\":\"test\",\"revise\":true,\"check_only\":true%s}"), *Rest); };
        Untouched(TEXT("revisions"), [&] {
            Test->Check(Ask(Revise(TEXT(""))).Text.Contains(TEXT("no earlier plan")), TEXT("nothing to revise yet"));
            const FVibeToolResult Bad = Ask(Plan(Part(TEXT("a"), Box, 0, 0) + TEXT(",") + Part(TEXT("b"), Smelter, 0, 2) + TEXT(",") + Part(TEXT("c"), Smelter, 8, 14), Link(TEXT("belt"), TEXT("a"), TEXT("b")) + TEXT(",") + Link(TEXT("belt"), TEXT("b"), TEXT("c")), true));
            Test->Check(Bad.bError && Bad.Text.Contains(TEXT("revise")), TEXT("a bad plan can be revised: ") + Line(Bad));
            const FString Fix = Revise(TEXT(",\"remove\":[\"c\"],\"parts\":[") + Part(TEXT("b"), Smelter, 0, 14) + TEXT("]"));
            const FVibeToolResult Once = Ask(Fix), Twice = Ask(Fix);
            Test->Check(!Once.bError && Once.Text.Contains(TEXT("1 x Smelter")) && Once.Text.Contains(TEXT("1 x Storage Container")) && Once.Text.Contains(TEXT("belt from a to b")) && Once.Text == Twice.Text, TEXT("one part moved, one taken out with its belt: ") + Line(Once));
            const FVibeToolResult Loose = Ask(Revise(TEXT(",\"remove\":[\"belt from a to b\"]")));
            Test->Check(!Loose.bError && !Loose.Text.Contains(TEXT("belt from")), TEXT("a single link taken out: ") + Line(Loose));
        });
        const FString Shown = VibeAgentParts::Line({TEXT("1"), TEXT("blueprint"), Plan(Part(TEXT("a"), Box, 0, 0) + TEXT(",") + Part(TEXT("b"), Box, 0, 14))});
        Test->Check(Shown.Contains(TEXT("parts: 2, links: 0")) && !Shown.Contains(TEXT("{")), TEXT("a plan is one short line: ") + Shown);
    }

    /** Two storeys with a door, and a lift between them that ore has to get up. A ramp beside it. */
    void BuildHall(TFunction<void()> Then)
    {
        const TCHAR *Box = TEXT("StorageContainerMk1");
        const FString Input = HallPlan(TEXT("\"wide\":1,\"long\":4,\"storeys\":2,\"storey_height\":2,\"openings\":[{\"side\":\"near\"}]"),
                                       Part(TEXT("a"), Box, 40, 2) + TEXT(",") + Part(TEXT("up"), TEXT("ConveyorLiftMk1"), 40, 10, TEXT(",\"up\":2")) + TEXT(",") + Part(TEXT("b"), Box, 40, 18, TEXT(",\"level\":2")) + TEXT(",") +
                                           Part(TEXT("r"), TEXT("Ramp_8x4_01"), 56, 0),
                                       Link(TEXT("belt"), TEXT("a"), TEXT("up")) + TEXT(",") + Link(TEXT("belt"), TEXT("up"), TEXT("b")), 40);
        const int32 Before = Standing();
        const TMap<UClass *, int32> Had = Pockets();
        const FVibeToolResult Shown = Ask(Input, EVibeStep::Describe), Built = Ask(Input, EVibeStep::RunShown);
        // 4 parts, 2 belts, 3 floors of 4, and 4 rows of 10 walls.
        if (!Test->Check(!Built.bError && Standing() - Before == 58, FString::Printf(TEXT("a hall: %d pieces (want 58): %s"), Standing() - Before, *Line(Built))))
            return Then();
        AFGBuildable *From = At(Shown.Ghosts[0]), *Lift = At(Shown.Ghosts[1]), *To = At(Shown.Ghosts[2]);
        const FVector Origin = FVector(Shown.Ghosts[0].At) - FVector(200., 0., 0.); // of x 40, y 0: ahead is the world's +X here, and right its +Y
        const auto Hit = [&](const FVector &A, const FVector &B) {
            FHitResult Got;
            return Test->World->LineTraceSingleByObjectType(Got, Origin + A, Origin + B, FCollisionObjectQueryParams(ECC_WorldStatic)) ? Got.ImpactPoint - Origin : FVector(MAX_dbl);
        };
        const FVector Near = Hit(FVector(1000., 330., 600.), FVector(-2000., 330., 600.)), Side = Hit(FVector(1000., 330., 600.), FVector(1000., 2000., 600.));
        Test->Check(FMath::Abs(Near.X + 400.) < 40. && FMath::Abs(Side.Y - 400.) < 40., FString::Printf(TEXT("its walls are on the edge of its floor: %.0f (want -400), %.0f (want 400)"), Near.X, Side.Y));
        const FVector Low = Hit(FVector(-300., 1600., 900.), FVector(-300., 1600., -300.)), High = Hit(FVector(300., 1600., 900.), FVector(300., 1600., -300.));
        Test->Check(FMath::Abs(Low.Z - 50.) < 30. && FMath::Abs(High.Z - 350.) < 30., FString::Printf(TEXT("a ramp goes up ahead: %.0f, then %.0f (want 50, 350)"), Low.Z, High.Z));
        auto *Its = Cast<AFGBuildableConveyorLift>(Lift);
        if (!Test->Check(From && To && Its, TEXT("a lift and two containers stand")))
            return Then();
        VibePlan::FBody Body;
        Body.Class = Its->GetClass();
        Body.Up = 2;
        Test->Check(Its->GetDismantleRefundReturnsMultiplier() == VibePlan::UnitsOf(Body), FString::Printf(TEXT("a lift is paid for as the game refunds it: %d, %d"), VibePlan::UnitsOf(Body), Its->GetDismantleRefundReturnsMultiplier()));
        UClass *Ingot = UFGRecipe::GetProducts(Recipe(TEXT("Smelter/Recipe_IngotIron")))[0].ItemClass;
        CastChecked<AFGBuildableStorage>(From)->GetStorageInventory()->AddStack(FInventoryStack(20, Ingot), true);
        Test->Later(40.f, [this, Self = AsShared(), Ingot, Weak = TWeakObjectPtr<AFGBuildable>(To), Then] {
            auto *End = Cast<AFGBuildableStorage>(Weak.Get());
            const int32 Came = End ? End->GetStorageInventory()->GetNumItems(Ingot) : 0;
            Test->Check(Came == 20, FString::Printf(TEXT("up the lift and into the container above: %d of 20"), Came));
            Then();
        });
    }

    FVibeToolResult Blue(const FString &Input)
    {
        TOptional<FVibeToolResult> Got;
        VibeTools::RunHere({Test->World, Test->Player}, TEXT("blueprint"), Input, EVibeStep::Run, [&Got](FVibeToolResult Result) { Got = MoveTemp(Result); });
        return Got ? *Got : FVibeToolResult::Error(TEXT("(no answer in the same call)"));
    }
    void Unlock(bool bOn)
    {
        FindFProperty<FBoolProperty>(AFGUnlockSubsystem::StaticClass(), TEXT("mIsBlueprintsUnlocked"))->SetPropertyValue_InContainer(AFGUnlockSubsystem::Get(Test->World), bOn);
    }
    /** Saves Input as a blueprint, places it as the game does, takes both away again, and goes on. Links: ends that must be joined in what was placed. */
    void Blueprint(const FString &What, const FString &Input, int32 Parts, int32 Links, FIntVector Tiles, TFunction<void()> Next)
    {
        FVibeToolResult Got;
        Untouched(What, [&] { Got = Blue(Input); });
        const FVibeToolResult Again = Blue(Input);
        Test->Check(!Got.bError && !Got.Blueprint.IsEmpty() && VibeBuild::KnowsBlueprint(Test->World, Got.Blueprint), FString::Printf(TEXT("%s is a blueprint now: %s"), *What, *Line(Got)));
        Test->Check(Again.Blueprint == Got.Blueprint + TEXT(" 2"), FString::Printf(TEXT("the same again is \"%s\", and writes over nothing"), *Again.Blueprint));
        // The game reads its files again before it can place one.
        Test->Later(2.f, [this, Self = AsShared(), What, Parts, Links, Tiles, Name = Got.Blueprint, Other = Again.Blueprint, Next] {
            auto *All = AFGBlueprintSubsystem::Get(Test->World);
            UFGBlueprintDescriptor *Its = All->GetBlueprintDescriptorByNameString(Name);
            const FBlueprintHeader *Header = All->GetHeaderByName(Name);
            if (Test->Check(Its && Header, What + TEXT(" is in the game's list, with its file")))
            {
                Test->Check(Header->Dimensions == Tiles && Header->Cost.Num() > 0, FString::Printf(TEXT("%s is %s tiles, with %d materials (want %s)"), *What, *Header->Dimensions.ToString(), Header->Cost.Num(), *Tiles.ToString()));
                VibePlan::FMade Placed;
                const int32 Before = Standing();
                const FTransform Where(FVibeSelfTest::Base + FVector(60000., 0., 0.));
                All->LoadStoredBlueprint(Its, Where, Placed.Actors);
                int32 Joined = 0, Makes = 0;
                FBox Box(ForceInit);
                for (AFGBuildable *Each : Placed.Actors)
                {
                    Box += Each->GetActorLocation() - Where.GetLocation();
                    TInlineComponentArray<UFGFactoryConnectionComponent *> Belts(Each);
                    for (const auto *Port : Belts)
                        Joined += Port->IsConnected();
                    TInlineComponentArray<UFGPipeConnectionComponentBase *> Pipes(Each);
                    for (const auto *Port : Pipes)
                        Joined += Port->IsConnected();
                    if (const auto *Wire = Cast<AFGBuildableWire>(Each))
                        Joined += 2 * (Wire->GetConnection(0) && Wire->GetConnection(1));
                    if (const auto *Machine = Cast<AFGBuildableManufacturer>(Each))
                        Makes += Machine->GetCurrentRecipe() != nullptr;
                }
                Test->Check(Placed.Actors.Num() == Parts && Joined == Links, FString::Printf(TEXT("%s, placed: %d parts (want %d), %d ends joined (want %d), %d machines with a recipe, from %s to %s"), *What, Placed.Actors.Num(), Parts,
                                                                                             Joined, Links, Makes, *Box.Min.ToCompactString(), *Box.Max.ToCompactString()));
                VibePlan::TakeAway(Test->World, Placed);
                Test->Check(Standing() == Before, FString::Printf(TEXT("and gone again (%d buildings, before %d)"), Standing(), Before));
            }
            for (const FString &Each : {Name, Other})
                if (auto *Old = All->GetBlueprintDescriptorByNameString(Each))
                    Test->Check(All->DeleteBlueprintDescriptor(Old) && !All->DoesBlueprintExist(Each), TEXT("deleted again: ") + Each);
            Next();
        });
    }
    void RefusesBlue(const FString &Input, const TCHAR *Why)
    {
        Untouched(TEXT("no blueprint"), [&] {
            const FVibeToolResult Got = Blue(Input);
            Test->Check(Got.bError && Got.Blueprint.IsEmpty() && Got.Text.Contains(Why), FString::Printf(TEXT("no blueprint (%s): %s"), Why, *Line(Got)));
        });
    }
    void Blueprints()
    {
        const TCHAR *Smelter = TEXT("SmelterMk1"), *Slab = TEXT("Foundation_8x1_01");
        Unlock(false);
        RefusesBlue(VibePlan::Example, TEXT("not unlocked blueprints"));
        Unlock(true);
        Test->SetHands(false);
        RefusesBlue(VibePlan::Example, TEXT("The host has turned off"));
        Test->SetHands(true);
        RefusesBlue(Plan(Part(TEXT("a"), Smelter, 0, 0) + TEXT(",") + Part(TEXT("b"), Smelter, 0, 110)), TEXT("96 m each way"));
        RefusesBlue(Plan(Part(TEXT("a"), Smelter, 0, 0), Link(TEXT("belt"), TEXT("m1"), TEXT("a"))), TEXT("can't be linked to a building that stands"));
        RefusesBlue(Plan(Part(TEXT("a"), Smelter, 0, 0) + TEXT(",") + Part(TEXT("f"), Slab, 20, 0)), TEXT("there is no floor"));
        RefusesBlue(Plan(Part(TEXT("a"), Smelter, 0, 0, TEXT(",\"level\":1"))), TEXT("there is no floor"));
        VibePlan::FailAt = 7;
        RefusesBlue(VibePlan::Example, TEXT("so there is no blueprint"));
        VibePlan::FailAt = INDEX_NONE;
        Untouched(TEXT("a blueprint that is only checked"), [&] {
            const FVibeToolResult Got = Blue(Plan(Part(TEXT("a"), Smelter, 0, 0), FString(), true));
            Test->Check(!Got.bError && Got.Blueprint.IsEmpty(), TEXT("only checked: ") + Line(Got));
        });
        Blueprint(TEXT("the example"), VibePlan::Example, 12, 18, FIntVector(4, 7, 4), [=, this] {
            Blueprint(TEXT("tanks and a pipe"), Plan(Part(TEXT("a"), TEXT("IndustrialTank"), 0, 0) + TEXT(",") + Part(TEXT("b"), TEXT("IndustrialTank"), 0, 24), Link(TEXT("pipe"), TEXT("a"), TEXT("b"))), 3, 4, FIntVector(4, 5, 4), [=, this] {
                Blueprint(TEXT("a smelter on two foundations"), Plan(Part(TEXT("f"), Slab, 0, 0) + TEXT(",") + Part(TEXT("g"), Slab, 0, 8) + TEXT(",") + Part(TEXT("a"), Smelter, 0, 4)), 3, 0, FIntVector(4, 4, 4), [=, this] {
                    // 2 containers, a lift, 2 belts, 12 floors less the one left out, 40 walls less the gap.
                    Blueprint(TEXT("a hall with a lift"),
                              HallPlan(TEXT("\"wide\":1,\"long\":4,\"storeys\":2,\"storey_height\":2,\"openings\":[{\"side\":\"near\"},{\"side\":\"far\",\"level\":3,\"buildable\":\"none\"}],\"holes\":[{\"x\":0,\"y\":24,\"level\":4}]"),
                                       Part(TEXT("a"), TEXT("StorageContainerMk1"), 0, 2) + TEXT(",") + Part(TEXT("up"), TEXT("ConveyorLiftMk1"), 0, 10, TEXT(",\"up\":2")) + TEXT(",") + Part(TEXT("b"), TEXT("StorageContainerMk1"), 0, 18, TEXT(",\"level\":2")),
                                       Link(TEXT("belt"), TEXT("a"), TEXT("up")) + TEXT(",") + Link(TEXT("belt"), TEXT("up"), TEXT("b"))),
                              55, 8, FIntVector(4, 5, 4), [this] { BuildHall([this] { BuildPipe(); }); });
                });
            });
        });
    }

    void BuildPipe()
    {
        const FString Tanks = Plan(Part(TEXT("a"), TEXT("IndustrialTank"), 0, 0) + TEXT(",") + Part(TEXT("b"), TEXT("IndustrialTank"), 0, 24), Link(TEXT("pipe"), TEXT("a"), TEXT("b")));
        const FVibeToolResult Shown = Ask(Tanks, EVibeStep::Describe), Built = Ask(Tanks);
        if (!Test->Check(!Shown.bError && !Built.bError && Shown.Ghosts.Num() == 3, TEXT("two tanks and a pipe: ") + Line(Built)))
            return BuildLine();
        TArray<TWeakObjectPtr<AFGBuildable>> Three;
        for (const FVibeGhost &Ghost : Shown.Ghosts)
            Three.Add(At(Ghost));
        Test->Later(2.f, [Self = AsShared(), Three] {
            TSet<int32> Networks;
            for (const TWeakObjectPtr<AFGBuildable> &Each : Three)
            {
                TInlineComponentArray<UFGPipeConnectionComponent *> Ports(Each.Get());
                for (const UFGPipeConnectionComponent *Port : Ports)
                    if (Port->IsConnected())
                        Networks.Add(Port->GetPipeNetworkID());
                if (!Self->Test->Check(Each.IsValid() && Ports.Num() == 2, TEXT("a tank or a pipe stands where it was shown")))
                    return Self->BuildLine();
            }
            FVibeToolResult Tank;
            VibeTools::RunHere({Self->Test->World, Self->Test->Player}, TEXT("inspect"), FString::Printf(TEXT("{\"id\":\"%s\"}"), *VibeIds::Of(Three[0].Get())), EVibeStep::Run, [&Tank](FVibeToolResult Result) { Tank = MoveTemp(Result); });
            Self->Test->Check(Tank.Text.Contains(TEXT("shared with: ") + VibePlan::NameOf(Three[1]->GetClass())) && Tank.Text.Contains(VibeIds::Of(Three[1].Get())) && Tank.Text.Contains(TEXT("takes 300/min")),
                              TEXT("inspect follows a pipe: ") + Line(Tank));
            Self->Test->Check(Networks.Num() == 1 && !Networks.Contains(INDEX_NONE), FString::Printf(TEXT("the pipe and its tanks are one network (%d)"), Networks.Num()));
            const int32 Before = Self->Standing();
            for (const TWeakObjectPtr<AFGBuildable> &Each : Three)
                IFGDismantleInterface::Execute_Dismantle(Each.Get());
            Self->Test->Later(2.f, [Self, Before] {
                Self->Test->Check(Before - Self->Standing() == 3, TEXT("and are dismantled as if built by hand"));
                Self->BuildLine();
            });
        });
    }

    void BuildLine()
    {
        const FVibeToolResult Shown = Ask(VibePlan::Example, EVibeStep::Describe);
        if (!Test->Check(!Shown.bError && Shown.Ghosts.Num() == 12, TEXT("the example can be built: ") + Line(Shown)))
            return Finish();
        for (AFGBuildable *Each : AFGBuildableSubsystem::Get(Test->World)->GetAllBuildablesRef())
            Old.Add(Each);
        const TMap<UClass *, int32> Had = Pockets();
        Test->Check(Shown.Text.Contains(TEXT("1 x ") + VibePlan::NameOf(Shown.Ghosts[2].Buildable.Get()) + TEXT(" set to make \"") + UFGRecipe::GetRecipeName(Recipe(TEXT("Constructor/Recipe_IronPlate"))).ToString() + TEXT("\"")),
                    TEXT("the question names what a machine will make: ") + Line(Shown));
        // The player turns round before saying yes. It still goes where it was shown. Without a yes to that it would go ahead of them, where no floor is.
        Test->Player->SetControlRotation(FRotator(0., 180., 0.));
        Untouched(TEXT("a plan that was turned down"), [&] {
            const FVibeToolResult Unasked = Ask(VibePlan::Example);
            Test->Check(Unasked.bError && Unasked.Text.Contains(TEXT("there is no floor")), TEXT("doesn't use the place that was shown: ") + Line(Unasked));
            Test->Check(Ask(Plan(Part(TEXT("a"), TEXT("PowerPoleMk1"), 0, 0)), EVibeStep::RunShown).bError, TEXT("nor is one built as shown that never was"));
        });
        const FVibeToolResult Built = Ask(VibePlan::Example, EVibeStep::RunShown);
        Test->Player->SetControlRotation(FRotator::ZeroRotator);
        Ore = Cast<AFGBuildableStorage>(At(Shown.Ghosts[0]));
        Plates = Cast<AFGBuildableStorage>(At(Shown.Ghosts[3]));
        Pole = At(Shown.Ghosts[4]);
        auto *Burner = Cast<AFGBuildableGeneratorFuel>(At(Shown.Ghosts[5]));
        if (!Test->Check(!Built.bError && Ore && Plates && Pole && Burner, TEXT("the example is built where it was shown: ") + Line(Built)))
            return Finish();

        // What was taken is what dismantling gives back, item for item.
        TMap<UClass *, int32> Taken = Had, Back;
        for (const auto &Pair : Pockets())
            Taken.FindOrAdd(Pair.Key) -= Pair.Value;
        for (auto It = Taken.CreateIterator(); It; ++It)
            if (!It->Value)
                It.RemoveCurrent();
        int32 New = 0;
        for (const AFGBuildable *Each : AFGBuildableSubsystem::Get(Test->World)->GetAllBuildablesRef())
            if (IsValid(Each) && !Old.Contains(Each))
            {
                ++New;
                TArray<FInventoryStack> Refund;
                Each->GetDismantleRefundReturns(Refund);
                for (const FInventoryStack &Stack : Refund)
                    Back.FindOrAdd(Stack.Item.GetItemClass()) += Stack.NumItems;
            }
        Test->Check(New == 12, FString::Printf(TEXT("%d new buildings (want 12)"), New));
        for (const auto &Pair : Taken)
            Test->Check(Back.FindRef(Pair.Key) == Pair.Value, FString::Printf(TEXT("%s: %d taken, %d back when dismantled"), *GetNameSafe(Pair.Key), Pair.Value, Back.FindRef(Pair.Key)));
        Test->Check(Taken.Num() > 0 && Taken.Num() == Back.Num(), TEXT("nothing else is taken or given back"));

        // Built once, it is in the way of itself.
        Refuses(VibePlan::Example, {TEXT("which stands there already")});
        // A link to a building that stands.
        const FString Join = Plan(Part(TEXT("more"), TEXT("PowerPoleMk1"), 6, 30), Link(TEXT("power"), VibeIds::Of(Pole), TEXT("more")));
        const FVibeToolResult Asked = Ask(Join, EVibeStep::Describe), Joined = Ask(Join, EVibeStep::RunShown);
        More = Asked.Ghosts.Num() ? At(Asked.Ghosts[0]) : nullptr;
        Test->Check(!Asked.bError && Asked.Text.Contains(VibeIds::Of(Pole) + TEXT(", which stands there already")) && !Asked.Text.Contains(TEXT("separate power circuits")), TEXT("the question names the building it joins on to: ") + Line(Asked));
        Test->Check(!Joined.bError, TEXT("a plan can join on to what stands: ") + Line(Joined));

        // Two poles with a generator of their own, for later. Poles alone are on no circuit.
        const FString Pair = Plan(Part(TEXT("p"), TEXT("PowerPoleMk1"), -8, 40) + TEXT(",") + Part(TEXT("q"), TEXT("PowerPoleMk1"), -8, 48), Link(TEXT("power"), TEXT("p"), TEXT("q")));
        const FVibeToolResult Two = Ask(Pair, EVibeStep::Describe), Poles = Ask(Pair, EVibeStep::RunShown);
        Apart = Two.Ghosts.Num() ? At(Two.Ghosts[0]) : nullptr;
        Test->Check(!Poles.bError && Apart, TEXT("two poles apart from it: ") + Line(Poles));
        if (auto *Other = Apart ? Test->Build<AFGBuildableGeneratorFuel>(Burner->GetClass(), Apart->GetActorLocation() + FVector(0., 0., 2500.)) : nullptr)
            Test->Build<AFGBuildableWire>(LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/PowerLine/Build_PowerLine.Build_PowerLine_C")), Apart->GetActorLocation(), [&](AFGBuildableWire *Wire) {
                Wire->Connect(Apart->FindComponentByClass<UFGCircuitConnectionComponent>(), Other->FindComponentByClass<UFGCircuitConnectionComponent>());
            });

        Ore->GetStorageInventory()->AddStack(FInventoryStack(100, UFGRecipe::GetIngredients(Test->World, Recipe(TEXT("Smelter/Recipe_IngotIron")))[0].ItemClass), true);
        Burner->GetFuelInventory()->AddStackToIndex(Burner->GetFuelInventoryIndex(), FInventoryStack(50, Burner->GetDefaultFuelClasses()[0].LoadSynchronous()), true);
        Wait();
    }

    /** One line, or two by way of a new pole, between two circuits: the player is told. */
    void Circuits()
    {
        if (!Test->Check(IsValid(More) && IsValid(Apart), TEXT("both circuits stand")))
            return;
        const auto Id = [](const AFGBuildable *Of) { return Of->FindComponentByClass<UFGCircuitConnectionComponent>()->GetCircuitID(); };
        Test->Check(Id(More) >= 0 && Id(Apart) >= 0 && Id(Pole) == Id(More) && Id(More) != Id(Apart), FString::Printf(TEXT("they are two circuits: %d and %d, %d"), Id(Pole), Id(More), Id(Apart)));
        const FString One = VibeIds::Of(More), Other = VibeIds::Of(Apart);
        const FVibeToolResult Line1 = Ask(Plan(FString(), Link(TEXT("power"), One, *Other)), EVibeStep::Describe);
        Test->Check(!Line1.bError && Line1.Text.Contains(TEXT("joins 2 separate power circuits")) && Line1.Text.Contains(One + TEXT(", which")) && Line1.Text.Contains(Other + TEXT(", which")),
                    TEXT("a line between two circuits says so, and names both ends: ") + Line(Line1));
        const FVibeToolResult Via = Ask(Plan(Part(TEXT("v"), TEXT("PowerPoleMk1"), -8, 30), Link(TEXT("power"), One, TEXT("v")) + TEXT(",") + Link(TEXT("power"), TEXT("v"), *Other)), EVibeStep::Describe);
        Test->Check(!Via.bError && Via.Text.Contains(TEXT("joins 2 separate power circuits")), TEXT("also by way of a new pole: ") + Line(Via));
    }

    void Wait()
    {
        Test->Later(10.f, [Self = AsShared()] {
            if (!IsValid(Self->Plates) || !IsValid(Self->Pole))
                return Self->Finish();
            const int32 Made = Self->Plates->GetStorageInventory()->GetNumItems(UFGRecipe::GetProducts(Recipe(TEXT("Constructor/Recipe_IronPlate")))[0].ItemClass);
            if (!Made && ++Self->Waited < 15)
                return Self->Wait();
            Self->Circuits();
            FVibeToolResult End;
            VibeTools::RunHere({Self->Test->World, Self->Test->Player}, TEXT("inspect"), FString::Printf(TEXT("{\"id\":\"%s\"}"), *VibeIds::Of(Self->Plates)), EVibeStep::Run, [&End](FVibeToolResult Result) { End = MoveTemp(Result); });
            Self->Test->Check(End.Text.Contains(TEXT("- belt in, from: Constructor")) && End.Text.Contains(TEXT("takes 60/min")) && End.Text.Contains(TEXT("- belt out, to: NOTHING CONNECTED")), TEXT("inspect follows a belt: ") + Line(End));
            Self->Test->Check(Made > 0, FString::Printf(TEXT("ore in at one end, plates out at the other: %d after %d s"), Made, (Self->Waited + 1) * 10));
            const int32 Before = Self->Standing();
            const bool bCan = IFGDismantleInterface::Execute_CanDismantle(Self->Pole);
            if (bCan)
                IFGDismantleInterface::Execute_Dismantle(Self->Pole);
            // The pole, and the four power lines on it.
            Self->Test->Later(2.f, [Self, bCan, Before] {
                const int32 Gone = Before - Self->Standing();
                Self->Test->Check(bCan && Gone == 5, FString::Printf(TEXT("a pole is dismantled as one built by hand, with its lines: %d gone (want 5)"), Gone));
                Self->Finish();
            });
        });
    }

    void Finish()
    {
        VibePlan::FailAt = INDEX_NONE;
        Test->SetHands(true);
        Test->Character->GetInventory()->Empty();
        Test->Character->SetActorLocation(FVibeSelfTest::Base);
        Next();
    }
};

void SelfTestBuild(const TSharedRef<FVibeSelfTest> &Test, TFunction<void()> Next) { MakeShared<FVibeBuildTest>(Test, MoveTemp(Next))->Start(); }
