#pragma once
// What both providers and the agent share: raw JSON, the event stream, and where Anthropic is.
#include "CoreMinimal.h"
#include "VibeProvider.h"

/** JSON as text. History must go back with the bytes it came with, so it is cut and joined, never parsed and written again. */
namespace VibeJson
{
/** Where the value that starts at At ends, or INDEX_NONE if it isn't strict JSON or nests over 32 deep. */
int32 Skip(FStringView Json, int32 At = 0, int32 Depth = 0);
/** Json is one strict object and nothing else. */
bool IsObject(FStringView Json);
/** Each entry of an object or a list, as raw values; Key is without its quotes, and "" in a list. Nothing for any other value. */
void Each(FStringView Json, TFunctionRef<void(FStringView Key, FStringView Value)> Do);
/** The raw value of a field, or "" without one. */
FStringView Field(FStringView Object, const TCHAR *Name);
/** The same object with a field's raw value replaced, or added at the end. */
FString With(FStringView Object, const TCHAR *Name, const FString &Raw);
/** What is between a raw string's quotes, still escaped. "" if it isn't a string. */
FStringView Inside(FStringView Raw);
/** Text as a JSON string, quotes and all. */
FString Quote(FStringView Plain);
/** The text of a raw string. "" if it isn't one. */
FString Text(FStringView Raw);
/** Or Else if it isn't a number. */
int64 Number(FStringView Raw, int64 Else);
/** A tool's input as it goes into the history: as it came, {} for none, and wrapped as {"INVALID_JSON":"..."} if it isn't an object. */
FString Input(const FString &Raw);
} // namespace VibeJson

/** Server-sent events: gives the data of each once it is complete, however the bytes are split. */
class FVibeEvents
{
  public:
    void Feed(TConstArrayView<uint8> Bytes, TFunctionRef<void(const FString &Data)> Do);

  private:
    TArray<uint8> Line; // whole lines only are turned into text, so a character is never cut
    FString Data;
};

namespace VibeWire
{
#if FACTORYVIBECODER_SELFTEST
extern FString Anthropic; // the checks point it at the mock
#else
inline const FString Anthropic = TEXT("https://api.anthropic.com");
#endif
/** The headers of every request to Origin, its key among them: never log. Authorization, also for Anthropic, which takes it like x-api-key: it is the
 *  one header that curl leaves out when a redirect goes to another host, and the engine can't be told not to follow redirects. */
TMap<FString, FString> Headers(const FString &Origin);
/** A sentence for an error that came inside a reply. Type may be "". */
FString Failed(const FString &Type);
extern const TCHAR *const CutOff, *const Refused, *const TooLong;
} // namespace VibeWire

TUniquePtr<IVibeProvider> MakeVibeAnthropic(const FVibeSettings &Settings);
TUniquePtr<IVibeProvider> MakeVibeOther(const FVibeSettings &Settings);
