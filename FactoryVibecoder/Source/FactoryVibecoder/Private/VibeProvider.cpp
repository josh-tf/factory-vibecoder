// What the providers share, and the keys.
#include "VibeProvider.h"
#include "VibeProviderParts.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "FactoryVibecoder.h"

TUniquePtr<IVibeProvider> IVibeProvider::Make(const FVibeSettings &Settings)
{
    return Settings.Provider == EVibeProvider::Other ? MakeVibeOther(Settings) : MakeVibeAnthropic(Settings);
}

// --- JSON as text ----------------------------------------------------------------------------------------------------------

int32 VibeJson::Skip(FStringView Json, int32 At, int32 Depth)
{
    const auto Is = [&](TCHAR Char) { return At < Json.Len() && Json[At] == Char; };
    const auto Space = [&] {
        while (Is(' ') || Is('\t') || Is('\n') || Is('\r'))
            ++At;
    };
    const auto Digits = [&] {
        const int32 From = At;
        while (At < Json.Len() && FChar::IsDigit(Json[At]))
            ++At;
        return At > From;
    };
    Space();
    if (At >= Json.Len() || Depth > 32)
        return INDEX_NONE;
    if (Is('"'))
    {
        for (++At; At < Json.Len(); ++At)
        {
            if (Is('"'))
                return At + 1;
            if (uint32(Json[At]) < 0x20)
                return INDEX_NONE;
            if (!Is('\\'))
                continue;
            ++At;
            if (Is('u'))
            {
                for (int32 Digit = 0; Digit < 4; ++Digit)
                    if (++At >= Json.Len() || !FChar::IsHexDigit(Json[At]))
                        return INDEX_NONE;
            }
            else if (!Is('"') && !Is('\\') && !Is('/') && !Is('b') && !Is('f') && !Is('n') && !Is('r') && !Is('t'))
                return INDEX_NONE;
        }
        return INDEX_NONE;
    }
    if (Is('{') || Is('['))
    {
        const bool bObject = Is('{');
        const TCHAR Close = bObject ? '}' : ']';
        ++At;
        Space();
        if (Is(Close))
            return At + 1;
        while (true)
        {
            Space();
            if (bObject)
            {
                At = Is('"') ? Skip(Json, At, Depth + 1) : INDEX_NONE;
                if (At == INDEX_NONE)
                    return INDEX_NONE;
                Space();
                if (!Is(':'))
                    return INDEX_NONE;
                ++At;
            }
            At = Skip(Json, At, Depth + 1);
            if (At == INDEX_NONE)
                return INDEX_NONE;
            Space();
            if (Is(Close))
                return At + 1;
            if (!Is(','))
                return INDEX_NONE;
            ++At;
        }
    }
    for (const FStringView Word : {FStringView(TEXT("true")), FStringView(TEXT("false")), FStringView(TEXT("null"))})
        if (Json.Mid(At, Word.Len()).Equals(Word, ESearchCase::CaseSensitive))
            return At + Word.Len();
    if (Is('-'))
        ++At;
    if (Is('0'))
        ++At;
    else if (!Digits())
        return INDEX_NONE;
    if (Is('.'))
    {
        ++At;
        if (!Digits())
            return INDEX_NONE;
    }
    if (Is('e') || Is('E'))
    {
        ++At;
        if (Is('+') || Is('-'))
            ++At;
        if (!Digits())
            return INDEX_NONE;
    }
    return At;
}

bool VibeJson::IsObject(FStringView Json)
{
    const FStringView Bare = Json.TrimStartAndEnd();
    return Bare.StartsWith(TEXT('{')) && Skip(Bare) == Bare.Len();
}

