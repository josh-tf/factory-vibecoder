// In-game checks, compiled only into scripts/self-test.sh builds (FACTORYVIBECODER_SELFTEST=1). On a fresh dedicated server with nobody on it, 20 s
// after the world starts, it puts a player in the air and runs each part's checks one after the other. The game must not pause
// (FG.DSAutoPause False), and scripts/mock-llm.py must listen on MockUrl. Logs "SELFTEST ok <name>" or "SELFTEST FAIL <name>" for each check and
// "SELFTEST done: N ok, M failed" at the end. Never ship it.
//
// Each part's file defines one function, which runs its checks and then calls Next, once, in the same call or later:
//   SelfTestAgent.inl   void SelfTestAgent(const TSharedRef<FVibeSelfTest> &Test, TFunction<void()> Next)
//   SelfTestTools.inl   void SelfTestTools(...)
//   SelfTestBuild.inl   void SelfTestBuild(...)
//   SelfTestWindow.inl  void SelfTestWindow(...)
//   SelfTestPhone.inl   void SelfTestPhone(...)
// All are in one file with VibeSelfTest.cpp, so keep helpers inside a struct or namespace of the part's own.
#include "Buildables/FGBuildable.h"
#include "FGBuildableSubsystem.h"
#include "FGCategory.h"
#include "FGCharacterMovementComponent.h"
#include "FGGameMode.h"
#include "FGGameState.h"
#include "FGInventoryComponent.h"
#include "FGPowerInfoComponent.h"
#include "FGRecipeManager.h"
#include "GameFramework/GameModeBase.h"

struct FVibeSelfTest : public TSharedFromThis<FVibeSelfTest>
{
    TWeakObjectPtr<AVibeSubsystem> Mod;
    UWorld *World = nullptr;
    /** Who the tools act for, floating at Base with empty pockets. VibeTools::TestPlayer is its controller. */
    AFGPlayerController *Player = nullptr;
    AFGCharacterPlayer *Character = nullptr;
    FString Part; // whose turn it is
    int32 Passes = 0, Failures = 0;
    int32 Turn = 0;

    /** High over the map, clear of it. A part that builds keeps to its own corner: agent none, tools Base, build Base + (30000, 0, 0). */
    static inline const FVector Base = FVector(0., 0., 60000.);
    static constexpr const TCHAR *MockUrl = TEXT("http://127.0.0.1:7838");
    /** The only key a check may use. ~/scratch/factory-vibecoder-test/selftest.sh looks for it in the logs and the save afterwards. */
    static constexpr const TCHAR *FakeKey = TEXT("sk-test-VIBE-SECRET-0123456789");
    static constexpr float PartSeconds = 300.f; // then the next part has its turn

    bool Check(bool bPass, const FString &What)
    {
        ++(bPass ? Passes : Failures);
        UE_LOG(LogFactoryVibecoder, Display, TEXT("SELFTEST %s %s: %s"), bPass ? TEXT("ok") : TEXT("FAIL"), *Part, *What);
        return bPass;
    }
    void Later(float Seconds, TFunction<void()> Then)
    {
        FTimerHandle Timer;
        if (Mod.IsValid())
            Mod->GetWorldTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(Mod.Get(), MoveTemp(Then)), Seconds, false);
    }
    /** Class is a building, as in LoadClass or StaticClass(). Before is called before it begins play. */
    template <class T> T *Build(UClass *Class, const FVector &At, TFunctionRef<void(T *)> Before = [](T *) {})
    {
        const FTransform Where(FRotator::ZeroRotator, At);
        auto *Out = Class ? Cast<T>(AFGBuildableSubsystem::Get(World)->BeginSpawnBuildable(Class, Where)) : nullptr;
        if (Out)
        {
            Before(Out);
            Out->FinishSpawning(Where);
        }
        else
            Check(false, FString::Printf(TEXT("could not build %s"), *GetNameSafe(Class)));
        return Out;
    }
    void SetHands(bool bOn) { World->GetSubsystem<USessionSettingsManager>()->ForceSetOptionValue(FactoryVibecoder::HandsKey, FVariant(bOn), World); }

    static void Start(AVibeSubsystem *On);

  private:
    void Join();
    void SelfTestBase(TFunction<void()> Next);
    void Calls();
    void Power(AVibeTerminal *Terminal, TFunction<void()> Next);
    void RunPart(int32 Index);
};

