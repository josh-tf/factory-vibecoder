// The tools part's checks: every tool that runs on the server, on real buildings, and what the server refuses. look needs a screen, so it is
// only checked to fail cleanly. A constructor on a wired burner, one alone, a container and two signs, in this part's corner of the sky.
#include "Buildables/FGBuildableGeneratorFuel.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Buildables/FGBuildableStorage.h"
#include "Buildables/FGBuildableWidgetSign.h"
#include "Buildables/FGBuildableWire.h"
#include "FGCircuitConnectionComponent.h"
#include "FGMapManager.h"
#include "FGUnlockSubsystem.h"
#include "VibeMods.h"

struct FVibeToolsTest : public TSharedFromThis<FVibeToolsTest>
{
    TSharedRef<FVibeSelfTest> Test;
    TFunction<void()> Next;
    AFGBuildableManufacturer *Maker = nullptr, *Alone = nullptr;
    AFGBuildableGeneratorFuel *Burner = nullptr;
    AFGBuildableStorage *Box = nullptr;
    AFGBuildableWidgetSign *Square = nullptr, *Large = nullptr;
    AFGBuildableWire *Wire = nullptr;
    TSubclassOf<UFGRecipe> Plate, Rod;
    TSubclassOf<UFGItemDescriptor> Ingot;

    FVibeToolsTest(const TSharedRef<FVibeSelfTest> &On, TFunction<void()> Then) : Test(On), Next(MoveTemp(Then)) {}

    template <typename T> static UClass *Game(const TCHAR *Path) { return LoadClass<T>(nullptr, *FString::Printf(TEXT("/Game/FactoryGame/%s.%s_C"), Path, *FPaths::GetBaseFilename(Path))); }

    FVibeToolResult Ask(const FString &Name, const FString &Input = TEXT("{}"), EVibeStep Step = EVibeStep::Run)
    {
        TOptional<FVibeToolResult> Got;
        VibeTools::RunHere({Test->World, Test->Player}, Name, Input, Step, [&Got](FVibeToolResult Result) { Got = MoveTemp(Result); });
        return Got ? *Got : FVibeToolResult::Error(TEXT("(no answer in the same call)"));
    }
    /** Works, and says all of Parts. */
    void Says(const FString &Name, const FString &Input, std::initializer_list<FString> Parts, EVibeStep Step = EVibeStep::Run)
    {
        const FVibeToolResult Got = Ask(Name, Input, Step);
        bool bAll = !Got.bError && !Got.Text.IsEmpty();
        for (const FString &Part : Parts)
            bAll &= Got.Text.Contains(Part, ESearchCase::CaseSensitive);
        Test->Check(bAll, FString::Printf(TEXT("%s %s: %s"), *Name, *Input, *Got.Text.Left(700).Replace(TEXT("\n"), TEXT(" / "))));
    }
    /** Both steps refuse it, and say why. */
    void Refuses(const FString &Name, const FString &Input, const FString &Why)
    {
        for (const EVibeStep Step : {EVibeStep::Describe, EVibeStep::Run})
        {
            const FVibeToolResult Got = Ask(Name, Input, Step);
            Test->Check(Got.bError && Got.Text.Contains(Why), FString::Printf(TEXT("refuses %s %s: %s"), *Name, *Input, *Got.Text.Left(300)));
        }
    }
    static FString With(const AActor *Building, const TCHAR *Rest) { return FString::Printf(TEXT("{\"id\":\"%s\"%s}"), *VibeIds::Of(Building), Rest); }
    int32 InPockets(TSubclassOf<UFGItemDescriptor> Item) const { return Test->Character->GetInventory()->GetNumItems(Item); }

