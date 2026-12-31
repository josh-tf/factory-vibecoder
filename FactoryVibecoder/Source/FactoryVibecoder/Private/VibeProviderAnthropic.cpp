// Anthropic's Messages API, version 2026-10-21. https://platform.claude.com/docs/en/api/messages
#include "HAL/PlatformTime.h"
#include "Misc/Base64.h"
#include "VibeProviderParts.h"

class FVibeAnthropic final : public IVibeProvider
{
  public:
    explicit FVibeAnthropic(const FVibeSettings &Settings) : AskedModel(Settings.Model) {}

    virtual FString UserMessage(const FString &Text) const override { return TEXT("{\"role\":\"user\",\"content\":") + VibeJson::Quote(Text) + TEXT("}"); }

    virtual void AddResults(TArray<FString> &History, const TArray<FVibeToolCall> &Calls, const TArray<FVibeToolResult> &Results) const override
    {
        TArray<FString> Answers;
        for (int32 Index = 0; Index < Calls.Num(); ++Index)
        {
            const FVibeToolResult &Result = Results[Index];
            // A blank text block is refused.
            FString Content = TEXT("{\"type\":\"text\",\"text\":") + VibeJson::Quote(Result.Text.TrimStartAndEnd().IsEmpty() ? FString(TEXT("(nothing)")) : Result.Text) + TEXT("}");
            if (Result.Jpeg.Num())
                Content += TEXT(",{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":\"image/jpeg\",\"data\":\"") + FBase64::Encode(Result.Jpeg) + TEXT("\"}}");
            Answers.Add(TEXT("{\"type\":\"tool_result\",\"tool_use_id\":") + VibeJson::Quote(Calls[Index].Id) + (Result.bError ? TEXT(",\"is_error\":true") : TEXT("")) + TEXT(",\"content\":[") +
                       Content + TEXT("]}"));
        }
        History.Add(TEXT("{\"role\":\"user\",\"content\":[") + FString::Join(Answers, TEXT(",")) + TEXT("]}"));
    }

    virtual void Unthink(TArray<FString> &History) const override
    {
        for (FString &Message : History)
        {
            if (VibeJson::Text(VibeJson::Field(Message, TEXT("role"))) != TEXT("assistant"))
                continue;
            TArray<FString> Kept;
            VibeJson::Each(VibeJson::Field(Message, TEXT("content")), [&Kept](FStringView, FStringView Block) {
                if (!VibeJson::Text(VibeJson::Field(Block, TEXT("type"))).Contains(TEXT("thinking")))
                    Kept.Add(FString(Block));
            });
            Message = VibeJson::With(Message, TEXT("content"), TEXT("[") + FString::Join(Kept, TEXT(",")) + TEXT("]"));
        }
    }

    virtual FVibeRequest Request(const TArray<FString> &History, const FString &System, const TArray<FVibeTool> &Tools) const override
    {
        // Haiku has no fallback on the server.
        const bool bFallback = !AskedModel.StartsWith(TEXT("claude-haiku"));
        FVibeRequest Out;
        Out.Url = VibeWire::Anthropic + TEXT("/v1/messages");
        FString Origin, Error;
        VibeKeys::Origin(Out.Url, Origin, Error);
        Out.Headers = VibeWire::Headers(Origin);
        Out.Headers.Add(TEXT("anthropic-version"), TEXT("2026-10-21"));
        if (bFallback)
            Out.Headers.Add(TEXT("anthropic-beta"), TEXT("server-side-fallback-2026-07-01"));
        TArray<FString> Listed;
        for (const FVibeTool &Tool : Tools)
            Listed.Add(TEXT("{\"name\":") + VibeJson::Quote(Tool.Name) + TEXT(",\"description\":") + VibeJson::Quote(Tool.Description) + TEXT(",\"eager_input_streaming\":true,\"input_schema\":") +
                       Tool.InputSchema + TEXT("}"));
        Out.Body = TEXT("{\"model\":") + VibeJson::Quote(AskedModel) + TEXT(",\"max_tokens\":32000,\"stream\":true,\"output_config\":{\"effort\":\"medium\"},\"cache_control\":{\"type\":\"ephemeral\"}") +
                   (bFallback ? TEXT(",\"fallbacks\":\"default\"") : TEXT("")) + TEXT(",\"system\":[{\"type\":\"text\",\"text\":") + VibeJson::Quote(System) +
                   // Kept for an hour: the same in every chat, and players go off to build between two questions. The rest of the chat for 5 minutes, by the setting above.
                   TEXT(",\"cache_control\":{\"type\":\"ephemeral\",\"ttl\":\"1h\"}}],\"tools\":[") + FString::Join(Listed, TEXT(",")) +
                   TEXT("],\"messages\":[") + FString::Join(History, TEXT(",")) + TEXT("]}");
        return Out;
    }

