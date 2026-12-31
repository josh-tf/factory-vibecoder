// The module, the session setting and the unlock; the player's settings file; and the way of a tool call: client, server, back.
#include "FactoryVibecoder.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "FGCharacterPlayer.h"
#include "FGPlayerController.h"
#include "FGSchematicManager.h"
#include "HAL/PlatformTime.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Net/UnrealNetwork.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SessionSettings/SessionSetting.h"
#include "SessionSettings/SessionSettingsManager.h"
#include "Settings/FGUserSettingApplyType.h"
#include "TimerManager.h"
#include "VibeBuild.h"
#include "VibeSettings.h"
#include "VibeTerminal.h"
#include "VibeTools.h"

DEFINE_LOG_CATEGORY(LogFactoryVibecoder);
IMPLEMENT_MODULE(FDefaultGameModuleImpl, FactoryVibecoder)

#if FACTORYVIBECODER_SELFTEST
void StartVibeSelfTest(AVibeSubsystem *On); // SelfTest.inl
#endif

// --- The host's setting ----------------------------------------------------------------------------------------------------

const TCHAR *const FactoryVibecoder::HandsKey = TEXT("FactoryVibecoder.Hands");

bool FactoryVibecoder::HandsAllowed(const UWorld *World)
{
    // SML keeps it in the save and sends it to every player.
    const auto *Settings = World ? World->GetSubsystem<USessionSettingsManager>() : nullptr;
    const UFGUserSettingApplyType *Setting = Settings ? Settings->FindUserSetting(HandsKey) : nullptr;
    if (!Setting)
        return false; // it can't be read: the safe answer
    const FVariant Value = Setting->GetAppliedValue();
    switch (Value.GetType())
    {
    case EVariantTypes::Bool: return Value.GetValue<bool>();
    case EVariantTypes::Int32: return Value.GetValue<int32>() != 0;
    case EVariantTypes::Empty: return true; // never set: on, the default
    default:
        UE_LOG(LogFactoryVibecoder, Error, TEXT("The setting that allows changes has an unexpected type (%d); changes are off"), int32(Value.GetType()));
        return false;
    }
}

UVibeGameInstanceModule::UVibeGameInstanceModule()
{
    bRootModule = true;
    RemoteCallObjects.Add(UVibeRemoteCallObject::StaticClass());
}

void UVibeGameInstanceModule::DispatchLifecycleEvent(ELifecyclePhase Phase)
{
    if (Phase == ELifecyclePhase::CONSTRUCTION)
        UVibeTerminalDescriptor::SetUp(); // in this first phase, before ContentLib's recipe patches, or ours would overwrite them
    if (Phase == ELifecyclePhase::INITIALIZATION) // before Super, which registers them
    {
        auto *Setting = NewObject<USMLSessionSetting>(this, TEXT("Hands"));
        Setting->StrId = FactoryVibecoder::HandsKey;
        Setting->DisplayName = NSLOCTEXT("FactoryVibecoder", "HandsName", "Let the AI change things");
        Setting->ToolTip = NSLOCTEXT("FactoryVibecoder", "HandsTip",
                                     "On: a player's AI may change recipes, clock speeds and signs, and build, as that player. It asks the player first.\n\n"
                                     "Off: it can only look, for every player in this save.");
        Setting->WidgetsToCreate = {FSettingsWidgetLocationDescriptor(UVibeSettingsCategory::StaticClass(), UVibeSettingsCategory::StaticClass(), nullptr, 0.f)};
        Setting->ApplyType = UFGUserSettingApplyType::StaticClass();
        auto *CheckBox = NewObject<UFGUserSetting_CheckBox>(Setting);
        CheckBox->DefaultCheckBoxValue = true;
        Setting->ValueSelector = CheckBox;
        SessionSettings.Add(Setting);
    }
    Super::DispatchLifecycleEvent(Phase);
}

UVibeWorldModule::UVibeWorldModule()
{
    bRootModule = true;
    ModSubsystems.Add(AVibeSubsystem::StaticClass());
    mSchematics.Add(UVibeSchematic::StaticClass());
}

AVibeSubsystem::AVibeSubsystem() { ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer; }

void AVibeSubsystem::BeginPlay()
{
    Super::BeginPlay();
    if (!HasAuthority())
        return;
    Unlock();
#if FACTORYVIBECODER_SELFTEST
    FTimerHandle TestTimer;
    GetWorldTimerManager().SetTimer(TestTimer, FTimerDelegate::CreateWeakLambda(this, [this] { StartVibeSelfTest(this); }), 20.f, false);
#endif
}