    bool BuildAll()
    {
        const auto At = [](double X, double Y) { return FVibeSelfTest::Base + FVector(X, Y, 0.); };
        Plate = Game<UFGRecipe>(TEXT("Recipes/Constructor/Recipe_IronPlate"));
        Rod = Game<UFGRecipe>(TEXT("Recipes/Constructor/Recipe_IronRod"));
        UClass *Constructor = Game<AFGBuildable>(TEXT("Buildable/Factory/ConstructorMk1/Build_ConstructorMk1"));
        Maker = Test->Build<AFGBuildableManufacturer>(Constructor, At(1500., 0.));
        Alone = Test->Build<AFGBuildableManufacturer>(Constructor, At(1500., 1500.));
        Burner = Test->Build<AFGBuildableGeneratorFuel>(Game<AFGBuildable>(TEXT("Buildable/Factory/GeneratorBiomass/Build_GeneratorBiomass_Automated")), At(1500., -1500.));
        Box = Test->Build<AFGBuildableStorage>(Game<AFGBuildable>(TEXT("Buildable/Factory/StorageContainerMk1/Build_StorageContainerMk1")), At(0., 1500.));
        Square = Test->Build<AFGBuildableWidgetSign>(Game<AFGBuildable>(TEXT("Buildable/Factory/SignDigital/Build_StandaloneWidgetSign_Square")), At(0., -1500.));
        Large = Test->Build<AFGBuildableWidgetSign>(Game<AFGBuildable>(TEXT("Buildable/Factory/SignDigital/Build_StandaloneWidgetSign_Large")), At(-1500., -1500.));
        if (!Test->Check(Plate && Rod && Maker && Alone && Burner && Box && Square && Large, TEXT("something to look at")))
            return false;
        Ingot = UFGRecipe::GetIngredients(Test->World, Plate)[0].ItemClass;
        Wire = Test->Build<AFGBuildableWire>(Game<AFGBuildable>(TEXT("Buildable/Factory/PowerLine/Build_PowerLine")), Maker->GetActorLocation(), [this](AFGBuildableWire *Built) {
            Built->Connect(Maker->FindComponentByClass<UFGCircuitConnectionComponent>(), Burner->FindComponentByClass<UFGCircuitConnectionComponent>());
        });
        // A new game has next to nothing unlocked.
        auto *Recipes = AFGRecipeManager::Get(Test->World);
        Recipes->AddAvailableRecipes({Plate, Rod, Game<UFGRecipe>(TEXT("Recipes/Buildings/Recipe_ConstructorMk1"))});
        Burner->GetFuelInventory()->AddStackToIndex(Burner->GetFuelInventoryIndex(), FInventoryStack(50, Burner->GetDefaultFuelClasses()[0].LoadSynchronous()), true);
        Box->GetStorageInventory()->AddStack(FInventoryStack(123, Ingot), true);
        return true;
    }

    void Ids()
    {
        const FString Id = VibeIds::Of(Maker);
        Test->Check(Id == VibeIds::Of(Maker) && Id != VibeIds::Of(Alone) && VibeIds::Find(Test->World, Id) == Maker, FString::Printf(TEXT("an id stays the same: %s"), *Id));
        bool bNone = true;
        for (const TCHAR *Bad : {TEXT(""), TEXT("m"), TEXT("m0"), TEXT("m-1"), TEXT("m99999999"), TEXT("m999999999999"), TEXT("m1x"), TEXT("M1"), TEXT("1"), TEXT("none")})
            bNone &= VibeIds::Find(Test->World, Bad) == nullptr;
        Test->Check(bNone && !VibeIds::Find(nullptr, Id), TEXT("a bad id finds nothing"));
        AFGBuildable *Gone = Test->Build<AFGBuildable>(Box->GetClass(), FVibeSelfTest::Base + FVector(-1500., 1500., 0.));
        const FString Old = VibeIds::Of(Gone);
        if (Gone)
            Gone->Destroy();
        Test->Check(!VibeIds::Find(Test->World, Old), TEXT("the id of a building that is gone finds nothing"));
    }

    void Eyes()
    {
        const FString Kind = Maker->mDisplayName.ToString(), Item = UFGItemDescriptor::GetItemName(Ingot).ToString(), Made = UFGRecipe::GetRecipeName(Plate).ToString();
        Says(TEXT("nearby"), TEXT("{}"), {VibeIds::Of(Maker), VibeIds::Of(Box), VibeIds::Of(Large), TEXT("2 x ") + Kind});
        Says(TEXT("nearby"), TEXT("{\"name\":\"sign\",\"limit\":1}"), {TEXT("The nearest 1:"), TEXT("says \"")});
        Says(TEXT("storage"), TEXT("{}"), {TEXT("123 ") + Item, VibeIds::Of(Box), TEXT("Dimensional Depot: none built")});
        Says(TEXT("storage"), TEXT("{\"item\":\"no such thing\"}"), {TEXT("none of that item")});
        Test->Character->GetInventory()->AddStack(FInventoryStack(7, Ingot), true);
        Says(TEXT("player"), TEXT("{}"), {TEXT("x 0.0, y 0.0, z 600.0"), TEXT("7 ") + Item, TEXT("Space Elevator:"), TEXT("Milestone")});
        // Three ingots make two plates in six seconds.
        Says(TEXT("recipes"), FString::Printf(TEXT("{\"item\":\"%s\"}"), *Made), {TEXT("\"") + Made + TEXT("\""), TEXT("(30/min)"), TEXT("(20/min)"), Kind});
        Says(TEXT("recipes"), FString::Printf(TEXT("{\"item\":\"%s\",\"find\":\"uses\"}"), *Item), {TEXT("\"") + Made + TEXT("\"")});
        Says(TEXT("recipes"), TEXT("{\"item\":\"no such thing\"}"), {TEXT("No unlocked recipe makes")});
        Says(TEXT("machines"), With(Alone, TEXT("")), {VibeIds::Of(Alone), TEXT("not connected to power")});
        Says(TEXT("machines"), TEXT("{\"status\":\"no_power\",\"within\":100}"), {VibeIds::Of(Alone)});
        Test->Check(Ask(TEXT("machines"), With(Box, TEXT(""))).bError && Ask(TEXT("machines"), TEXT("{\"id\":\"m99999999\"}")).bError, TEXT("machines refuses a container and an unknown id"));
        TOptional<FVibeToolResult> Picture;
        VibeTools::Call(Test->World, TEXT("look"), TEXT("{}"), EVibeStep::Run, [&Picture](FVibeToolResult Result) { Picture = MoveTemp(Result); });
        Test->Check(Picture && Picture->bError && Picture->Jpeg.IsEmpty(), TEXT("look fails cleanly without a screen"));
    }

