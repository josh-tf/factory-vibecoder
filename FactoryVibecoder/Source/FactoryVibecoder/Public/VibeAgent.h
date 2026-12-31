#pragma once
// The conversation: what the window and the CRT show, and all they can do with it. Agent part (Private/VibeAgent.cpp).
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "VibeSettings.h"
#include "VibeAgent.generated.h"

class AVibeTerminal;
struct FVibeAgentState;

enum class EVibeWho : uint8
{
    You,
    Ai,
    Tool,  // one line: "look()"
    Notice // from us: an error, the cap, a new chat
};

/** One thing in the transcript. */
struct FVibeEntry
{
    EVibeWho Who = EVibeWho::Notice;
    /** Plain text; the AI's may hold Markdown and grows while it streams. A tool's is its name and what it was given, short, on one line. */
    FString Text;
    /** Tool: what it said back, to show on demand. */
    FString Detail;
    /** Tool: has answered. Ai: has finished. */
    bool bDone = true;
    /** Tool: failed or was denied. Notice: an error. */
    bool bError = false;
    /** The AI doesn't know of it, and isn't told: it never got it, declined it, or was another AI. */
    bool bLeftOut = false;
};

/** A chat of before, kept on this computer. */
struct FVibeChat
{
    FString Id;    // its file's name
    FString Title; // the player's first message, on one line
    FString Place; // the save it was in; "" if unknown
    FDateTime When; // UTC: the end of its last turn
    TArray<FVibeEntry> Entries;
};

enum class EVibeState : uint8
{
    Idle,    // Send works
    Waiting, // asked, nothing back yet: time for a joke
    Talking, // words are streaming in
    Working, // a tool is running
    Asking   // GetApproval has the question, and Answer goes on
};

struct FVibeApproval
{
    FString Tool; // its name, for "Always allow ..."
    FString Text; // exactly what will change, in plain words. May have line breaks
};

enum class EVibeAnswer : uint8
{
    Yes,
    No,
    Always, // yes, and this tool doesn't ask again until the game closes
    Yolo    // yes, and no tool does
};

/** One per game, for its one local player, on the client. A dedicated server has none, except in a self-test build. Outlives the world: a new world is
 *  a new chat, but what was spent, Always and YOLO mode stay until the game closes. Each chat is kept (VibeChats.h) at the end of a turn. */
UCLASS()
class FACTORYVIBECODER_API UVibeAgent : public UGameInstanceSubsystem
{
    GENERATED_BODY()
  public:
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    /** Null on a dedicated server. Context: anything in a world. */
    static UVibeAgent *Get(const UObject *Context);

    /** Something shown has changed: entries, state, cost, settings or keys. At most once a frame, so redraw on it. */
    FSimpleMulticastDelegate OnChanged;

    /** False, and nothing happens, when it isn't Idle, Text is blank, or NeedsKey. When From, if given, loses its power, the turn ends. */
    bool Send(const FString &Text, const AVibeTerminal *From = nullptr);
    /** Ends the turn wherever it is; every open tool call is answered as stopped. What was said stays. Does nothing when Idle. */
    void Stop();
    /** A new chat, empty. Stops first. Doesn't reset the cost. */
    void Reset();
    /** Only while Asking. */
    void Answer(EVibeAnswer Given);

    /** The kept chats, the newest first; the one on screen is among them once it has had a turn. */
    const TArray<FVibeChat> &GetChats() const;
    /** Of the chat on screen; "" while it is empty. */
    const FString &GetChatId() const;
    /** Shows it, to go on with: the AI gets a short version of it with the next message. Only while Idle: false otherwise, or when it is gone. */
    bool OpenChat(const FString &Id);
    /** For good. The one on screen makes way for an empty one. Only while Idle: false otherwise. */
    bool DeleteChat(const FString &Id);

    /** For the window, each frame: the name of a blueprint this turn made, once the turn is over and this machine knows it; then close and
     *  VibeBuild::HandOver it. "" otherwise. It comes once. */
    FString TakeBlueprint();
    /** For a window that opens: one that was made while no window was open stays in the build menu, and doesn't close this one. */
    void DropBlueprint();

    const TArray<FVibeEntry> &GetEntries() const;
    EVibeState GetState() const;
    /** Only while Asking. */
    const FVibeApproval *GetApproval() const;

    /** Saves and uses these. Another provider, model or address starts a new chat, with a notice. Only while Idle: false otherwise. */
    bool UseSettings(const FVibeSettings &New);
    /** For VibeKeys::OriginOf the settings in use. Empty forgets it. False with a sentence for the player. */
    bool UseKey(const FString &Key, FString &Error);
    /** There is no key, and there has to be one (all but another provider on this computer). */
    bool NeedsKey() const;

    /** This session, over all chats: an estimate in US dollars, or unset with the other provider. */
    TOptional<double> GetCost() const;
    int64 GetTokens() const;
    /** The session's cap is reached: Send only says so until RaiseCap, which adds the settings' cap once more, for this session. */
    bool IsCapped() const;
    void RaiseCap();

    bool IsYolo() const;
    void SetYolo(bool bOn); // off also forgets every Always

  private:
    /** All its state, private to VibeAgent.cpp. */
    friend struct FVibeAgentState;
    TSharedPtr<FVibeAgentState> State;
};
