// The OpenAI chat format (POST .../chat/completions, streamed), which most other AIs and local servers speak too.
#include "Misc/Base64.h"
#include "VibeProviderParts.h"

class FVibeOther final : public IVibeProvider
{
  public:
    explicit FVibeOther(const FVibeSettings &Settings) : AskedModel(Settings.OtherModel), Url(Settings.OtherUrl + TEXT("/chat/completions")) {}

    virtual FString UserMessage(const FString &Text) const override { return TEXT("{\"role\":\"user\",\"content\":") + VibeJson::Quote(Text) + TEXT("}"); }

    virtual void AddResults(TArray<FString> &History, const TArray<FVibeToolCall> &Calls, const TArray<FVibeToolResult> &Results) const override
    {
        FString Pictures;
        for (int32 Index = 0; Index < Calls.Num(); ++Index)
        {
            const FVibeToolResult &Result = Results[Index];
            History.Add(TEXT("{\"role\":\"tool\",\"tool_call_id\":") + VibeJson::Quote(Calls[Index].Id) + TEXT(",\"content\":") +
                        VibeJson::Quote((Result.bError ? TEXT("Error: ") : TEXT("")) + Result.Text) + TEXT("}"));
            if (Result.Jpeg.Num())
                Pictures += TEXT(",{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,") + FBase64::Encode(Result.Jpeg) + TEXT("\"}}");
        }
        if (!Pictures.IsEmpty()) // a tool message can only hold text
            History.Add(bBlind ? UserMessage(NoEyes) : PictureStart + Pictures + TEXT("]}"));
    }

    virtual bool Blind(TArray<FString> &History) override
    {
        bool bAny = false;
        for (FString &Message : History)
            if (Message.StartsWith(PictureStart))
            {
                Message = UserMessage(NoEyes);
                bAny = true;
            }
        bBlind |= bAny;
        return bAny;
    }

    virtual FVibeRequest Request(const TArray<FString> &History, const FString &System, const TArray<FVibeTool> &Tools) const override
    {
        FVibeRequest Out;
        Out.Url = Url;
        FString Origin, Error;
        VibeKeys::Origin(Url, Origin, Error);
        Out.Headers = VibeWire::Headers(Origin);
        TArray<FString> Listed;
        for (const FVibeTool &Tool : Tools)
            Listed.Add(TEXT("{\"type\":\"function\",\"function\":{\"name\":") + VibeJson::Quote(Tool.Name) + TEXT(",\"description\":") + VibeJson::Quote(Tool.Description) + TEXT(",\"parameters\":") +
                       Tool.InputSchema + TEXT("}}"));
        Out.Body = TEXT("{\"model\":") + VibeJson::Quote(AskedModel) + TEXT(",\"stream\":true,\"stream_options\":{\"include_usage\":true},\"tools\":[") + FString::Join(Listed, TEXT(",")) +
                   TEXT("],\"messages\":[{\"role\":\"system\",\"content\":") + VibeJson::Quote(System) + TEXT("}");
        for (const FString &Message : History)
            Out.Body += TEXT(",") + Message;
        Out.Body += TEXT("]}");
        return Out;
    }

    virtual void Begin(TFunction<void(const FString &)> OnText) override
    {
        Say = MoveTemp(OnText);
        Events = FVibeEvents();
        Reply = FVibeReply();
        Reply.Model = AskedModel;
        Wanted.Reset();
        Words.Reset();
        Finish.Reset();
        Letters = 0;
        bCounted = false;
    }

    virtual void Feed(TConstArrayView<uint8> Bytes) override
    {
        Events.Feed(Bytes, [this](const FString &Data) { On(Data); });
    }