    /** What stands alone, what the player points at, and the sums. Belts between machines are in the build part. */
    /** The No Power setting: nothing lacks power, and the AI is told. */
    void NoPower()
    {
        auto *State = Test->World->GetGameState<AFGGameState>();
        State->SetCheatNoPower(true);
        const FString Seen = Ask(TEXT("machines"), With(Alone, TEXT(""))).Text;
        Test->Check(Seen.Contains(VibeIds::Of(Alone)) && !Seen.Contains(TEXT("power (")) && !Seen.Contains(TEXT("not connected to power")), TEXT("with No Power on a machine alone lacks no power: ") + Seen.Left(300));
        Says(TEXT("power"), TEXT("{}"), {TEXT("No Power setting is on")});
        State->SetCheatNoPower(false);
        Test->Check(!Ask(TEXT("power")).Text.Contains(TEXT("No Power setting")), TEXT("and nothing of it with the setting off"));
    }

    /** What it knows of the game's things and of other mods. The test server has our other mods: without them this fails. */
    void Mods()
    {
        for (const TCHAR *Word : {TEXT("Constructor"), TEXT("ConstructorMk1")})
            Says(TEXT("about"), FString::Printf(TEXT("{\"name\":\"%s\"}"), Word), {Maker->mDisplayName.ToString() + TEXT(": a building, the game's own"), TEXT("- cost: "), TEXT("- in a plan (metres, turn 0): ConstructorMk1")});
        Says(TEXT("about"), TEXT("{\"name\":\"iron ingot\"}"), {UFGItemDescriptor::GetItemName(Ingot).ToString() + TEXT(": an item, the game's own. Used for"), TEXT("in a stack")});
        Says(TEXT("about"), TEXT("{\"name\":\"qqzzxx\"}"), {TEXT("Nothing in this game")});
        Test->Check(Ask(TEXT("about"), TEXT("{\"mod\":\"qqzzxx\"}")).Text.Contains(TEXT("There is no mod")), TEXT("about refuses an unknown mod"));
        double Longest = 0.;
        Test->Check(!Ask(TEXT("inspect"), With(Maker, TEXT(""))).Text.Contains(TEXT("from the mod")) && !VibeTools::ModOf(Maker->GetClass()), TEXT("a building of the game is no mod's"));

        for (const VibeMods::FNote &Note : VibeMods::Notes)
        {
            const VibeTools::FMod *Mod = VibeTools::Mods().FindByPredicate([&](const VibeTools::FMod &Each) { return Each.Id == Note.Mod; });
            if (!Test->Check(Mod && !Mod->Info.IsEmpty() && Mod->Use == Note.Says, FString::Printf(TEXT("%s is loaded, with its note"), Note.Mod)))
                continue;
            Says(TEXT("about"), TEXT("{}"), {Mod->Name + TEXT(": ") + Mod->Info.Left(40)});
            Says(TEXT("about"), FString::Printf(TEXT("{\"mod\":\"%s\"}"), *Mod->Name), {TEXT("How it works: "), TEXT("It adds ")});
        }
        // In the player's words, and what they have to find.
        const TCHAR *const Asked[][2] = {
            {TEXT("item input teleporter"), TEXT("Item (In): a building, from the mod ")}, {TEXT("teleporter item output"), TEXT("Item (Out): a building, from the mod ")},
            {TEXT("Item (In)"), TEXT("Item (In): a building, from the mod ")},             {TEXT("fluid teleporter input"), TEXT("Fluid (In): a building, from the mod ")},
            {TEXT("teleporter hub"), TEXT("Teleporter Hub: a building, from the mod ")},   {TEXT("hyperconstructor"), TEXT("from the mod Hypermachines")},
            {TEXT("hyperbelt mk.3"), TEXT("from the mod Hyperbelt")},                      {TEXT("depot port"), TEXT("from the mod Hyperdepot")},
            {TEXT("train console"), TEXT("from the mod Hypertrains")},                     {TEXT("item spawner"), TEXT("from the mod Hyperspawner")},
            {TEXT("inline monitor"), TEXT("from the mod Hypermonitors")},                  {TEXT("fluid silo"), TEXT("from the mod Hyperstorage")},
        };
        for (const auto &Each : Asked)
        {
            const double Began = FPlatformTime::Seconds();
            Ask(TEXT("about"), FString::Printf(TEXT("{\"name\":\"%s\"}"), Each[0]));
            Longest = FMath::Max(Longest, FPlatformTime::Seconds() - Began);
            Says(TEXT("about"), FString::Printf(TEXT("{\"name\":\"%s\"}"), Each[0]), {Each[1], TEXT("- how that mod works: "), TEXT("- in a plan")});
        }
        Test->Check(Longest < .1, FString::Printf(TEXT("looking a thing up takes the server %.0f ms at most (want under 100)"), Longest * 1000.));

        UClass *In = LoadClass<AFGBuildable>(nullptr, TEXT("/Script/TeleportLogistics.TeleportLogisticsItemInput"));
        auto *Port = In ? Test->Build<AFGBuildable>(In, FVibeSelfTest::Base + FVector(2500., 0., 0.)) : nullptr;
        if (!Test->Check(Port != nullptr, TEXT("a teleporter to look at")))
            return;
        Says(TEXT("inspect"), With(Port, TEXT("")), {TEXT("Item (In) ") + VibeIds::Of(Port) + TEXT(" ["), TEXT("it is from the mod "), TEXT("how that mod works: "), TEXT("route \""), TEXT("- belt in, from: ")});
        for (const TCHAR *Word : {TEXT("item input teleporter"), TEXT("teleport"), TEXT("Item (In)")})
            Says(TEXT("nearby"), FString::Printf(TEXT("{\"name\":\"%s\"}"), Word), {VibeIds::Of(Port)});
        // Both ends of a route, set as Teleport Logistics' own window leaves them.
        UClass *Out = LoadClass<AFGBuildable>(nullptr, TEXT("/Script/TeleportLogistics.TeleportLogisticsItemOutput"));
        auto *End = Out ? Test->Build<AFGBuildable>(Out, FVibeSelfTest::Base + FVector(2500., -1500., 0.)) : nullptr;
        const auto *Path = FindFProperty<FTextProperty>(In, TEXT("RoutePath"));
        if (Test->Check(End && Path, TEXT("its other end")))
        {
            for (AFGBuildable *Each : {Port, End})
                Path->SetPropertyValue_InContainer(Each, INVTEXT("Default / plates"));
            Says(TEXT("inspect"), With(Port, TEXT("")), {TEXT("route \"Default / plates\""), TEXT("- also on route \"Default / plates\": Item (Out) ") + VibeIds::Of(End)});
            End->Destroy();
        }
        Port->Destroy();
    }