void VibeJson::Each(FStringView Json, TFunctionRef<void(FStringView, FStringView)> Do)
{
    Json = Json.TrimStartAndEnd();
    const bool bObject = Json.StartsWith(TEXT('{'));
    if ((!bObject && !Json.StartsWith(TEXT('['))) || Skip(Json) != Json.Len())
        return;
    // It is valid as a whole, so each step below finds what it looks for.
    int32 At = 1;
    if (Json.Mid(1, Json.Len() - 2).TrimStartAndEnd().IsEmpty())
        return;
    while (At < Json.Len())
    {
        FStringView Key;
        if (bObject)
        {
            const int32 End = Skip(Json, At);
            Key = Inside(Json.Mid(At, End - At).TrimStartAndEnd());
            At = End;
            while (Json[At] != ':')
                ++At;
            ++At;
        }
        const int32 End = Skip(Json, At);
        Do(Key, Json.Mid(At, End - At).TrimStartAndEnd());
        At = End;
        while (At < Json.Len() && Json[At] != ',')
            ++At;
        ++At;
    }
}

FStringView VibeJson::Field(FStringView Object, const TCHAR *Name)
{
    FStringView Found;
    if (Object.TrimStart().StartsWith(TEXT('{')))
        Each(Object, [&](FStringView Key, FStringView Value) {
            if (Key.Equals(Name, ESearchCase::CaseSensitive))
                Found = Value;
        });
    return Found;
}

FString VibeJson::With(FStringView Object, const TCHAR *Name, const FString &Raw)
{
    const FStringView Old = Field(Object, Name);
    if (!Old.IsEmpty())
    {
        const int32 At = int32(Old.GetData() - Object.GetData());
        return FString(Object.Left(At)) + Raw + FString(Object.Mid(At + Old.Len()));
    }
    const FStringView Open = Object.TrimEnd().LeftChop(1).TrimEnd();
    return FString(Open) + (Open.EndsWith(TEXT('{')) ? TEXT("") : TEXT(",")) + Quote(Name) + TEXT(":") + Raw + TEXT("}");
}

FStringView VibeJson::Inside(FStringView Raw) { return Raw.Len() >= 2 && Raw[0] == '"' ? Raw.Mid(1, Raw.Len() - 2) : FStringView(); }

FString VibeJson::Quote(FStringView Plain)
{
    FString Out;
    Out.Reserve(Plain.Len() + 16);
    Out += TEXT('"');
    for (const TCHAR Char : Plain)
    {
        if (Char == '"' || Char == '\\')
            Out += TEXT('\\');
        if (Char == '\n')
            Out += TEXT("\\n");
        else if (uint32(Char) < 0x20)
            Out += FString::Printf(TEXT("\\u%04x"), uint32(Char));
        else
            Out += Char;
    }
    return Out + TEXT("\"");
}

FString VibeJson::Text(FStringView Raw)
{
    const FStringView In = Inside(Raw);
    FString Out;
    Out.Reserve(In.Len());
    for (int32 At = 0; At < In.Len(); ++At)
    {
        TCHAR Char = In[At];
        if (Char == '\\' && ++At < In.Len())
        {
            Char = In[At];
            if (Char == 'u')
            {
                uint32 Code = 0;
                for (int32 Digit = 0; Digit < 4 && At + 1 < In.Len(); ++Digit)
                    Code = Code * 16 + FParse::HexDigit(In[++At]);
                Char = Code ? TCHAR(Code) : TCHAR(0xFFFD); // a pair comes as two of these, and joins up by itself
            }
            else
                Char = Char == 'n' ? '\n' : Char == 't' ? '\t' : Char == 'r' ? '\r' : Char == 'b' ? '\b' : Char == 'f' ? '\f' : Char;
        }
        Out += Char;
    }
    return Out;
}

int64 VibeJson::Number(FStringView Raw, int64 Else)
{
    if (Raw.IsEmpty() || !(FChar::IsDigit(Raw[0]) || Raw[0] == '-'))
        return Else;
    return int64(FMath::Clamp(FCString::Atod(*FString(Raw)), 0., 1e12)); // all that we read are counts
}

FString VibeJson::Input(const FString &Raw)
{
    if (Raw.TrimStartAndEnd().IsEmpty())
        return TEXT("{}");
    return IsObject(Raw) ? Raw : TEXT("{\"INVALID_JSON\":") + Quote(Raw) + TEXT("}");
}

// --- The event stream ------------------------------------------------------------------------------------------------------