void AVibeSubsystem::Unlock()
{
    AFGSchematicManager *Manager = AFGSchematicManager::Get(GetWorld());
    if (!Manager)
    {
        // The schematic manager can spawn after mod subsystems; try again shortly.
        GetWorldTimerManager().SetTimer(Retry, this, &AVibeSubsystem::Unlock, 1.f, false);
        return;
    }
    if (!Manager->IsSchematicPurchased(UVibeSchematic::StaticClass()))
        Manager->GiveAccessToSchematic(UVibeSchematic::StaticClass(), nullptr,
                                       ESchematicUnlockFlags::Force | ESchematicUnlockFlags::SuppressNarrativeMessages | ESchematicUnlockFlags::BlockTelemetry);
    UVibeSchematic::AddMissing(GetWorld()); // for saves that bought it before it had the phone
}

// --- The player's settings -------------------------------------------------------------------------------------------------

namespace VibeSettingsFile
{
FString Path() { return FVibeSettings::Folder() / TEXT("settings.json"); }
FVibeSettings &Current()
{
    static FVibeSettings InUse = [] {
        FVibeSettings Read;
        FString Text;
        if (FFileHelper::LoadFileToString(Text, *Path(), FFileHelper::EHashOptions::None, FILEREAD_Silent) && !FJsonObjectConverter::JsonObjectStringToUStruct(Text, &Read))
        {
            UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not read settings.json; using the defaults"));
            Read = FVibeSettings();
        }
        Read.Clean();
        return Read;
    }();
    return InUse;
}
} // namespace VibeSettingsFile

FString FVibeSettings::Folder() { return FPaths::ProjectSavedDir() / TEXT("FactoryVibecoder"); }

const TArray<FString> &FVibeSettings::Models()
{
    static const TArray<FString> All = {TEXT("claude-opus-5-6"), TEXT("claude-sonnet-5-6"), TEXT("claude-haiku-5-5")};
    return All;
}

const FVibeSettings &FVibeSettings::Get() { return VibeSettingsFile::Current(); }

