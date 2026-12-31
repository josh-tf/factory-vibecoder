#pragma once
// The player's own choices, on their machine: Saved/FactoryVibecoder/settings.json, and the keys in a file of their own.
#include "CoreMinimal.h"
#include "VibeSettings.generated.h"

UENUM()
enum class EVibeProvider : uint8
{
    Anthropic,
    Other // anything that speaks the OpenAI chat format
};

/** No key in here: FVibeSettings may be logged and shown. */
USTRUCT()
struct FACTORYVIBECODER_API FVibeSettings
{
    GENERATED_BODY()
    UPROPERTY()
    EVibeProvider Provider = EVibeProvider::Anthropic;
    /** Anthropic's; one of Models(). */
    UPROPERTY()
    FString Model = TEXT("claude-opus-5-6");
    /** The other provider's, up to and without "/chat/completions", such as "http://localhost:11434/v1". */
    UPROPERTY()
    FString OtherUrl;
    UPROPERTY()
    FString OtherModel;
    /** What a session may cost, in US dollars, with Anthropic. */
    UPROPERTY()
    double CapUsd = 1.;
    /** What a session may use with the other provider, whose prices we don't know. */
    UPROPERTY()
    int64 CapTokens = 500000;
    /** The window has said what is sent to the AI. */
    UPROPERTY()
    bool bToldPrivacy = false;

    /** The one in use; read from disk the first time. */
    static const FVibeSettings &Get();
    /** Cleans, keeps and writes it. False if it could not be written; it is in use all the same. The window goes through UVibeAgent::UseSettings. */
    static bool Set(FVibeSettings New);
    /** Unknown model, numbers out of range, spaces: put right. */
    void Clean();
    /** The Claude models to choose from, the default first. */
    static const TArray<FString> &Models();
    /** Saved/FactoryVibecoder, where our files are. */
    static FString Folder();
};

/** The keys, and which address each may go to. Agent part (Private/VibeProvider*.cpp). A key is kept by origin, "https://api.anthropic.com", and only ever
 *  sent there, so changing the other provider's address never sends its key somewhere new. Never put one in a log, an error, the transcript,
 *  FVibeSettings, a replicated property or an RPC. */
namespace VibeKeys
{
/** Scheme, host and port of an address we may send a key to: https, or http to this computer. False with a sentence for the player on anything else,
 *  also a user name or password in the address. */
bool Origin(const FString &Url, FString &Out, FString &Error);
/** Where these settings' requests go; "" if the other provider's address is no good. */
FString OriginOf(const FVibeSettings &Settings);
bool Has(const FString &Origin);
/** "" without one. Only the provider code calls this. */
FString Load(const FString &Origin);
/** Trims it; an empty one forgets the saved one. False with a sentence for the player (never holding the key) if it has a line break or could not be written. */
bool Save(const FString &Origin, const FString &Key, FString &Error);
/** The file, to show the player where the plain text is. */
FString File();
} // namespace VibeKeys