    virtual void Begin(TFunction<void(const FString &)> OnText) override
    {
        Say = MoveTemp(OnText);
        Events = FVibeEvents();
        Blocks.Reset();
        Reply = FVibeReply();
        Reply.Model = AskedModel;
        StopReason.Reset();
        Letters = 0;
        ThinkingSince = Thought = 0.;
        bSaid = bCounted = bStopped = false;
    }

    virtual void Feed(TConstArrayView<uint8> Bytes) override
    {
        Events.Feed(Bytes, [this](const FString &Data) { On(Data); });
    }

    virtual FVibeReply End() override
    {
        FVibeReply Out = MoveTemp(Reply);
        if (!bCounted) // cut off before the count came. About four letters to a token; what it thought is billed too but not sent, so that goes by the clock
        {
            StopThinking();
            Out.Usage.Out = FMath::Max(Out.Usage.Out, Letters / 4 + int64(Thought * TokensPerSecond));
        }
        int32 LastFallback = INDEX_NONE;
        for (int32 Index = 0; Index < Blocks.Num(); ++Index)
            if (Blocks[Index].Type == TEXT("fallback"))
            {
                LastFallback = Index;
                const FString Model = VibeJson::Text(VibeJson::Field(VibeJson::Field(Blocks[Index].Raw, TEXT("to")), TEXT("model")));
                Out.Model = Model.IsEmpty() ? Out.Model : Model;
            }
        TArray<FString> Kept;
        bool bWorthKeeping = false; // thinking alone is not a message
        for (int32 Index = 0; Index < Blocks.Num(); ++Index)
        {
            const FBlock &Block = Blocks[Index];
            const bool bText = Block.Type == TEXT("text"), bTool = Block.Type == TEXT("tool_use");
            // What the first model thought and wanted to do means nothing to the one that took over.
            if (Index < LastFallback && !bText && Block.Type != TEXT("fallback"))
                continue;
            if (!Block.bDone && !bText)
                continue;
            FString Raw = Block.Raw;
            if (bText)
            {
                if (Block.Words.IsEmpty() || (!Block.bDone && VibeJson::Text(TEXT("\"") + Block.Words + TEXT("\"")).TrimStartAndEnd().IsEmpty()))
                    continue; // the API refuses it
                Raw = VibeJson::With(Raw, TEXT("text"), TEXT("\"") + Block.Words + TEXT("\""));
            }
            else if (Block.Type == TEXT("thinking"))
            {
                Raw = VibeJson::With(Raw, TEXT("thinking"), TEXT("\"") + Block.Words + TEXT("\""));
                Raw = VibeJson::With(Raw, TEXT("signature"), TEXT("\"") + Block.Signature + TEXT("\""));
            }
            else if (bTool)
            {
                Raw = VibeJson::With(Raw, TEXT("input"), VibeJson::Input(Block.Input));
                Out.Calls.Add({VibeJson::Text(VibeJson::Field(Raw, TEXT("id"))), VibeJson::Text(VibeJson::Field(Raw, TEXT("name"))), Block.Input});
            }
            bWorthKeeping |= bText || bTool;
            Kept.Add(Raw);
        }
        if (bWorthKeeping)
            Out.Message = TEXT("{\"role\":\"assistant\",\"content\":[") + FString::Join(Kept, TEXT(",")) + TEXT("]}");

        if (!Out.Error.IsEmpty())
            Out.Stop = EVibeStop::Broken;
        else if (!bStopped)
            Out.Error = VibeWire::CutOff;
        else if (StopReason == TEXT("end_turn") || StopReason == TEXT("stop_sequence"))
            Out.Stop = EVibeStop::Done;
        else if (StopReason == TEXT("tool_use") && Out.Calls.Num())
            Out.Stop = EVibeStop::Tools;
        else if (StopReason == TEXT("refusal"))
        {
            Out.Stop = EVibeStop::Refused;
            Out.Error = VibeWire::Refused;
        }
        else if (StopReason == TEXT("max_tokens") || StopReason == TEXT("model_context_window_exceeded"))
        {
            Out.Stop = EVibeStop::TooLong;
            Out.Error = VibeWire::TooLong;
        }
        else
            Out.Error = TEXT("The AI stopped for a reason this mod doesn't know. Try again.");
        return Out;
    }