    void Closer()
    {
        const FString Item = UFGItemDescriptor::GetItemName(Ingot).ToString(), Made = UFGRecipe::GetRecipeName(Plate).ToString();
        Says(TEXT("inspect"), With(Box, TEXT("")), {VibeIds::Of(Box), TEXT("123 ") + Item, TEXT("slots used"), TEXT("- belt in, from: NOTHING CONNECTED"), TEXT("- belt out, to: NOTHING CONNECTED")});
        Says(TEXT("inspect"), With(Maker, TEXT("")), {VibeIds::Of(Maker), TEXT("clock 100%"), TEXT("- belt in, from: ")});
        Says(TEXT("inspect"), With(Large, TEXT("")), {TEXT("; says \"")});
        Test->Check(Ask(TEXT("inspect"), TEXT("{\"id\":\"m99999999\"}")).bError, TEXT("inspect refuses an unknown id"));

        auto *Unlocks = AFGUnlockSubsystem::Get(Test->World);
        FScannableResourcePair Iron;
        Iron.ResourceDescriptor = Game<UFGResourceDescriptor>(TEXT("Resource/RawResources/OreIron/Desc_OreIron"));
        Iron.ResourceNodeType = EResourceNodeType::Node;
        if (!Unlocks->GetScannableResources().Contains(Iron.ResourceDescriptor))
            Unlocks->UnlockScannableResource(Iron);
        const FString Ore = UFGItemDescriptor::GetItemName(Iron.ResourceDescriptor).ToString();
        Says(TEXT("resource_nodes"), FString::Printf(TEXT("{\"resource\":\"%s\",\"limit\":3}"), *Ore), {TEXT("the nearest 3"), Ore + TEXT(" node, "), TEXT("free; at x "), TEXT(" of the player")});
        Says(TEXT("resource_nodes"), TEXT("{\"resource\":\"uranium\"}"), {TEXT("No node fits that"), Ore});

        // 30 plates take 45 ingots: a machine and a half of each.
        AFGRecipeManager::Get(Test->World)->AddAvailableRecipes({Game<UFGRecipe>(TEXT("Recipes/Smelter/Recipe_IngotIron")), Game<UFGRecipe>(TEXT("Recipes/Buildings/Recipe_SmelterBasicMk1"))});
        Says(TEXT("plan_production"), FString::Printf(TEXT("{\"item\":\"%s\",\"per_minute\":30}"), *Made),
             {TEXT("Raw materials: 45 ") + Ore + TEXT("/min"), TEXT("- 2 x "), TEXT("each at 75% clock: 45 ") + Item + TEXT("/min -> 30 ") + Made + TEXT("/min"), TEXT("Power for these machines: ")});
        Test->Check(Ask(TEXT("plan_production"), TEXT("{\"item\":\"no such thing\",\"per_minute\":1}")).bError && Ask(TEXT("plan_production"), FString::Printf(TEXT("{\"item\":\"%s\",\"per_minute\":1,\"recipes\":\"Nope\"}"), *Made)).bError,
                    TEXT("no plan for an unknown item or recipe"));
    }