#include "SelfTestAgent.inl"
#include "SelfTestTools.inl"
#include "SelfTestBuild.inl"
#include "SelfTestWindow.inl"
#include "SelfTestPhone.inl"

void FVibeSelfTest::Start(AVibeSubsystem *On)
{
    const auto Test = MakeShared<FVibeSelfTest>();
    Test->Mod = On;
    Test->World = On->GetWorld();
    UE_LOG(LogFactoryVibecoder, Display, TEXT("SELFTEST start"));
    Test->Part = TEXT("base");
    Test->Join();
    Test->RunPart(0);
}

void FVibeSelfTest::Join()
{
    FActorSpawnParameters Always;
    Always.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Character = World->SpawnActor<AFGCharacterPlayer>(LoadClass<AFGCharacterPlayer>(nullptr, TEXT("/Game/FactoryGame/Character/Player/Char_Player.Char_Player_C")),
                                                      FTransform(Base), Always);
    Player = World->SpawnActor<AFGPlayerController>(World->GetAuthGameMode()->PlayerControllerClass, Always);
    if (Character && Player)
    {
        Player->Possess(Character);
        Character->GetCharacterMovement()->DisableMovement(); // or it falls
    }
    VibeTools::TestPlayer = Player;
    // What the game does for a player who joins. From here on the agent's calls go through it, all but the wire.
    if (Player && !Player->GetRemoteCallObjectOfClass<UVibeRemoteCallObject>())
        Player->RegisterRemoteCallObjectClass(UVibeRemoteCallObject::StaticClass());
    Check(FVibeCaller{World, Player}.Character() && Character->GetInventory(), TEXT("a player to act for"));
}

void FVibeSelfTest::RunPart(int32 Index)
{
    using FPart = TFunction<void(TFunction<void()>)>;
    const TSharedRef<FVibeSelfTest> Self = AsShared();
    const TPair<const TCHAR *, FPart> Parts[] = {
        {TEXT("base"), [Self](TFunction<void()> Next) { Self->SelfTestBase(MoveTemp(Next)); }},
        {TEXT("agent"), [Self](TFunction<void()> Next) { SelfTestAgent(Self, MoveTemp(Next)); }},
        {TEXT("tools"), [Self](TFunction<void()> Next) { SelfTestTools(Self, MoveTemp(Next)); }},
        {TEXT("build"), [Self](TFunction<void()> Next) { SelfTestBuild(Self, MoveTemp(Next)); }},
        {TEXT("window"), [Self](TFunction<void()> Next) { SelfTestWindow(Self, MoveTemp(Next)); }},
        {TEXT("phone"), [Self](TFunction<void()> Next) { SelfTestPhone(Self, MoveTemp(Next)); }},
    };
    if (Index >= int32(UE_ARRAY_COUNT(Parts)))
    {
        UE_LOG(LogFactoryVibecoder, Display, TEXT("SELFTEST done: %d ok, %d failed"), Passes, Failures);
        return;
    }
    Turn = Index;
    Part = Parts[Index].Key;
    // Only the first of these two goes on: the part itself, or the clock.
    Later(PartSeconds, [Self, Index] {
        if (Self->Turn != Index)
            return;
        Self->Check(false, TEXT("finished in time"));
        Self->RunPart(Index + 1);
    });
    Parts[Index].Value([Self, Index] {
        if (Self->Turn == Index)
            Self->Later(.1f, [Self, Index] {
                if (Self->Turn == Index)
                    Self->RunPart(Index + 1);
            });
    });
}