bool FVibeSettings::Set(FVibeSettings New)
{
    New.Clean();
    VibeSettingsFile::Current() = New;
    FString Text;
    const bool bWritten = FJsonObjectConverter::UStructToJsonObjectString(New, Text) &&
                          FFileHelper::SaveStringToFile(Text, *VibeSettingsFile::Path(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    if (!bWritten)
        UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not write settings.json; the settings last until the game closes"));
    return bWritten;
}

void FVibeSettings::Clean()
{
    if (Provider != EVibeProvider::Other)
        Provider = EVibeProvider::Anthropic;
    if (!Models().Contains(Model))
        Model = Models()[0];
    OtherUrl = OtherUrl.TrimStartAndEnd().Left(500);
    while (OtherUrl.RemoveFromEnd(TEXT("/")))
        ;
    OtherModel = OtherModel.TrimStartAndEnd().Left(200);
    const FVibeSettings Defaults;
    CapUsd = FMath::IsFinite(CapUsd) ? FMath::Clamp(CapUsd, .01, 1000.) : Defaults.CapUsd;
    CapTokens = FMath::Clamp<int64>(CapTokens, 1000, 1000000000);
}

// --- Tools: the type -------------------------------------------------------------------------------------------------------

int32 VibeTools::Bytes(const FString &S) { return FTCHARToUTF8(*S, S.Len()).Length(); }

FVibeToolResult FVibeToolResult::Ok(FString Says)
{
    FVibeToolResult Out;
    Out.Text = MoveTemp(Says);
    return Out;
}

FVibeToolResult FVibeToolResult::Error(FString Says)
{
    FVibeToolResult Out = Ok(MoveTemp(Says));
    Out.bError = true;
    return Out;
}

FVibeToolResult FVibeToolResult::List(const FString &Head, const TArray<FString> &Entries)
{
    constexpr int32 NoteRoom = 100;
    FVibeToolResult Out = Ok(Head);
    int32 Used = VibeTools::Bytes(Head), Listed = 0;
    for (const FString &Entry : Entries)
    {
        Used += 1 + VibeTools::Bytes(Entry);
        if (Used > VibeTools::MaxResultBytes - NoteRoom)
            break;
        Out.Text += TEXT("\n") + Entry;
        ++Listed;
    }
    if (Listed < Entries.Num())
        Out.Text += FString::Printf(TEXT("\n(%d more left out: too long. Ask for less, with a filter or a smaller radius.)"), Entries.Num() - Listed);
    Out.Cut();
    return Out;
}

void FVibeToolResult::Cut()
{
    if (VibeTools::Bytes(Text) <= VibeTools::MaxResultBytes)
        return;
    const FString Note = TEXT("\n(cut here: too long)");
    const int32 Room = VibeTools::MaxResultBytes - Note.Len();
    int32 Used = 0, Keep = 0;
    while (Keep < Text.Len())
    {
        const bool bPair = StringConv::IsHighSurrogate(Text[Keep]) && Keep + 1 < Text.Len() && StringConv::IsLowSurrogate(Text[Keep + 1]);
        const uint32 Char = uint32(Text[Keep]);
        const int32 Size = bPair ? 4 : Char < 0x80 ? 1 : Char < 0x800 ? 2 : 3;
        if (Used + Size > Room)
            break;
        Used += Size;
        Keep += bPair ? 2 : 1;
    }
    Text = Text.Left(Keep) + Note;
}

AFGCharacterPlayer *FVibeCaller::Character() const
{
    const AFGPlayerController *Controller = Player.Get();
    return Controller ? Cast<AFGCharacterPlayer>(Controller->GetControlledCharacter()) : nullptr;
}

namespace VibeSchema
{
/** Value against the parts of JSON schema that FVibeTool::InputSchema lists. Where names it in the error: "parts[3].x". */
bool Fits(const FJsonObject &Schema, const TSharedPtr<FJsonValue> &Value, const FString &Where, FString &Error)
{
    const auto Fail = [&](const FString &Why) {
        Error = (Where.IsEmpty() ? FString(TEXT("The input")) : Where) + TEXT(" ") + Why;
        return false;
    };
    FString Type;
    Schema.TryGetStringField(TEXT("type"), Type);
    const EJson Is = Value ? Value->Type : EJson::None;
    if (Type == TEXT("object"))
    {
        if (Is != EJson::Object)
            return Fail(TEXT("must be an object"));
        const TSharedPtr<FJsonObject> Object = Value->AsObject();
        TArray<FString> Required;
        Schema.TryGetStringArrayField(TEXT("required"), Required);
        for (const FString &Name : Required)
            if (!Object->HasField(Name))
                return Fail(FString::Printf(TEXT("needs \"%s\""), *Name));
        const TSharedPtr<FJsonObject> *Known = nullptr;
        Schema.TryGetObjectField(TEXT("properties"), Known);
        bool bMore = true;
        Schema.TryGetBoolField(TEXT("additionalProperties"), bMore);
        for (const auto &[Name, Field] : Object->Values)
        {
            const TSharedPtr<FJsonObject> *Its = nullptr;
            if (Known && (*Known)->TryGetObjectField(Name, Its))
            {
                if (!Fits(**Its, Field, Where.IsEmpty() ? FString(Name) : Where + TEXT(".") + FString(Name), Error))
                    return false;
            }
            else if (!bMore)
                return Fail(FString::Printf(TEXT("has no field \"%s\""), *FString(Name).Left(64)));
        }
        return true;
    }
    if (Type == TEXT("array"))
    {
        if (Is != EJson::Array)
            return Fail(TEXT("must be a list"));
        const TArray<TSharedPtr<FJsonValue>> &Items = Value->AsArray();
        int32 Limit = 0;
        if (Schema.TryGetNumberField(TEXT("minItems"), Limit) && Items.Num() < Limit)
            return Fail(FString::Printf(TEXT("needs at least %d entries"), Limit));
        if (Schema.TryGetNumberField(TEXT("maxItems"), Limit) && Items.Num() > Limit)
            return Fail(FString::Printf(TEXT("can have at most %d entries"), Limit));
        const TSharedPtr<FJsonObject> *Each = nullptr;
        if (Schema.TryGetObjectField(TEXT("items"), Each))
            for (int32 Index = 0; Index < Items.Num(); ++Index)
                if (!Fits(**Each, Items[Index], FString::Printf(TEXT("%s[%d]"), *Where, Index), Error))
                    return false;
        return true;
    }
    if (Type == TEXT("string"))
    {
        if (Is != EJson::String)
            return Fail(TEXT("must be text"));
        const FString Text = Value->AsString();
        int32 Limit = 0;
        if (Schema.TryGetNumberField(TEXT("maxLength"), Limit) && Text.Len() > Limit)
            return Fail(FString::Printf(TEXT("can be at most %d characters"), Limit));
        TArray<FString> Choices;
        if (Schema.TryGetStringArrayField(TEXT("enum"), Choices) && !Choices.ContainsByPredicate([&Text](const FString &Each) { return Each.Equals(Text); }))
            return Fail(TEXT("must be one of: ") + FString::Join(Choices, TEXT(", ")));
        return true;
    }
    if (Type == TEXT("number") || Type == TEXT("integer"))
    {
        double Number = 0., Limit = 0.;
        if (Is != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number))
            return Fail(TEXT("must be a number"));
        // Within what a double holds exactly, so a tool can cast it to int64; one that casts to int32 sets minimum and maximum.
        if (Type == TEXT("integer") && (Number != FMath::FloorToDouble(Number) || FMath::Abs(Number) > 9007199254740992.))
            return Fail(TEXT("must be a whole number"));
        if (Schema.TryGetNumberField(TEXT("minimum"), Limit) && Number < Limit)
            return Fail(FString::Printf(TEXT("must be at least %g"), Limit));
        if (Schema.TryGetNumberField(TEXT("maximum"), Limit) && Number > Limit)
            return Fail(FString::Printf(TEXT("must be at most %g"), Limit));
        return true;
    }
    if (Type == TEXT("boolean"))
        return Is == EJson::Boolean || Fail(TEXT("must be true or false"));
    return Fail(TEXT("can't be checked: its schema has an unknown type")); // our own mistake
}

/** No tool nests more than a few levels. Thousands of them, which fit in 16 KB, would run the server out of stack when they are freed. */
bool TooDeep(const FString &Text)
{
    int32 Depth = 0;
    bool bInString = false;
    for (int32 Index = 0; Index < Text.Len(); ++Index)
    {
        const TCHAR Char = Text[Index];
        if (bInString && Char == '\\')
            ++Index;
        else if (Char == '"')
            bInString = !bInString;
        else if (!bInString && (Char == '[' || Char == '{') && ++Depth > 32)
            return true;
        else if (!bInString && (Char == ']' || Char == '}'))
            --Depth;
    }
    return false;
}

TSharedPtr<FJsonObject> Read(const FString &Text)
{
    if (TooDeep(Text))
        return nullptr;
    TSharedPtr<FJsonObject> Out;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
    return FJsonSerializer::Deserialize(Reader, Out) ? Out : nullptr;
}
} // namespace VibeSchema

bool FVibeTool::Parse(const FString &Input, TSharedPtr<FJsonObject> &Out, FString &Error) const
{
    Out.Reset();
    if (VibeTools::Bytes(Input) > VibeTools::MaxInputBytes)
    {
        Error = FString::Printf(TEXT("The input is too long: at most %d KB."), VibeTools::MaxInputBytes / 1024);
        return false;
    }
    TSharedPtr<FJsonObject> Object = VibeSchema::Read(Input.TrimStartAndEnd().IsEmpty() ? FString(TEXT("{}")) : Input);
    if (!Object)
    {
        Error = TEXT("The input is not a JSON object.");
        return false;
    }
    const TSharedPtr<FJsonObject> Schema = VibeSchema::Read(InputSchema);
    if (!Schema)
    {
        Error = TEXT("This tool's schema is broken: a bug in the mod.");
        return false;
    }
    if (!VibeSchema::Fits(*Schema, MakeShared<FJsonValueObject>(Object), FString(), Error))
        return false;
    Out = Object;
    return true;
}

// --- Tools: the list, and a call's way -------------------------------------------------------------------------------------

namespace VibeTools
{
#if FACTORYVIBECODER_SELFTEST
TWeakObjectPtr<AFGPlayerController> TestPlayer;
#endif

const TArray<FVibeTool> &All()
{
    static const TArray<FVibeTool> Tools = [] {
        TArray<FVibeTool> Out;
        AddTools(Out);
        Out.Add(VibeBuild::Tool());
        Out.Add(VibeBuild::BlueprintTool());
        return Out;
    }();
    return Tools;
}

const FVibeTool *Find(const FString &Name)
{
    return All().FindByPredicate([&Name](const FVibeTool &Tool) { return Tool.Name.Equals(Name); });
}

namespace
{
FVibeToolResult Unknown(const FString &Name) { return FVibeToolResult::Error(FString::Printf(TEXT("There is no tool \"%s\"."), *Name.Left(64))); }

/** Here and now, once it is known that the tool may run on this machine. */
void Execute(const FVibeCaller &Caller, const FVibeTool &Tool, const FString &Input, EVibeStep Step, FVibeDone Done)
{
    TSharedPtr<FJsonObject> Parsed;
    FString Error;
    if (!Tool.Parse(Input, Parsed, Error))
        return Done(FVibeToolResult::Error(Error));
    if (Tool.Asks(*Parsed) && !FactoryVibecoder::HandsAllowed(Caller.World.Get()))
        return Done(FVibeToolResult::Error(TEXT("The host has turned off \"Let the AI change things\" in this save. You can look, but not change anything.")));
    const FVibeTool::FBody &Body = Step == EVibeStep::Describe ? Tool.Describe : Tool.Run;
    FVibeCaller For = Caller;
    For.bShown = Step == EVibeStep::RunShown;
    if (!Body)
        return Done(FVibeToolResult::Error(TEXT("This tool can't do that.")));
    Body(For, Parsed.ToSharedRef(), [Done = MoveTemp(Done)](FVibeToolResult Result) {
        Result.Cut();
        Done(MoveTemp(Result));
    });
}
} // namespace

void RunHere(const FVibeCaller &Caller, const FString &Name, const FString &Input, EVibeStep Step, FVibeDone Done)
{
    const FVibeTool *Tool = Find(Name);
    if (!Tool)
        return Done(Unknown(Name));
    if (Tool->bLocal)
        return Done(FVibeToolResult::Error(TEXT("That tool runs on the player's own computer, not on the server.")));
    Execute(Caller, *Tool, Input, Step, MoveTemp(Done));
}

void Call(UWorld *World, const FString &Name, const FString &Input, EVibeStep Step, FVibeDone Done)
{
    const FVibeTool *Tool = Find(Name);
    if (!Tool)
        return Done(Unknown(Name));
    auto *Player = World && GEngine ? Cast<AFGPlayerController>(GEngine->GetFirstLocalPlayerController(World)) : nullptr;
#if FACTORYVIBECODER_SELFTEST
    if (!Player)
        Player = TestPlayer.Get();
#endif
    if (!Player)
        return Done(FVibeToolResult::Error(TEXT("There is no player in the world.")));
    if (Tool->bLocal)
        return Execute({World, Player}, *Tool, Input, Step, MoveTemp(Done));
    if (Bytes(Input) > MaxInputBytes) // or the engine might refuse to send it
        return Done(FVibeToolResult::Error(FString::Printf(TEXT("The input is too long: at most %d KB."), MaxInputBytes / 1024)));
    if (auto *Remote = Player->GetRemoteCallObjectOfClass<UVibeRemoteCallObject>())
        Remote->Call(Name, Input, Step, MoveTemp(Done));
    else
        Done(FVibeToolResult::Error(TEXT("The server can't be reached yet. Try again in a moment.")));
}
} // namespace VibeTools

void UVibeRemoteCallObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UVibeRemoteCallObject, mForceNetField_UVibeRemoteCallObject);
}