    /** On a server, where no camera follows the player. */
    void Pointing(TFunction<void()> Then)
    {
        const FVector Eye = Test->Character->GetActorLocation() + FVector(0., 0., Test->Character->BaseEyeHeight);
        Test->Player->SetControlRotation((Box->GetActorLocation() + FVector(0., 0., 150.) - Eye).Rotation());
        Test->Later(.5f, [Self = AsShared(), Then] {
            Self->Says(TEXT("inspect"), TEXT("{}"), {TEXT("The player points at "), VibeIds::Of(Self->Box)});
            Self->Test->Player->SetControlRotation(FRotator(80., 0., 0.));
            Self->Test->Later(.5f, [Self, Then] {
                Self->Says(TEXT("inspect"), TEXT("{}"), {TEXT("the sky")});
                Self->Test->Player->SetControlRotation(FRotator::ZeroRotator);
                Then();
            });
        });
    }

    /** One yes for two machines: both or neither. */
    void Several()
    {
        const auto Both = [](const AActor *A, const AActor *B, const TCHAR *Rest) { return FString::Printf(TEXT("{\"id\":\"%s, %s\"%s}"), *VibeIds::Of(A), *VibeIds::Of(B), Rest); };
        const FString Off = Both(Maker, Alone, TEXT(",\"running\":false"));
        Refuses(TEXT("set_running"), Both(Maker, Box, TEXT(",\"running\":false")), TEXT("Nothing was changed"));
        Refuses(TEXT("set_running"), Both(Maker, Maker, TEXT(",\"running\":false")), TEXT("each of them once"));
        Says(TEXT("set_running"), Off, {VibeIds::Of(Maker), VibeIds::Of(Alone)}, EVibeStep::Describe);
        Test->Check(!Maker->IsProductionPaused() && !Alone->IsProductionPaused(), TEXT("so far neither is on standby"));
        Says(TEXT("set_running"), Off, {TEXT("2 buildings"), VibeIds::Of(Maker), VibeIds::Of(Alone)});
        Test->Check(Maker->IsProductionPaused() && Alone->IsProductionPaused(), TEXT("both are on standby"));
        Says(TEXT("set_running"), Both(Maker, Alone, TEXT(",\"running\":true")), {TEXT("Switched on")});
        Test->Check(!Maker->IsProductionPaused() && !Alone->IsProductionPaused(), TEXT("and both on again"));
    }