void FVibeSelfTest::SelfTestBase(TFunction<void()> Next)
{
    const TSharedRef<FVibeSelfTest> Self = AsShared();
    // Schemas
    FVibeTool Tool;
    Tool.InputSchema = TEXT(R"({"type":"object","additionalProperties":false,"required":["name"],"properties":{"name":{"type":"string","maxLength":5},)"
                            R"("way":{"type":"string","enum":["up","down"]},"count":{"type":"integer","minimum":1,"maximum":9},"at":{"type":"number"},"yes":{"type":"boolean"},)"
                            R"("parts":{"type":"array","maxItems":2,"items":{"type":"object","required":["x"],"properties":{"x":{"type":"number"}}}}}})");
    const auto Fits = [&Tool](const FString &Input) {
        TSharedPtr<FJsonObject> Out;
        FString Error;
        const bool bFits = Tool.Parse(Input, Out, Error);
        return bFits && Out ? FString() : Error;
    };
    Check(Fits(TEXT(R"({"name":"abc","way":"up","count":9,"at":-1.5,"yes":false,"parts":[{"x":1},{"x":2}]})")).IsEmpty(), TEXT("an input that fits"));
    for (const TCHAR *Bad : {TEXT(""), TEXT("[]"), TEXT("nonsense"), TEXT(R"({"name":"abc")"), TEXT(R"({"name":"toolong"})"), TEXT(R"({"name":5})"), TEXT(R"({"name":null})"), TEXT(R"({"name":"a","other":1})"),
                             TEXT(R"({"name":"a","way":"UP"})"), TEXT(R"({"name":"a","count":0})"), TEXT(R"({"name":"a","count":1.5})"), TEXT(R"({"name":"a","count":"3"})"), TEXT(R"({"name":"a","at":1e999})"),
                             TEXT(R"({"name":"a","yes":1})"), TEXT(R"({"name":"a","parts":[{"x":1},{"x":1},{"x":1}]})"), TEXT(R"({"name":"a","parts":[{"x":1},{}]})")})
    {
        const FString Why = Fits(Bad);
        Check(!Why.IsEmpty(), FString::Printf(TEXT("refuses %s: %s"), Bad, *Why));
    }
    Check(!Fits(TEXT("{\"name\":\"") + FString::ChrN(VibeTools::MaxInputBytes, 'a') + TEXT("\"}")).IsEmpty(), TEXT("refuses an input that is too long"));

    Check(!Fits(TEXT("{\"name\":\"a\",\"parts\":") + FString::ChrN(7000, '[') + FString::ChrN(7000, ']') + TEXT("}")).IsEmpty(), TEXT("refuses an input that is nested too deep"));

    // Cutting
    TArray<FString> Lines;
    for (int32 Index = 0; Index < 2000; ++Index)
        Lines.Add(FString::Printf(TEXT("line %d with a snowman \u2603"), Index));
    const FVibeToolResult Long = FVibeToolResult::List(TEXT("Head"), Lines), Short = FVibeToolResult::List(TEXT("Head"), {TEXT("one"), TEXT("two")});
    Check(VibeTools::Bytes(Long.Text) <= VibeTools::MaxResultBytes && Long.Text.Contains(TEXT("more left out")) && Short.Text == TEXT("Head\none\ntwo"), TEXT("a list is cut, and says so"));
    FVibeToolResult Wide = FVibeToolResult::Ok(FString());
    for (int32 Index = 0; Index < VibeTools::MaxResultBytes / 4 + 10; ++Index)
        Wide.Text += TEXT("\U0001F600");
    Wide.Cut();
    const int32 Kept = Wide.Text.Find(TEXT("\n"));
    Check(VibeTools::Bytes(Wide.Text) <= VibeTools::MaxResultBytes && Kept > 0 && Kept % 2 == 0, TEXT("a cut leaves characters whole"));

    // The list, and what the server refuses
    TSet<FString> Names;
    bool bSound = true;
    for (const FVibeTool &Each : VibeTools::All())
    {
        Names.Add(Each.Name);
        const TSharedPtr<FJsonObject> Schema = VibeSchema::Read(Each.InputSchema);
        if (!Schema || Schema->GetStringField(TEXT("type")) != TEXT("object") || !Each.Run || Each.bChanges != bool(Each.Describe) || (Each.bLocal && Each.bChanges))
            bSound = Check(false, FString::Printf(TEXT("%s is put together right"), *Each.Name));
    }
    Check(bSound && Names.Num() == VibeTools::All().Num() && Names.Num() == 19, FString::Printf(TEXT("%d tools, each with its own name (want 19)"), Names.Num()));
    const FVibeCaller Caller{World, Player};
    const auto Refused = [&](const FString &Name, const FString &Input) {
        TOptional<FVibeToolResult> Got;
        VibeTools::RunHere(Caller, Name, Input, EVibeStep::Run, [&Got](FVibeToolResult Result) { Got = MoveTemp(Result); });
        return Got.IsSet() && Got->bError;
    };
    Check(Refused(TEXT("rm_rf"), TEXT("{}")) && Refused(TEXT("LOOK"), TEXT("{}")), TEXT("the server refuses an unknown tool"));
    Check(Refused(TEXT("look"), TEXT("{}")), TEXT("the server refuses a local tool"));
    Check(Refused(TEXT("player"), FString::ChrN(VibeTools::MaxInputBytes + 1, ' ')), TEXT("the server refuses a long input"));
    Check(FactoryVibecoder::HandsAllowed(World), TEXT("changes are allowed by default"));
    SetHands(false);
    Check(!FactoryVibecoder::HandsAllowed(World), TEXT("the host can turn changes off"));
    SetHands(true);
    Check(FactoryVibecoder::HandsAllowed(World), TEXT("and on again"));

    Calls();

    // Settings
    const FVibeSettings Before = FVibeSettings::Get();
    FVibeSettings Odd = Before;
    Odd.Model = TEXT("gpt-of-theseus");
    Odd.CapUsd = -5.;
    Odd.CapTokens = 0;
    Odd.OtherUrl = TEXT("  http://localhost:1/v1// ");
    Check(FVibeSettings::Set(Odd), TEXT("settings are written"));
    const FVibeSettings &Now = FVibeSettings::Get();
    Check(Now.Model == FVibeSettings::Models()[0] && Now.CapUsd > 0. && Now.CapTokens > 0 && Now.OtherUrl == TEXT("http://localhost:1/v1"), TEXT("odd settings are put right"));
    FVibeSettings Read;
    FString Text;
    Check(FFileHelper::LoadFileToString(Text, *VibeSettingsFile::Path()) && FJsonObjectConverter::JsonObjectStringToUStruct(Text, &Read) && Read.OtherUrl == Now.OtherUrl && Read.CapUsd == Now.CapUsd,
          TEXT("settings are read back"));
    FVibeSettings::Set(Before);

    // The building
    Check(AFGSchematicManager::Get(World)->IsSchematicPurchased(UVibeSchematic::StaticClass()) && AFGRecipeManager::Get(World)->IsRecipeAvailable(UVibeTerminalRecipe::StaticClass()),
          TEXT("the terminal is unlocked"));
    Check(UFGRecipe::GetIngredients(World, UVibeTerminalRecipe::StaticClass()).Num() == 3 && UFGItemDescriptor::GetCategory(UVibeTerminalDescriptor::StaticClass()), TEXT("it has a cost and a place in the menu"));
    // A server never passes through the main menu, where they would be unloaded, so this looks at what keeps them.
    TArray<TSubclassOf<UFGCategory>> Sections;
    UFGItemDescriptor::GetSubCategories(UVibeTerminalDescriptor::StaticClass(), Sections);
    bool bKept = !Sections.IsEmpty();
    Sections.Add(UFGItemDescriptor::GetCategory(UVibeTerminalDescriptor::StaticClass()));
    for (UClass *Section : Sections)
        bKept &= Section && Section->IsRooted();
    Check(bKept, TEXT("its place in the menu stays loaded"));
    auto *Terminal = Build<AVibeTerminal>(AVibeTerminal::StaticClass(), Base + FVector(-3000., 0., 0.));
    if (!Terminal)
        return Next();
    Check(Terminal->FindComponentByClass<UStaticMeshComponent>()->GetStaticMesh() != nullptr, TEXT("it has its model"));
    Later(3.f, [Self, Terminal, Next] {
        const UFGPowerInfoComponent *Info = Terminal->GetPowerInfo();
        Self->Check(Info && FMath::IsNearlyEqual(Info->GetTargetConsumption(), AVibeTerminal::Megawatts), FString::Printf(TEXT("it asks for %.2f MW (want 5)"), Info ? Info->GetTargetConsumption() : -1.f));
        Self->Check(!Terminal->IsOn(), TEXT("it is off without power"));
        Self->Power(Terminal, Next);
    });
}

