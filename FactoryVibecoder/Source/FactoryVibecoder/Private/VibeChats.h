#pragma once
// The chats of before: the newest few, one file each in Saved/FactoryVibecoder/chats on the player's own computer. Holds what the window showed, so
// no picture and no key. Also makes the short version of a chat that the AI gets instead of all of it.
#include "CoreMinimal.h"
#include "VibeAgent.h"

namespace VibeChats
{
constexpr int32 Most = 20;

FString Folder();
/** The newest first; read from disk the first time. */
const TArray<FVibeChat> &All();
/** Writes it in place of the one with its Id, as the newest. The oldest goes when there are too many. */
void Keep(const FVibeChat &Chat);
void Forget(const FString &Id);

FString Write(const FVibeChat &Chat);
/** False if it is no chat of ours. Id and Title are not in the file's text. */
bool Read(const FString &Json, FVibeChat &Out);
FString TitleOf(TConstArrayView<FVibeEntry> Entries);

/** What goes before the player's next message: what was said in Entries, at most about Room letters, the newest kept. "" if the AI knows of nothing in it. */
FString Digest(TConstArrayView<FVibeEntry> Entries, int32 Room);
/** The mock looks for these. */
inline const TCHAR *const DigestStart = TEXT("[From the game, not typed by the player: what was said earlier in this chat, shortened.");
inline const TCHAR *const DigestEnd = TEXT("[The player now says:]\n");
} // namespace VibeChats
