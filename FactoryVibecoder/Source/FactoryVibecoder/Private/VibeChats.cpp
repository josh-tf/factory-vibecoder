// See VibeChats.h.
#include "VibeChats.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "FactoryVibecoder.h"
#include "VibeProviderParts.h"

namespace VibeChats
{
namespace
{
constexpr int32 MostEntries = 200, LongestText = 20000, LongestDetail = 2000;
constexpr int64 BiggestFile = 8 * 1024 * 1024;

FString FileOf(const FString &Id) { return Folder() / Id + TEXT(".json"); }

TArray<FVibeChat> &Known()
{
    static TArray<FVibeChat> Chats = [] {
        TArray<FVibeChat> Out;
        TArray<FString> Files;
        IFileManager::Get().FindFiles(Files, *(Folder() / TEXT("*.json")), true, false);
        for (const FString &Name : Files)
        {
            FString Json;
            FVibeChat Chat;
            const FString Path = Folder() / Name;
            if (IFileManager::Get().FileSize(*Path) > BiggestFile || !FFileHelper::LoadFileToString(Json, *Path, FFileHelper::EHashOptions::None, FILEREAD_Silent) || !Read(Json, Chat))
            {
                UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not read a saved chat; it is left as it is: %s"), *Name);
                continue;
            }
            Chat.Id = FPaths::GetBaseFilename(Name);
            Out.Add(MoveTemp(Chat));
        }
        Out.Sort([](const FVibeChat &A, const FVibeChat &B) { return A.When > B.When; });
        return Out;
    }();
    return Chats;
}
} // namespace

FString Folder() { return FVibeSettings::Folder() / TEXT("chats"); }
const TArray<FVibeChat> &All() { return Known(); }

void Forget(const FString &Id)
{
    // Only one that we listed, so an Id never leads to another file.
    if (Known().RemoveAll([&Id](const FVibeChat &Each) { return Each.Id.Equals(Id); }) && !IFileManager::Get().Delete(*FileOf(Id), false, true, true) && IFileManager::Get().FileExists(*FileOf(Id)))
        UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not delete a saved chat: %s"), *Id);
}

void Keep(const FVibeChat &Chat)
{
    TArray<FVibeChat> &Chats = Known();
    Chats.RemoveAll([&Chat](const FVibeChat &Each) { return Each.Id.Equals(Chat.Id); });
    Chats.Insert(Chat, 0);
    if (!FFileHelper::SaveStringToFile(Write(Chat), *FileOf(Chat.Id), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        UE_LOG(LogFactoryVibecoder, Warning, TEXT("Could not save the chat; it is kept until the game closes"));
    while (Chats.Num() > Most)
        Forget(FString(Chats.Last().Id));
}

FString Write(const FVibeChat &Chat)
{
    TArray<FString> Entries;
    for (int32 Index = FMath::Max(0, Chat.Entries.Num() - MostEntries); Index < Chat.Entries.Num(); ++Index)
    {
        const FVibeEntry &Each = Chat.Entries[Index];
        Entries.Add(FString::Printf(TEXT("{\"who\":%d,\"text\":"), int32(Each.Who)) + VibeJson::Quote(Each.Text.Left(LongestText)) +
                    (Each.Detail.IsEmpty() ? FString() : TEXT(",\"detail\":") + VibeJson::Quote(Each.Detail.Left(LongestDetail))) + (Each.bError ? TEXT(",\"error\":true") : TEXT("")) +
                    (Each.bLeftOut ? TEXT(",\"left_out\":true") : TEXT("")) + TEXT("}"));
    }
    return TEXT("{\"when\":") + VibeJson::Quote(Chat.When.ToIso8601()) + TEXT(",\"place\":") + VibeJson::Quote(Chat.Place) + TEXT(",\"entries\":[\n") + FString::Join(Entries, TEXT(",\n")) + TEXT("\n]}");
}

bool Read(const FString &Json, FVibeChat &Out)
{
    Out = FVibeChat();
    if (!VibeJson::IsObject(Json) || !FDateTime::ParseIso8601(*VibeJson::Text(VibeJson::Field(Json, TEXT("when"))), Out.When))
        return false;
    Out.Place = VibeJson::Text(VibeJson::Field(Json, TEXT("place")));
    VibeJson::Each(VibeJson::Field(Json, TEXT("entries")), [&Out](FStringView, FStringView Raw) {
        FVibeEntry Entry;
        int64 Who = -1;
        VibeJson::Each(Raw, [&](FStringView Key, FStringView Value) {
            if (Key.Equals(TEXT("who")))
                Who = VibeJson::Number(Value, -1);
            else if (Key.Equals(TEXT("text")))
                Entry.Text = VibeJson::Text(Value);
            else if (Key.Equals(TEXT("detail")))
                Entry.Detail = VibeJson::Text(Value);
            else if (Key.Equals(TEXT("error")))
                Entry.bError = Value.Equals(TEXT("true"));
            else if (Key.Equals(TEXT("left_out")))
                Entry.bLeftOut = Value.Equals(TEXT("true"));
        });
        if (Who < 0 || Who > int64(EVibeWho::Notice) || Out.Entries.Num() >= MostEntries)
            return;
        Entry.Who = EVibeWho(Who);
        Out.Entries.Add(MoveTemp(Entry));
    });
    Out.Title = TitleOf(Out.Entries);
    return !Out.Title.IsEmpty();
}

FString TitleOf(TConstArrayView<FVibeEntry> Entries)
{
    for (const FVibeEntry &Each : Entries)
        if (Each.Who == EVibeWho::You)
        {
            FString Line = Each.Text.Left(120);
            for (TCHAR &Char : Line.GetCharArray())
                if (Char && uint32(Char) < 0x20)
                    Char = ' ';
            return Line.TrimStartAndEnd();
        }
    return FString();
}

FString Digest(TConstArrayView<FVibeEntry> Entries, int32 Room)
{
    constexpr int32 Longest = 1000; // letters of one message
    TArray<FString> Lines;          // the newest first
    bool bAll = true;
    for (int32 Index = Entries.Num() - 1; Index >= 0; --Index)
    {
        const FVibeEntry &Each = Entries[Index];
        if (Each.bLeftOut || Each.Who == EVibeWho::Notice || Each.Text.IsEmpty())
            continue;
        // In quotes and on one line, so nothing that was said can look like a line of its own.
        const FString Said = VibeJson::Quote(Each.Text.Len() > Longest ? Each.Text.Left(Longest) + TEXT("...") : Each.Text);
        FString Line = (Each.Who == EVibeWho::You ? TEXT("Player: ") : Each.Who == EVibeWho::Ai ? TEXT("You: ") : TEXT("You used: ")) + Said + (Each.Who == EVibeWho::Tool && Each.bError ? TEXT(" (didn't work)") : TEXT(""));
        Room -= Line.Len();
        if (Room < 0)
        {
            bAll = false;
            break;
        }
        Lines.Add(MoveTemp(Line));
    }
    if (Lines.IsEmpty())
        return FString();
    Algo::Reverse(Lines);
    return FString(DigestStart) + TEXT(" What the tools said is left out: look again before you rely on it, and don't use a tool id such as \"m12\" from here.]\n") + (bAll ? TEXT("") : TEXT("(Older parts are left out.)\n")) +
           FString::Join(Lines, TEXT("\n")) + TEXT("\n") + DigestEnd;
}
} // namespace VibeChats