void FVibeEvents::Feed(TConstArrayView<uint8> Bytes, TFunctionRef<void(const FString &)> Do)
{
    for (const uint8 Byte : Bytes)
    {
        if (Byte != '\n')
        {
            Line.Add(Byte);
            continue;
        }
        if (Line.Num() && Line.Last() == '\r')
            Line.Pop(EAllowShrinking::No);
        if (Line.IsEmpty()) // the end of an event
        {
            if (!Data.IsEmpty())
                Do(Data);
            Data.Reset();
            continue;
        }
        const FUTF8ToTCHAR Wide(reinterpret_cast<const ANSICHAR *>(Line.GetData()), Line.Num());
        FStringView Text(Wide.Get(), Wide.Length());
        // The other fields only repeat what is in the data.
        if (Text.StartsWith(TEXT("data:"), ESearchCase::CaseSensitive))
        {
            Text.RightChopInline(5);
            if (!Data.IsEmpty())
                Data += TEXT("\n");
            Data += Text.StartsWith(TEXT(' ')) ? Text.RightChop(1) : Text;
        }
        Line.Reset();
    }
}

#if FACTORYVIBECODER_SELFTEST
FString VibeWire::Anthropic = TEXT("https://api.anthropic.com");
#endif

const TCHAR *const VibeWire::CutOff = TEXT("The connection dropped before the AI had finished.");
const TCHAR *const VibeWire::Refused = TEXT("The AI declined to answer that, so that message is left out of the chat from here on. Try saying it another way.");
const TCHAR *const VibeWire::TooLong = TEXT("The AI ran out of room before it had finished. Ask it to go on, or for something smaller.");

TMap<FString, FString> VibeWire::Headers(const FString &Origin)
{
    TMap<FString, FString> Out;
    Out.Add(TEXT("Content-Type"), TEXT("application/json"));
    Out.Add(TEXT("Accept"), TEXT("text/event-stream"));
    const FString Key = VibeKeys::Load(Origin);
    if (!Key.IsEmpty())
        Out.Add(TEXT("Authorization"), TEXT("Bearer ") + Key);
    return Out;
}

FString VibeWire::Failed(const FString &Type)
{
    // Not the server's own words: the type says enough.
    if (Type.Contains(TEXT("overloaded")))
        return TEXT("The AI is overloaded and stopped halfway. Try again in a moment.");
    if (Type.Contains(TEXT("rate_limit")))
        return TEXT("Too much was asked of the AI in a short time, and it stopped halfway. Try again in a minute.");
    return TEXT("The AI's server had a problem and stopped halfway. Try again in a moment.");
}

// --- Keys ------------------------------------------------------------------------------------------------------------------