    virtual FVibeReply End() override
    {
        FVibeReply Out = MoveTemp(Reply);
        if (!bCounted)
            Out.Usage.Out = Letters / 4;
        if (!Out.Error.IsEmpty())
            Out.Stop = EVibeStop::Broken;
        else if (Finish.IsEmpty())
            Out.Error = VibeWire::CutOff;
        else if (Finish == TEXT("length"))
        {
            Out.Stop = EVibeStop::TooLong;
            Out.Error = VibeWire::TooLong;
        }
        else if (Finish == TEXT("content_filter"))
        {
            Out.Stop = EVibeStop::Refused;
            Out.Error = VibeWire::Refused;
        }
        else // "stop" or "tool_calls", but not every server is exact about which
            Out.Stop = Wanted.Num() ? EVibeStop::Tools : EVibeStop::Done;

        TArray<FString> Listed;
        // Nothing here says when a call is complete, but for the end of the whole reply.
        if (Out.Stop == EVibeStop::Tools)
            for (FCall &Call : Wanted)
            {
                if (Call.Id.IsEmpty()) // some local servers give none
                    Call.Id = TEXT("call_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
                Listed.Add(TEXT("{\"id\":") + VibeJson::Quote(Call.Id) + TEXT(",\"type\":\"function\",\"function\":{\"name\":") + VibeJson::Quote(Call.Name) + TEXT(",\"arguments\":") +
                           VibeJson::Quote(VibeJson::Input(Call.Input)) + TEXT("}}"));
                Out.Calls.Add({Call.Id, Call.Name, Call.Input});
            }
        if (!Words.IsEmpty() || Listed.Num())
            Out.Message = TEXT("{\"role\":\"assistant\",\"content\":") + (Words.IsEmpty() ? FString(TEXT("null")) : TEXT("\"") + Words + TEXT("\"")) +
                          (Listed.Num() ? TEXT(",\"tool_calls\":[") + FString::Join(Listed, TEXT(",")) + TEXT("]") : FString()) + TEXT("}");
        return Out;
    }

    virtual TOptional<double> Cost(const FVibeUsage &, const FString &) const override { return {}; }

  private:
    struct FCall
    {
        int64 Index = 0;
        FString Id, Name;
        FString Input;
    };

    void On(const FString &Data)
    {
        using namespace VibeJson;
        if (!IsObject(Data)) // "[DONE]"
            return;
        const FStringView Error = Field(Data, TEXT("error"));
        if (!Error.IsEmpty() && !Error.Equals(TEXT("null")))
        {
            Reply.Error = VibeWire::Failed(Text(Field(Error, TEXT("type"))) + Text(Field(Error, TEXT("code"))));
            return;
        }
        const FStringView Usage = Field(Data, TEXT("usage")); // once, or a total with every piece
        if (Usage.StartsWith(TEXT('{')))
        {
            Reply.Usage.In = Number(Field(Usage, TEXT("prompt_tokens")), Reply.Usage.In);
            Reply.Usage.Out = Number(Field(Usage, TEXT("completion_tokens")), Reply.Usage.Out);
            bCounted = true;
        }
        FStringView Choice; // the only one
        Each(Field(Data, TEXT("choices")), [&](FStringView, FStringView One) { Choice = Choice.IsEmpty() ? One : Choice; });
        const FString Reason = Text(Field(Choice, TEXT("finish_reason")));
        Finish = Reason.IsEmpty() ? Finish : Reason;
        const FStringView Delta = Field(Choice, TEXT("delta")), Piece = Field(Delta, TEXT("content"));
        if (!Inside(Piece).IsEmpty())
        {
            Words += Inside(Piece);
            Letters += Piece.Len();
            Say(Text(Piece));
        }
        Each(Field(Delta, TEXT("tool_calls")), [&](FStringView, FStringView One) {
            const FString Id = Text(Field(One, TEXT("id")));
            const int64 Index = Number(Field(One, TEXT("index")), Wanted.Num() ? Wanted.Last().Index : 0);
            FCall *Call = nullptr;
            for (FCall &Known : Wanted) // the last with this index
                Call = Known.Index == Index ? &Known : Call;
            if (!Call || (!Id.IsEmpty() && !Call->Id.IsEmpty() && Id != Call->Id)) // some servers number every call 0
            {
                Call = &Wanted.AddDefaulted_GetRef();
                Call->Index = Index;
            }
            Call->Id = Id.IsEmpty() ? Call->Id : Id;
            const FStringView Function = Field(One, TEXT("function")), Arguments = Field(Function, TEXT("arguments"));
            const FString Name = Text(Field(Function, TEXT("name")));
            Call->Name = Name.IsEmpty() ? Call->Name : Name;
            Call->Input += Text(Arguments);
            Letters += Arguments.Len();
        });
    }

    const FString PictureStart = TEXT("{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"(The picture that the tool took.)\"}");
    static constexpr const TCHAR *NoEyes = TEXT("(You can't see pictures. Use inspect, nearby and machines instead of look, and don't guess what the picture shows.)");
    bool bBlind = false;
    const FString AskedModel, Url;
    TFunction<void(const FString &)> Say;
    FVibeEvents Events;
    TArray<FCall> Wanted;
    FVibeReply Reply;
    FString Words; // still escaped
    FString Finish;
    int64 Letters = 0;
    bool bCounted = false;
};

TUniquePtr<IVibeProvider> MakeVibeOther(const FVibeSettings &Settings) { return MakeUnique<FVibeOther>(Settings); }
