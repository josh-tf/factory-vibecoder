#pragma once
// How an AI is spoken to: one for Anthropic, one for the OpenAI chat format. Agent part (Private/VibeProvider*.cpp).
// A provider turns history into a request and a stream of bytes into a reply. It sends nothing itself: UVibeAgent does, with FHttpModule, and also
// does the retries, timeouts and cap. So the checks can feed it any bytes.
#include "CoreMinimal.h"
#include "VibeSettings.h"
#include "VibeTools.h"

/** A tool the AI wants to use. */
struct FVibeToolCall
{
    FString Id;
    FString Name;
    FString Input; // its JSON as it came; for FVibeTool::Parse
};

struct FVibeUsage
{
    int64 In = 0; // without what the cache read and wrote
    int64 CacheRead = 0;
    int64 CacheWrite = 0;
    int64 CacheWriteLong = 0; // of CacheWrite, what is kept for an hour, which costs more
    int64 Out = 0;
    int64 Total() const { return In + CacheRead + CacheWrite + Out; }
};

enum class EVibeStop : uint8
{
    Done,    // said what it had to
    Tools,   // Calls are to be run
    Refused,
    TooLong, // hit max_tokens; its Calls are not to be run
    Broken   // the stream ended early or made no sense
};

struct FVibeReply
{
    /** The whole assistant message for the history, as raw JSON. "" if there is nothing to keep. */
    FString Message;
    TArray<FVibeToolCall> Calls; // complete ones only
    EVibeStop Stop = EVibeStop::Broken;
    FVibeUsage Usage;
    FString Model; // which one answered; a fallback may have
    FString Error; // a plain sentence for the player, when there is something to say. Never a key
};

struct FVibeRequest
{
    FString Url;
    TMap<FString, FString> Headers; // has the key in it: never log
    FString Body;
};

class IVibeProvider
{
  public:
    virtual ~IVibeProvider() = default;
    static TUniquePtr<IVibeProvider> Make(const FVibeSettings &Settings);

    // History is a list of messages, each the raw JSON it was first written or received as. No message in it ever changes, but for Blind. It grows at the
    // end, and the agent takes its last turn off again when that was refused or never reached the AI. When it is long the agent cuts off its start, which
    // makes it another conversation to the AI: Unthink, then.
    virtual FString UserMessage(const FString &Text) const = 0;
    /** Results[i] answers Calls[i], pictures included; all of a turn in one go. */
    virtual void AddResults(TArray<FString> &History, const TArray<FVibeToolCall> &Calls, const TArray<FVibeToolResult> &Results) const = 0;
    virtual FVibeRequest Request(const TArray<FString> &History, const FString &System, const TArray<FVibeTool> &Tools) const = 0;

    /** A new reply. OnText gets the words as they come. */
    virtual void Begin(TFunction<void(const FString &)> OnText) = 0;
    /** This AI turns out to take no pictures: those in History become a line of text, and later ones are left out. False if there were none. */
    virtual bool Blind(TArray<FString> &History) { return false; }
    /** Takes out what the AI thought, which is only any good (and with Claude only accepted) after exactly what came before it. */
    virtual void Unthink(TArray<FString> &History) const {}
    /** The next bytes of the body, split anywhere, also inside a character. */
    virtual void Feed(TConstArrayView<uint8> Bytes) = 0;
    /** The body has ended, or was cut off. */
    virtual FVibeReply End() = 0;
    /** In US dollars, an estimate. Unset: unknown, so the cap counts tokens. */
    virtual TOptional<double> Cost(const FVibeUsage &Usage, const FString &Model) const = 0;
};