void UVibeRemoteCallObject::Call(const FString &Name, const FString &Input, EVibeStep Step, FVibeDone Done)
{
    const int32 Id = ++LastId;
    Waiting.Add(Id, MoveTemp(Done));
    // The core ticker, as the world's timers stand still while the game is paused.
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Id](float) {
        Finish(Id, FVibeToolResult::Error(TEXT("The server did not answer in time. It may or may not have done it: look before you try again.")));
        return false;
    }), TimeoutSeconds);
    Server_Call(Id, Name, Input, Step);
}

void UVibeRemoteCallObject::Finish(int32 Id, FVibeToolResult Result)
{
    FVibeDone Done;
    if (Waiting.RemoveAndCopyValue(Id, Done))
        Done(MoveTemp(Result));
}

void UVibeRemoteCallObject::Server_Call_Implementation(int32 Id, const FString &Name, const FString &Input, EVibeStep Step)
{
    const double Now = FPlatformTime::Seconds();
    if (Now - WindowStart > WindowSeconds)
    {
        WindowStart = Now;
        CallsInWindow = 0;
        BusyInWindow = 0.;
    }
    if (++CallsInWindow > MaxCallsPerWindow || BusyInWindow > MaxBusyPerWindow)
        return Reply(Id, FVibeToolResult::Error(TEXT("Too much at once for the server. Wait ten seconds.")));
    VibeTools::RunHere({GetWorld(), GetOwnerPlayerController()}, Name, Input, Step, [Weak = TWeakObjectPtr<UVibeRemoteCallObject>(this), Id](FVibeToolResult Result) {
        if (Weak.IsValid()) // else the player has left
            Weak->Reply(Id, Result);
    });
    BusyInWindow += FPlatformTime::Seconds() - Now;
}

void UVibeRemoteCallObject::Reply(int32 Id, const FVibeToolResult &Result)
{
#if FACTORYVIBECODER_SELFTEST
    if (!GetOwnerPlayerController()->GetNetConnection()) // the checks' player has no client, and the engine would drop it
        return Client_Result_Implementation(Id, Result);
#endif
    Client_Result(Id, Result);
}

void UVibeRemoteCallObject::Client_Result_Implementation(int32 Id, const FVibeToolResult &Result) { Finish(Id, Result); }