    virtual TOptional<double> Cost(const FVibeUsage &Usage, const FString &Model) const override
    {
        struct FPrice // US dollars per million tokens
        {
            double In, Out, CacheRead;
        };
        FPrice Price = {5., 25., .5}; // an older model that took over: the dearest of them, so the cap errs on the safe side
        if (Model.StartsWith(TEXT("claude-opus-5-6")))
            Price = {4., 20., .2};
        else if (Model.StartsWith(TEXT("claude-sonnet-5")))
            Price = {2., 10., .1};
        else if (Model.StartsWith(TEXT("claude-haiku-5-5")))
            Price = Usage.In + Usage.CacheRead + Usage.CacheWrite > 100000 ? FPrice{.5, 2.5, .05} : FPrice{.1, .5, .01};
        return (Usage.In * Price.In + Usage.CacheRead * Price.CacheRead + Usage.CacheWrite * Price.In * 1.25 + Usage.CacheWriteLong * Price.In * .75 + Usage.Out * Price.Out) / 1e6;
    }

  private:
    struct FBlock
    {
        int64 Index = 0;
        FString Type;
        FString Raw; // as it started; whole already for types without deltas
        FString Words, Signature; // still escaped: pieces of a JSON string, joined
        FString Input;            // JSON, unescaped
        bool bDone = false;
    };

    void On(const FString &Data)
    {
        using namespace VibeJson;
        if (!IsObject(Data))
            return;
        const FString Type = Text(Field(Data, TEXT("type")));
        const int64 Index = Number(Field(Data, TEXT("index")), -1);
        FBlock *Block = Blocks.FindByPredicate([Index](const FBlock &One) { return One.Index == Index; });
        if (Type == TEXT("message_start"))
        {
            const FStringView Message = Field(Data, TEXT("message"));
            const FString Model = Text(Field(Message, TEXT("model")));
            Reply.Model = Model.IsEmpty() ? Reply.Model : Model;
            Count(Field(Message, TEXT("usage")));
        }
        else if (Type == TEXT("content_block_start") && !Block)
        {
            const FString Before = Blocks.Num() ? Blocks.Last().Type : FString();
            FBlock &New = Blocks.AddDefaulted_GetRef();
            New.Index = Index;
            New.Raw = FString(Field(Data, TEXT("content_block")));
            New.Type = Text(Field(New.Raw, TEXT("type")));
            StopThinking();
            if (New.Type.Contains(TEXT("thinking")))
                ThinkingSince = FPlatformTime::Seconds();
            const bool bText = New.Type == TEXT("text");
            if (bText && bSaid && Before != TEXT("text") && Before != TEXT("fallback"))
                Say(TEXT("\n\n"));
            New.Words = FString(Inside(Field(New.Raw, bText ? TEXT("text") : TEXT("thinking"))));
            New.Signature = FString(Inside(Field(New.Raw, TEXT("signature"))));
            if (bText && !New.Words.IsEmpty())
                Speak(Text(Field(New.Raw, TEXT("text"))));
            if (New.Type == TEXT("tool_use"))
            {
                // {} until the pieces come, unless it is whole already.
                const FString Whole = FString(Field(New.Raw, TEXT("input")));
                New.Input = Whole == TEXT("{}") ? FString() : Whole;
            }
        }
        else if (Type == TEXT("content_block_delta") && Block && !Block->bDone)
        {
            const FStringView Delta = Field(Data, TEXT("delta"));
            const FString Kind = Text(Field(Delta, TEXT("type")));
            FStringView Piece;
            if (Kind == TEXT("text_delta"))
            {
                Piece = Field(Delta, TEXT("text"));
                Block->Words += Inside(Piece);
                Speak(Text(Piece));
            }
            else if (Kind == TEXT("thinking_delta"))
            {
                Piece = Field(Delta, TEXT("thinking"));
                Block->Words += Inside(Piece);
            }
            else if (Kind == TEXT("signature_delta"))
            {
                Piece = Field(Delta, TEXT("signature"));
                Block->Signature += Inside(Piece);
            }
            else if (Kind == TEXT("input_json_delta"))
            {
                Piece = Field(Delta, TEXT("partial_json"));
                Block->Input += Text(Piece);
            }
            Letters += Piece.Len();
        }
        else if (Type == TEXT("content_block_stop") && Block)
        {
            Block->bDone = true;
            StopThinking();
        }
        else if (Type == TEXT("message_delta"))
        {
            const FString Reason = Text(Field(Field(Data, TEXT("delta")), TEXT("stop_reason")));
            StopReason = Reason.IsEmpty() ? StopReason : Reason;
            Count(Field(Data, TEXT("usage")));
            bCounted = true;
        }
        else if (Type == TEXT("message_stop"))
            bStopped = true;
        else if (Type == TEXT("error"))
            Reply.Error = VibeWire::Failed(Text(Field(Field(Data, TEXT("error")), TEXT("type"))));
    }