namespace VibeKeys
{
namespace
{
/** Fits in a header, and in one line. */
bool Sound(const FString &Key)
{
    for (const TCHAR Char : Key)
        if (Char <= ' ' || Char > '~')
            return false;
    return !Key.IsEmpty() && Key.Len() <= 1000;
}

/** By origin; read from disk the first time. */
TMap<FString, FString> &All()
{
    static TMap<FString, FString> Keys = [] {
        TMap<FString, FString> Out;
        FString Json;
        if (FFileHelper::LoadFileToString(Json, *File(), FFileHelper::EHashOptions::None, FILEREAD_Silent))
        {
            if (!VibeJson::IsObject(Json))
                UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not read keys.json; the keys in it are ignored"));
            VibeJson::Each(Json, [&Out](FStringView Where, FStringView Raw) {
                const FString Key = VibeJson::Text(Raw).TrimStartAndEnd(); // someone may have edited it
                if (Sound(Key))
                    Out.Add(FString(Where), Key);
            });
        }
        return Out;
    }();
    return Keys;
}
} // namespace

FString File() { return FPaths::ConvertRelativePathToFull(FVibeSettings::Folder() / TEXT("keys.json")); }

bool Origin(const FString &Url, FString &Out, FString &Error)
{
    Out.Reset();
    const auto Fail = [&Error](const TCHAR *Why) {
        Error = Why;
        return false;
    };
    const FString Lower = Url.TrimStartAndEnd().ToLower();
    if (Lower.IsEmpty())
        return Fail(TEXT("There is no address for the AI yet."));
    // Anything that another reader of the address, such as curl, might understand differently.
    for (const TCHAR Char : Lower)
        if (Char <= ' ' || Char > '~' || Char == '\\' || Char == '@' || Char == '?' || Char == '#')
            return Fail(TEXT("The address can't have spaces, names, passwords or any of \\ @ ? # in it."));
    const bool bSecure = Lower.StartsWith(TEXT("https://"));
    if (!bSecure && !Lower.StartsWith(TEXT("http://")))
        return Fail(TEXT("The address has to start with https:// (or http:// for this computer)."));
    FString Host = Lower.RightChop(bSecure ? 8 : 7);
    int32 At = INDEX_NONE;
    if (Host.FindChar('/', At))
        Host.LeftInline(At);
    FString Port;
    const bool bV6 = Host.StartsWith(TEXT("["));
    if (Host.FindChar(bV6 ? ']' : ':', At))
    {
        Port = Host.RightChop(bV6 ? At + 1 : At);
        Host.LeftInline(bV6 ? At + 1 : At);
    }
    else if (bV6)
        return Fail(TEXT("The address has no proper host name."));
    const FString Name = bV6 ? Host.Mid(1, Host.Len() - 2) : Host;
    bool bGood = !Name.IsEmpty();
    for (const TCHAR Char : Name)
        bGood &= bV6 ? FChar::IsHexDigit(Char) || Char == ':' || Char == '.' : FChar::IsAlnum(Char) || Char == '-' || Char == '.' || Char == '_';
    if (!bGood)
        return Fail(TEXT("The address has no proper host name."));
    int32 Number = bSecure ? 443 : 80;
    if (!Port.IsEmpty())
    {
        const bool bNumber = Port.Len() >= 2 && Port.Len() <= 6 && Port[0] == ':' && FChar::IsDigit(Port[1]) && Port.RightChop(1).IsNumeric();
        Number = bNumber ? FCString::Atoi(*Port.RightChop(1)) : 0;
        if (Number < 1 || Number > 65535)
            return Fail(TEXT("The address has a port that can't be right."));
    }
    if (!bSecure && Host != TEXT("localhost") && Host != TEXT("127.0.0.1") && Host != TEXT("[::1]"))
        return Fail(TEXT("Only https:// is safe for a key. http:// works for this computer only (localhost)."));
    Out = (bSecure ? TEXT("https://") : TEXT("http://")) + Host;
    if (Number != (bSecure ? 443 : 80))
        Out += FString::Printf(TEXT(":%d"), Number);
    return true;
}

FString OriginOf(const FVibeSettings &Settings)
{
    FString Out, Error;
    Origin(Settings.Provider == EVibeProvider::Other ? Settings.OtherUrl : VibeWire::Anthropic, Out, Error);
    return Out;
}

bool Has(const FString &Where) { return All().Contains(Where); }

FString Load(const FString &Where) { return All().FindRef(Where); }

bool Save(const FString &Where, const FString &Key, FString &Error)
{
    const FString Bare = Key.TrimStartAndEnd();
    if (Where.IsEmpty())
    {
        Error = TEXT("Give the AI's address first.");
        return false;
    }
    if (!Bare.IsEmpty() && !Sound(Bare))
    {
        Error = TEXT("That doesn't look like a key: it has a space, a line break or an odd character in it. Copy it again.");
        return false;
    }
    if (Bare.IsEmpty())
        All().Remove(Where);
    else
        All().Add(Where, Bare);
    FString Json = TEXT("{}");
    for (const auto &[Its, Secret] : All())
        Json = VibeJson::With(Json, *Its, VibeJson::Quote(Secret));
    if (FFileHelper::SaveStringToFile(Json, *File(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        return true;
    UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not write keys.json"));
    Error = Bare.IsEmpty() ? TEXT("The key is forgotten for now, but its file could not be written, so it will be back next time. Delete it by hand: ") + File()
                           : FString(TEXT("The key could not be saved, so it works only until the game closes."));
    return false;
}
} // namespace VibeKeys