/** On with a line to a generator that has fuel, off again without the line. */
void FVibeSelfTest::Power(AVibeTerminal *Terminal, TFunction<void()> Next)
{
    const auto Game = [](const TCHAR *Path) { return LoadClass<AFGBuildable>(nullptr, *FString::Printf(TEXT("/Game/FactoryGame/Buildable/Factory/%s.%s_C"), Path, *FPaths::GetBaseFilename(Path))); };
    auto *Burner = Build<AFGBuildableGeneratorFuel>(Game(TEXT("GeneratorBiomass/Build_GeneratorBiomass_Automated")), Base + FVector(-3000., -1500., 0.));
    if (!Burner)
        return Next();
    auto *Wire = Build<AFGBuildableWire>(Game(TEXT("PowerLine/Build_PowerLine")), Terminal->GetActorLocation(), [&](AFGBuildableWire *Built) {
        Built->Connect(Terminal->FindComponentByClass<UFGCircuitConnectionComponent>(), Burner->FindComponentByClass<UFGCircuitConnectionComponent>());
    });
    Later(3.f, [Self = AsShared(), Terminal, Burner, Wire, Next] { // its inventory comes with its first ticks
        Self->Check(!Terminal->IsOn(), TEXT("it is off on a line without power"));
        Burner->GetFuelInventory()->AddStackToIndex(Burner->GetFuelInventoryIndex(), FInventoryStack(50, Burner->GetDefaultFuelClasses()[0].LoadSynchronous()), true);
        Self->Later(6.f, [Self, Terminal, Burner, Wire, Next] {
            Self->Check(Terminal->IsOn(), TEXT("it is on with power"));
            if (Wire)
                Wire->Destroy();
            Self->Later(3.f, [Self, Terminal, Burner, Next] {
                Self->Check(!Terminal->IsOn(), TEXT("and off again without the line"));
                auto *State = Self->World->GetGameState<AFGGameState>();
                State->SetCheatNoPower(true);
                Self->Check(Terminal->IsOn(), TEXT("the No Power setting turns it on without a line"));
                State->SetCheatNoPower(false);
                Self->Check(!Terminal->IsOn(), TEXT("and off with the setting"));
                Terminal->Destroy();
                Burner->Destroy();
                Next();
            });
        });
    });
}