    void StopThinking()
    {
        Thought += ThinkingSince > 0. ? FPlatformTime::Seconds() - ThinkingSince : 0.;
        ThinkingSince = 0.;
    }

    void Speak(const FString &Words)
    {
        bSaid |= !Words.IsEmpty();
        if (!Words.IsEmpty())
            Say(Words);
    }

    /** Each count is a total so far, and a field may be left out. */
    void Count(FStringView Usage)
    {
        using namespace VibeJson;
        const auto Read = [](FStringView From, FVibeUsage &To) {
            To.In = Number(Field(From, TEXT("input_tokens")), To.In);
            To.CacheRead = Number(Field(From, TEXT("cache_read_input_tokens")), To.CacheRead);
            To.CacheWrite = Number(Field(From, TEXT("cache_creation_input_tokens")), To.CacheWrite);
            To.CacheWriteLong = Number(Field(Field(From, TEXT("cache_creation")), TEXT("ephemeral_1h_input_tokens")), To.CacheWriteLong);
            To.Out = Number(Field(From, TEXT("output_tokens")), To.Out);
        };
        Read(Usage, Reply.Usage);
        // After a fallback the totals above are only the last model's, but each try is billed.
        FVibeUsage Sum;
        Each(Field(Usage, TEXT("iterations")), [&](FStringView, FStringView Try) {
            FVibeUsage One;
            Read(Try, One);
            Sum.In += One.In;
            Sum.CacheRead += One.CacheRead;
            Sum.CacheWrite += One.CacheWrite;
            Sum.CacheWriteLong += One.CacheWriteLong;
            Sum.Out += One.Out;
        });
        if (Sum.Total() > Reply.Usage.Total())
            Reply.Usage = Sum;
    }

    const FString AskedModel;
    TFunction<void(const FString &)> Say;
    FVibeEvents Events;
    TArray<FBlock> Blocks;
    FVibeReply Reply;
    FString StopReason;
    int64 Letters = 0;
    static constexpr double TokensPerSecond = 100.; // a guess on the high side, so that the cap errs on the safe one
    double ThinkingSince = 0., Thought = 0.;        // seconds; 0: not thinking
    bool bSaid = false, bCounted = false, bStopped = false;
};

TUniquePtr<IVibeProvider> MakeVibeAnthropic(const FVibeSettings &Settings) { return MakeUnique<FVibeAnthropic>(Settings); }
