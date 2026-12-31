#include "VibeFree.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "VibeProviderParts.h"

namespace VibeFree
{
namespace
{
/** Body "": a GET. */
void Fetch(const FString &Url, const FString &Body, bool bSlow, TFunction<void(int32 Code, FString Text)> Done)
{
    const auto Http = FHttpModule::Get().CreateRequest();
    Http->SetURL(Url);
    Http->SetVerb(Body.IsEmpty() ? TEXT("GET") : TEXT("POST"));
    if (!Body.IsEmpty())
    {
        Http->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
        Http->SetContentAsString(Body);
    }
    Http->SetTimeout(bSlow ? 0.f : 20.f);
    if (bSlow)
        Http->SetActivityTimeout(0.f);
    Http->OnProcessRequestComplete().BindLambda([Done = MoveTemp(Done)](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk) {
        Done(bOk && Response ? Response->GetResponseCode() : 0, bOk && Response ? Response->GetContentAsString() : FString());
    });
    Http->ProcessRequest();
}

/** "" if Ollama did as it was told. */
FString Trouble(int32 Code, const FString &Text)
{
    if (Code == 0)
        return TEXT("Ollama doesn't answer. Is it still running?");
    const FString Said = VibeJson::Text(VibeJson::Field(Text, TEXT("error"))).Left(200);
    return Code == 200 && Said.IsEmpty() ? FString() : TEXT("Ollama could not do that. ") + (Said.IsEmpty() ? FString::Printf(TEXT("(%d)"), Code) : TEXT("It said: ") + Said);
}
} // namespace

TArray<FString> Usable(const FString &Json)
{
    using namespace VibeJson;
    TArray<FString> See, Rest;
    Each(Field(Json, TEXT("data")), [&](FStringView, FStringView Model) {
        const FString Id = Text(Field(Model, TEXT("id")));
        const FStringView Price = Field(Model, TEXT("pricing"));
        if (Id.IsEmpty())
            return;
        if (Price.IsEmpty()) // a server on this computer
            return void(See.Add(Id));
        if (Id.EndsWith(TEXT(":free")) && !Id.StartsWith(TEXT("~")) && Field(Model, TEXT("supported_parameters")).Contains(TEXT("\"tools\"")))
            (Field(Field(Model, TEXT("architecture")), TEXT("input_modalities")).Contains(TEXT("\"image\"")) ? See : Rest).Add(Id);
    });
    See.Append(Rest);
    // Our copy stands for the model it was made from.
    const TArray<FString> All = See;
    See.RemoveAll([&All](const FString &Id) { return All.Contains(Id + Suffix); });
    return See;
}

void List(const FString &Url, TFunction<void(TArray<FString>, FString)> Done)
{
    Fetch(Url + TEXT("/models"), FString(), false, [Done = MoveTemp(Done)](int32 Code, FString Text) {
        Done(Code == 200 ? Usable(Text) : TArray<FString>(), Code == 200 ? FString() : FString(TEXT("It doesn't answer.")));
    });
}

void Widen(const FString &Host, const FString &Model, TFunction<void(FString, FString)> Done)
{
    if (Model.EndsWith(Suffix) || Model.EndsWith(TEXT("cloud"))) // those don't run here
        return Done(Model, FString());
    const FString Made = Model + Suffix;
    Fetch(Host + TEXT("/api/create"),
          FString::Printf(TEXT("{\"model\":%s,\"from\":%s,\"parameters\":{\"num_ctx\":%d},\"stream\":false}"), *VibeJson::Quote(Made), *VibeJson::Quote(Model), Context), true,
          [Done = MoveTemp(Done), Made](int32 Code, FString Text) {
              const FString Why = Trouble(Code, Text);
              Done(Why.IsEmpty() ? Made : FString(), Why);
          });
}

void Download(const FString &Host, const FString &Model, TFunction<void(FString)> Done)
{
    // ponytail: no progress is shown. With "stream":true it comes as lines of JSON, if the wait bothers anyone.
    Fetch(Host + TEXT("/api/pull"), FString::Printf(TEXT("{\"model\":%s,\"stream\":false}"), *VibeJson::Quote(Model)), true, [Done = MoveTemp(Done)](int32 Code, FString Text) { Done(Trouble(Code, Text)); });
}
} // namespace VibeFree