/** A call's way to the server and back, without the wire between them. */
void FVibeSelfTest::Calls()
{
    const auto *Classes = FindFProperty<FArrayProperty>(AFGGameMode::StaticClass(), TEXT("mRemoteCallObjectsClassNames"));
    const auto *Listed = Classes ? Classes->ContainerPtrToValuePtr<TArray<TSubclassOf<UFGRemoteCallObject>>>(World->GetAuthGameMode<AFGGameMode>()) : nullptr;
    Check(Listed && Listed->Contains(UVibeRemoteCallObject::StaticClass()), TEXT("every player who joins gets the object that carries the calls"));
    auto *Remote = Player->GetRemoteCallObjectOfClass<UVibeRemoteCallObject>();
    if (!Check(Remote != nullptr, TEXT("the test's player has it")))
        return;
    int32 Good = 0, Bad = 0;
    FString Said;
    const auto Ask = [&] {
        Remote->Call(TEXT("player"), TEXT("{}"), EVibeStep::Run, [&](FVibeToolResult Result) {
            ++(Result.bError ? Bad : Good);
            Said = Result.Text;
        });
    };
    const auto Fresh = [Remote] { Remote->WindowStart = -1000.; };
    Fresh();
    Ask();
    Check(Good == 1 && !Bad && Said.Contains(TEXT("z 600.0")) && Remote->Waiting.IsEmpty(), TEXT("a call's answer comes back, once: ") + Said.Left(100));
    for (int32 Index = 1; Index < UVibeRemoteCallObject::MaxCallsPerWindow; ++Index)
        Ask();
    Check(Good == UVibeRemoteCallObject::MaxCallsPerWindow && !Bad, FString::Printf(TEXT("%d calls at once are let through"), Good));
    Ask();
    Check(Good == UVibeRemoteCallObject::MaxCallsPerWindow && Bad == 1 && Said.Contains(TEXT("Too much at once")), TEXT("one more is refused: ") + Said);
    Fresh();
    Ask();
    Check(Bad == 1 && Remote->CallsInWindow == 1 && Remote->BusyInWindow > 0., TEXT("later it may ask again, and the server's time is counted"));
    Remote->BusyInWindow = UVibeRemoteCallObject::MaxBusyPerWindow + 1.;
    Ask();
    Check(Bad == 2 && Said.Contains(TEXT("Too much at once")), TEXT("refused when its calls have kept the server busy"));
    Fresh();
    int32 Answers = 0;
    Remote->Waiting.Add(-1, [&Answers](FVibeToolResult) { ++Answers; });
    Remote->Client_Result_Implementation(-2, FVibeToolResult::Ok(TEXT("a")));
    Check(!Answers && Remote->Waiting.Num() == 1, TEXT("an answer to no call does nothing"));
    Remote->Client_Result_Implementation(-1, FVibeToolResult::Ok(TEXT("a")));
    Remote->Client_Result_Implementation(-1, FVibeToolResult::Ok(TEXT("b")));
    Check(Answers == 1 && Remote->Waiting.IsEmpty(), TEXT("a second answer to a call does nothing"));
}

void StartVibeSelfTest(AVibeSubsystem *On) { FVibeSelfTest::Start(On); }