    void Recipe()
    {
        UFGInventoryComponent *Pockets = Test->Character->GetInventory();
        const FString ToPlate = With(Maker, *FString::Printf(TEXT(",\"recipe\":\"%s\""), *UFGRecipe::GetRecipeName(Plate).ToString()));
        const FString ToRod = With(Maker, *FString::Printf(TEXT(",\"recipe\":\"%s\""), *UFGRecipe::GetRecipeName(Rod).ToString()));
        Says(TEXT("set_recipe"), ToPlate, {TEXT("Change ")}, EVibeStep::Describe);
        Test->Check(!Maker->GetCurrentRecipe(), TEXT("describing a recipe change changes nothing"));
        Says(TEXT("set_recipe"), ToPlate, {TEXT("Changed ")});
        Test->Check(Maker->GetCurrentRecipe() == Plate, TEXT("the recipe is set"));
        Refuses(TEXT("set_recipe"), ToPlate, TEXT("already makes"));

        Maker->GetInputInventory()->AddStackToIndex(0, FInventoryStack(20, Ingot), true);
        const int32 Inside = Maker->GetInputInventory()->GetNumItems(Ingot), Before = InPockets(Ingot);
        Pockets->Empty();
        for (int32 Slot = 0; Slot < Pockets->GetSizeLinear(); ++Slot)
            Pockets->AddStackToIndex(Slot, FInventoryStack(1, UFGRecipe::GetProducts(Plate)[0].ItemClass), true);
        Refuses(TEXT("set_recipe"), ToRod, TEXT("no room"));
        Test->Check(Maker->GetCurrentRecipe() == Plate && Maker->GetInputInventory()->GetNumItems(Ingot) == Inside, TEXT("a refused change leaves the machine alone"));
        Pockets->Empty();
        Says(TEXT("set_recipe"), ToRod, {FString::FromInt(Inside)}, EVibeStep::Describe);
        Test->Check(InPockets(Ingot) == 0, TEXT("describing it moves nothing"));
        Says(TEXT("set_recipe"), ToRod, {FString::FromInt(Inside)});
        Test->Check(Maker->GetCurrentRecipe() == Rod && Inside > 0 && InPockets(Ingot) == Inside && !Maker->GetInputInventory()->GetNumItems(Ingot),
                    FString::Printf(TEXT("%d ingots came back from the machine (want %d; %d before)"), InPockets(Ingot), Inside, Before));

        const TSubclassOf<UFGRecipe> Locked = Game<UFGRecipe>(TEXT("Recipes/Constructor/Recipe_Quickwire"));
        Test->Check(Locked && !AFGRecipeManager::Get(Test->World)->IsRecipeAvailable(Locked), TEXT("quickwire is locked in a new game"));
        Refuses(TEXT("set_recipe"), With(Maker, TEXT(",\"recipe\":\"Recipe_Quickwire_C\"")), TEXT("no unlocked recipe"));
        Refuses(TEXT("set_recipe"), With(Maker, TEXT(",\"recipe\":\"Recipe_ConstructorMk1_C\"")), TEXT("no unlocked recipe")); // unlocked, but for the build gun
        Refuses(TEXT("set_recipe"), With(Box, TEXT(",\"recipe\":\"Iron Rod\"")), TEXT("is not a machine"));
        Refuses(TEXT("set_recipe"), TEXT("{\"id\":\"m99999999\",\"recipe\":\"Iron Rod\"}"), TEXT("There is no building"));
    }

    void Clock()
    {
        auto *Unlocks = AFGUnlockSubsystem::Get(Test->World);
        if (!Unlocks->GetIsBuildingOverclockUnlocked())
            Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":50")), TEXT("not unlocked"));
        Unlocks->UnlockBuildOverclock();
        Says(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":50")), {TEXT("100%"), TEXT("50%")}, EVibeStep::Describe);
        Test->Check(FMath::IsNearlyEqual(Maker->GetPendingPotential(), 1.f), TEXT("describing a clock change changes nothing"));
        Says(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":50")), {TEXT("50%")});
        Test->Check(FMath::IsNearlyEqual(Maker->GetPendingPotential(), .5f), TEXT("the clock is set"));
        Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":50")), TEXT("already"));
        Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":150")), TEXT("power shards"));
        Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":1e9")), TEXT("at most"));
        Refuses(TEXT("set_clock"), With(Box, TEXT(",\"percent\":50")), TEXT("no clock speed"));
        UClass *Shard = Game<UFGItemDescriptor>(TEXT("Resource/Environment/Crystal/Desc_CrystalShard"));
        UFGInventoryComponent *Shards = Maker->GetPotentialInventory();
        for (int32 Slot = 0; Shards && Slot < Shards->GetSizeLinear() && !Shards->GetNumItems(Shard); ++Slot)
            if (Shards->IsItemAllowed(Shard, Slot))
                Shards->AddStackToIndex(Slot, FInventoryStack(1, Shard), true);
        Says(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":150")), {TEXT("150%")});
        Test->Check(FMath::IsNearlyEqual(Maker->GetPendingPotential(), 1.5f), TEXT("one shard allows 150%"));
        Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":151")), TEXT("power shards"));
        Says(TEXT("set_clock"), With(Burner, TEXT(",\"percent\":50")), {TEXT("MW")}, EVibeStep::Describe);
    }

    void Standby()
    {
        Says(TEXT("set_running"), With(Maker, TEXT(",\"running\":false")), {TEXT("standby")}, EVibeStep::Describe);
        Test->Check(!Maker->IsProductionPaused(), TEXT("describing standby changes nothing"));
        Says(TEXT("set_running"), With(Maker, TEXT(",\"running\":false")), {TEXT("standby")});
        Test->Check(Maker->IsProductionPaused(), TEXT("it is on standby"));
        Says(TEXT("machines"), TEXT("{\"status\":\"paused\"}"), {VibeIds::Of(Maker), TEXT("put on standby")});
        Refuses(TEXT("set_running"), With(Maker, TEXT(",\"running\":false")), TEXT("already on standby"));
        Refuses(TEXT("set_running"), With(Box, TEXT(",\"running\":false")), TEXT("no standby button"));
        Says(TEXT("set_running"), With(Maker, TEXT(",\"running\":true")), {TEXT("Switched on")});
        Test->Check(!Maker->IsProductionPaused(), TEXT("and on again"));
    }

    static FString SignText(const AFGBuildableWidgetSign *Sign, FString *Layout = nullptr)
    {
        FPrefabSignData Data;
        Sign->GetSignPrefabData(Data);
        if (Layout)
            *Layout = Data.PrefabLayout.ToString();
        return Data.TextElementData.FindRef(TEXT("Name"));
    }

    void Signs()
    {
        for (const AFGBuildableWidgetSign *Sign : {Square, Large})
        {
            FString Before, After;
            const FString Was = SignText(Sign, &Before);
            Says(TEXT("set_sign"), With(Sign, TEXT(",\"text\":\"Iron\\n\\u0007 \\\"hub\\\"\"")), {TEXT("\"hub\"")}, EVibeStep::Describe);
            Test->Check(SignText(Sign) == Was, TEXT("describing a sign changes nothing"));
            Says(TEXT("set_sign"), With(Sign, TEXT(",\"text\":\"Iron\\n\\u0007 \\\"hub\\\"\"")), {TEXT("\"hub\"")});
            const FString Now = SignText(Sign, &After);
            Test->Check(Now.StartsWith(TEXT("Iron")) && Now.EndsWith(TEXT("\"hub\"")) && !Now.Contains(TEXT("\n")) && !Now.Contains(TEXT("\x07")), FString::Printf(TEXT("the sign says: %s"), *Now));
            Test->Check(!After.IsEmpty() && !After.Contains(TEXT("BPW_Sign1x1_0")), FString::Printf(TEXT("its layout shows text: %s, was %s"), *After, *Before));
            Says(TEXT("nearby"), TEXT("{\"name\":\"sign\"}"), {Now});
        }
        Refuses(TEXT("set_sign"), With(Large, *FString::Printf(TEXT(",\"text\":\"%s\""), *FString::ChrN(257, 'a'))), TEXT("256"));
        Refuses(TEXT("set_sign"), With(Box, TEXT(",\"text\":\"a\"")), TEXT("is not a sign"));
    }

    void Markers()
    {
        auto *Map = AFGMapManager::Get(Test->World);
        const int32 Before = Map->GetNumMapMarkers();
        Says(TEXT("ping_map"), With(Box, TEXT(",\"name\":\"Self-test box\"")), {TEXT("Self-test box"), VibeIds::Of(Box)}, EVibeStep::Describe);
        Test->Check(Map->GetNumMapMarkers() == Before, TEXT("describing a marker adds none"));
        Says(TEXT("ping_map"), With(Box, TEXT(",\"name\":\"Self-test box\"")), {TEXT("Self-test box")});
        Says(TEXT("ping_map"), TEXT("{\"name\":\"Self-test place\",\"x\":100,\"y\":-200.5}"), {TEXT("x 100.0, y -200.5, z 600.0")});
        TArray<FMapMarker> All;
        Map->GetMapMarkers(All);
        int32 Right = 0;
        for (const FMapMarker &Each : All)
            if (Each.Name.StartsWith(TEXT("Self-test ")))
            {
                Right += Each.Location.Equals(Each.Name.EndsWith(TEXT("box")) ? Box->GetActorLocation() : FVector(10000., -20050., 60000.), 2.);
                Map->Authority_RemoveMapMarkerByID(Each.MarkerGUID);
            }
        Test->Check(Right == 2 && All.Num() == Before + 2, FString::Printf(TEXT("%d markers in the right place (want 2), %d in all"), Right, All.Num()));
        Test->Check(Map->GetNumMapMarkers() == Before, TEXT("and removed again"));
        Refuses(TEXT("ping_map"), TEXT("{\"name\":\"a\"}"), TEXT("Say where"));
        Refuses(TEXT("ping_map"), TEXT("{\"name\":\"a\",\"x\":1}"), TEXT("Say where"));
        Refuses(TEXT("ping_map"), TEXT("{\"name\":\" \",\"x\":1,\"y\":1}"), TEXT("needs a name"));
        Refuses(TEXT("ping_map"), TEXT("{\"name\":\"a\",\"x\":1e9,\"y\":1}"), TEXT("at most"));
        Refuses(TEXT("ping_map"), With(Box, TEXT(",\"name\":\"a\",\"x\":1,\"y\":1")), TEXT("not both"));
    }

    /** No hand reaches farther than building does. */
    void TooFar()
    {
        const FString Was = SignText(Large);
        Test->Character->SetActorLocation(FVibeSelfTest::Base + FVector(13000., 0., 0.));
        Refuses(TEXT("set_recipe"), With(Maker, TEXT(",\"recipe\":\"Iron Plate\"")), TEXT("the most is 100 m"));
        Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":20")), TEXT("the most is 100 m"));
        Refuses(TEXT("set_running"), With(Maker, TEXT(",\"running\":false")), TEXT("the most is 100 m"));
        Refuses(TEXT("set_sign"), With(Large, TEXT(",\"text\":\"far\"")), TEXT("the most is 100 m"));
        Test->Check(Maker->GetCurrentRecipe() == Rod && !Maker->IsProductionPaused() && SignText(Large) == Was, TEXT("nothing far away was changed"));
        Says(TEXT("ping_map"), With(Box, TEXT(",\"name\":\"far\"")), {VibeIds::Of(Box)}, EVibeStep::Describe);
        Test->Character->SetActorLocation(FVibeSelfTest::Base);
    }

    void HandsOff()
    {
        Test->SetHands(false);
        Refuses(TEXT("set_running"), With(Maker, TEXT(",\"running\":false")), TEXT("turned off"));
        Refuses(TEXT("set_clock"), With(Maker, TEXT(",\"percent\":100")), TEXT("turned off"));
        Test->Check(!Maker->IsProductionPaused() && !Ask(TEXT("player")).bError, TEXT("with changes off nothing changes, and looking still works"));
        Test->SetHands(true);
    }

    /** Some seconds later: it ran on the burner's power. */
    void Running()
    {
        Says(TEXT("machines"), With(Maker, TEXT("")), {TEXT("running"), TEXT("productivity"), TEXT("clock 150%")});
        Says(TEXT("machines"), With(Burner, TEXT("")), {TEXT("; gives "), TEXT("; holds ")});
        Says(TEXT("power"), TEXT("{}"), {TEXT("1 users, 1 generators"), TEXT("biggest users: 1 x ")});
        Says(TEXT("factory_overview"), TEXT("{}"), {TEXT("not connected to power (") + VibeIds::Of(Alone), TEXT("Power: 1 circuits"), TEXT("2 x ") + Maker->mDisplayName.ToString()});
        for (AActor *Each : std::initializer_list<AActor *>{Wire, Maker, Alone, Burner, Box, Square, Large})
            if (Each)
                Each->Destroy();
        Test->Character->GetInventory()->Empty();
        Next();
    }

    void Start()
    {
        if (!BuildAll())
            return Next();
        // The buildings get their circuits, inventories and sign layouts in their first ticks.
        Test->Later(3.f, [Self = AsShared()] {
            Self->Ids();
            Self->Eyes();
            Self->Closer();
            Self->NoPower();
            Self->Mods();
            Self->Recipe();
            Self->Clock();
            Self->Standby();
            Self->Several();
            Self->Signs();
            Self->Markers();
            Self->TooFar();
            Self->HandsOff();
            Self->Maker->GetInputInventory()->AddStackToIndex(0, FInventoryStack(20, Self->Ingot), true);
            Self->Pointing([Self] { Self->Test->Later(5.f, [Self] { Self->Running(); }); });
        });
    }
};

void SelfTestTools(const TSharedRef<FVibeSelfTest> &Test, TFunction<void()> Next) { MakeShared<FVibeToolsTest>(Test, MoveTemp(Next))->Start(); }
