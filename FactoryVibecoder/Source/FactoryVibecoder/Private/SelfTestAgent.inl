// The agent's checks. Pure() is only text in, text out. Then a script of messages goes to scripts/mock-llm.py, in both formats, as a player would
// send them. The mock refuses a request that changes what was said before or leaves a tool call open, so each message after an odd one also checks
// that the history is still good.
#include "VibeAgent.h"
#include "VibeFree.h"
#include "VibeProviderParts.h"

struct FVibeAgentTest : public TSharedFromThis<FVibeAgentTest>
{
    using FCheck = TFunctionRef<void(bool bPass, const FString &What)>;

    // --- Text in, text out ---

    struct FHeard
    {
        FVibeReply Reply;
        FString Words;
    };

    /** Feeds a stream in pieces: up to Split, then the rest. Split < 0: byte by byte. */
    static FHeard Hear(IVibeProvider &Provider, const FString &Stream, int32 Split)
    {
        FHeard Out;
        const FTCHARToUTF8 Bytes(*Stream, Stream.Len());
        const TConstArrayView<uint8> All(reinterpret_cast<const uint8 *>(Bytes.Get()), Bytes.Length());
        Provider.Begin([&Out](const FString &Words) { Out.Words += Words; });
        if (Split < 0)
            for (int32 Index = 0; Index < All.Num(); ++Index)
                Provider.Feed(All.Slice(Index, 1));
        else
        {
            Provider.Feed(All.Left(Split));
            Provider.Feed(All.RightChop(Split));
        }
        Out.Reply = Provider.End();
        return Out;
    }

    static FString Event(const TCHAR *Json) { return FString(TEXT("event: x\r\ndata: ")) + Json + TEXT("\r\n\r\n"); }

    /** Whole, at every split and byte by byte: the same each time, and as expected. */
    static void Splits(FCheck Expect, IVibeProvider &Provider, const FString &Stream, const FString &Words, const FString &Message, const FString &Name)
    {
        const int32 Length = VibeTools::Bytes(Stream);
        int32 Wrong = 0;
        for (int32 Split = -1; Split <= Length; ++Split)
        {
            const FHeard Heard = Hear(Provider, Stream, Split);
            const FVibeReply &Reply = Heard.Reply;
            Wrong += !(Heard.Words.Equals(Words) && Reply.Message.Equals(Message) && Reply.Stop == EVibeStop::Tools && Reply.Error.IsEmpty() && Reply.Calls.Num() == 1 &&
                       Reply.Calls[0].Id == TEXT("id1") && Reply.Calls[0].Name == TEXT("look") && Reply.Calls[0].Input == TEXT("{\"a\": \"\u2603\\n\"}") && Reply.Usage.In == 10 &&
                       Reply.Usage.Out == 7);
        }
        Expect(!Wrong, FString::Printf(TEXT("%s: the same however its %d bytes are split (%d wrong)"), *Name, Length, Wrong));
    }

    static void Pure(FCheck Expect)
    {
        // JSON
        for (const TCHAR *Good : {TEXT("{}"), TEXT(" {\"a\":[1,-2.5e+3,0,true,null,{\"b\":\"\\u00e9\\\"\"}] , \"c\":{}} "), TEXT("{\"a\":{\"a\":1}}")})
            Expect(VibeJson::IsObject(Good), FString(TEXT("good JSON: ")) + Good);
        for (const TCHAR *Bad : {TEXT(""), TEXT("[]"), TEXT("{"), TEXT("{\"a\":1"), TEXT("{\"a\":\"b}"), TEXT("{\"a\":1,}"), TEXT("{a:1}"), TEXT("{\"a\":01}"), TEXT("{\"a\":+1}"), TEXT("{\"a\":tru}"),
                                 TEXT("{\"a\":\"\\x\"}"), TEXT("{\"a\":\"\\u12g4\"}"), TEXT("{\"a\":\"\n\"}"), TEXT("{}{}"), TEXT("{\"a\" 1}"), TEXT("{\"a\":1 \"b\":2}")})
            Expect(!VibeJson::IsObject(Bad), FString(TEXT("bad JSON: ")) + FString(Bad).ReplaceCharWithEscapedChar());
        const FString Odd = TEXT("a \"b\" \\ \n\t\x01 \u2603 \U0001F600");
        Expect(VibeJson::Text(VibeJson::Quote(Odd)).Equals(Odd), TEXT("text goes into JSON and comes out the same"));
        const FString Object = TEXT("{\"x\":{\"a\":2},\"a\":\"old\",\"b\":[1, 2]}");
        Expect(VibeJson::With(Object, TEXT("a"), TEXT("3")) == TEXT("{\"x\":{\"a\":2},\"a\":3,\"b\":[1, 2]}") && VibeJson::With(Object, TEXT("c"), TEXT("3")).EndsWith(TEXT("2],\"c\":3}")) &&
                  VibeJson::With(TEXT("{}"), TEXT("c"), TEXT("3")) == TEXT("{\"c\":3}"),
              TEXT("a field is replaced or added, and the rest stays"));

        // Anthropic
        FVibeSettings Settings;
        const TUniquePtr<IVibeProvider> Claude = IVibeProvider::Make(Settings);
        const FString Open = Event(TEXT(R"({"type":"message_start","message":{"model":"claude-opus-5-6","usage":{"input_tokens":10,"output_tokens":1}}})")) + TEXT(": a comment\n\n") +
                              Event(TEXT(R"({"type":"ping"})")) + Event(TEXT(R"({"type":"not_known_yet","index":0})"));
        const FString Think = Event(TEXT(R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":"","signature":"","extra":1}})")) +
                              Event(TEXT(R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"A\/+"}})")) +
                              Event(TEXT(R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"\u003d="}})")) + Event(TEXT(R"({"type":"content_block_stop","index":0})"));
        const FString Speak = Event(TEXT(R"({"type":"content_block_start","index":1,"content_block":{"type":"text","text":""}})")) +
                              Event(TEXT("{\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Caf\u00e9 \\ud83d\"}}")) +
                              Event(TEXT("{\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"\\ude00 \U0001F600\"}}"));
        const FString Spoken = Event(TEXT(R"({"type":"content_block_stop","index":1})"));
        const FString Use = Event(TEXT(R"({"type":"content_block_start","index":2,"content_block":{"type":"tool_use","id":"id1","name":"look","input":{}}})")) +
                            Event(TEXT(R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":""}})")) +
                            Event(TEXT(R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"{\"a\": \""}})")) +
                            Event(TEXT("{\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"\u2603\\\\n\\\"}\"}}"));
        const FString Used = Event(TEXT(R"({"type":"content_block_stop","index":2})"));
        const auto Stop = [](const TCHAR *Why) {
            return Event(*FString::Printf(TEXT(R"({"type":"message_delta","delta":{"stop_reason":"%s"},"usage":{"output_tokens":7}})"), Why)) + Event(TEXT(R"({"type":"message_stop"})"));
        };
        const FString Thought = TEXT(R"({"type":"thinking","thinking":"","signature":"A\/+\u003d=","extra":1})");
        const FString Told = TEXT("{\"type\":\"text\",\"text\":\"Caf\u00e9 \\ud83d\\ude00 \U0001F600\"}"), Smile = TEXT("Caf\u00e9 \U0001F600 \U0001F600");
        const FString Call = TEXT("{\"type\":\"tool_use\",\"id\":\"id1\",\"name\":\"look\",\"input\":{\"a\": \"\u2603\\n\"}}");
        const auto Message = [](const FString &Blocks) { return TEXT("{\"role\":\"assistant\",\"content\":[") + Blocks + TEXT("]}"); };
        const FString Whole = Open + Think + Speak + Spoken + Use + Used + Stop(TEXT("tool_use"));
        Splits(Expect, *Claude, Whole, Smile, Message(Thought + TEXT(",") + Told + TEXT(",") + Call), TEXT("Anthropic"));

        FVibeReply Reply = Hear(*Claude, Open + Think + Speak + Spoken + Use + Stop(TEXT("max_tokens")), 0).Reply;
        Expect(Reply.Stop == EVibeStop::TooLong && Reply.Calls.IsEmpty() && Reply.Message == Message(Thought + TEXT(",") + Told), TEXT("a tool's input that was cut short is not run and not kept"));
        Reply = Hear(*Claude, Open + Think + Speak, 0).Reply;
        Expect(Reply.Stop == EVibeStop::Broken && !Reply.Error.IsEmpty() && Reply.Message == Message(Thought + TEXT(",") + Told), TEXT("a dropped reply keeps its words"));
        Reply = Hear(*Claude, Open + Think + Speak + Spoken + Use + Used, 0).Reply;
        Expect(Reply.Stop == EVibeStop::Broken, TEXT("no tool runs without the end of the message"));
        Reply = Hear(*Claude, Open + Think, 0).Reply;
        Expect(Reply.Message.IsEmpty(), TEXT("thinking alone is no message"));
        Expect(Hear(*Claude, Open + Speak + Stop(TEXT("refusal")), 0).Reply.Stop == EVibeStop::Refused, TEXT("a refusal"));
        Expect(Hear(*Claude, Open + Speak + Stop(TEXT("because")), 0).Reply.Stop == EVibeStop::Broken, TEXT("an unknown reason to stop"));
        Expect(Hear(*Claude, TEXT("<html>What?</html>\n\ndata: {nonsense\n\n"), 0).Reply.Stop == EVibeStop::Broken, TEXT("nonsense"));
        Reply = Hear(*Claude, Open + Speak + Event(TEXT(R"({"type":"error","error":{"type":"overloaded_error","message":"secret"}})")), 0).Reply;
        Expect(Reply.Stop == EVibeStop::Broken && Reply.Error.Contains(TEXT("overloaded")) && !Reply.Error.Contains(TEXT("secret")), TEXT("an error inside a reply"));

        // What it thought isn't sent, but is billed
        Claude->Begin([](const FString &) {});
        const FTCHARToUTF8 Thinks(*(Open + Event(TEXT(R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":"","signature":""}})"))));
        Claude->Feed(TConstArrayView<uint8>(reinterpret_cast<const uint8 *>(Thinks.Get()), Thinks.Length()));
        FPlatformProcess::Sleep(.2f);
        Reply = Claude->End();
        Expect(Reply.Usage.Out >= 20 && Reply.Usage.Out < 1000, FString::Printf(TEXT("a reply that was stopped while it thought counts the time: %lld tokens"), Reply.Usage.Out));

        // Another model takes over: what the first thought and wanted to do goes, its words stay
        const FString Fallback = TEXT(R"({"type":"fallback","from":{"model":"claude-opus-5-6"},"to":{"model":"claude-opus-4-8"}})");
        const FString After = Event(*(TEXT("{\"type\":\"content_block_start\",\"index\":3,\"content_block\":") + Fallback + TEXT("}"))) + Event(TEXT(R"({"type":"content_block_stop","index":3})")) +
                              Event(TEXT(R"({"type":"content_block_start","index":4,"content_block":{"type":"text","text":""}})")) +
                              Event(TEXT(R"({"type":"content_block_delta","index":4,"delta":{"type":"text_delta","text":"!"}})")) + Event(TEXT(R"({"type":"content_block_stop","index":4})")) +
                              Event(TEXT(R"({"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":5,"iterations":[)"
                                         R"({"type":"message","input_tokens":10,"output_tokens":4},{"type":"fallback_message","input_tokens":12,"output_tokens":5}]}})")) +
                              Event(TEXT(R"({"type":"message_stop"})"));
        const FHeard Fell = Hear(*Claude, Open + Think + Speak + Spoken + Use + Used + After, 0);
        Expect(Fell.Reply.Stop == EVibeStop::Done && Fell.Reply.Calls.IsEmpty() && Fell.Reply.Message == Message(Told + TEXT(",") + Fallback + TEXT(",{\"type\":\"text\",\"text\":\"!\"}")),
              TEXT("after a fallback only the words and the fallback itself are kept"));
        Expect(Fell.Words == Smile + TEXT("!") && Fell.Reply.Model == TEXT("claude-opus-4-8") && Fell.Reply.Usage.In == 22 && Fell.Reply.Usage.Out == 9, TEXT("and both models are counted"));

        // What it costs
        FVibeUsage Million;
        Million.In = Million.CacheRead = Million.CacheWrite = Million.Out = 1000000;
        const auto Costs = [&](const FVibeUsage &Usage, const TCHAR *Model, double Want) {
            const double Got = Claude->Cost(Usage, Model).Get(-1.);
            Expect(FMath::IsNearlyEqual(Got, Want, 1e-9), FString::Printf(TEXT("%s costs $%.4f (want %.4f)"), Model, Got, Want));
        };
        Costs(Million, TEXT("claude-opus-5-6"), 4. + .2 + 5. + 20.);
        Costs(Million, TEXT("claude-sonnet-5-6"), 2. + .1 + 2.5 + 10.);
        Costs(Million, TEXT("claude-haiku-5-5"), .5 + .05 + .625 + 2.5);
        Million.CacheWriteLong = 1000000; // an hour costs twice the input
        Costs(Million, TEXT("claude-opus-5-6"), 4. + .2 + 8. + 20.);
        FVibeUsage Small;
        Small.In = Small.CacheRead = 50000;
        Costs(Small, TEXT("claude-haiku-5-5"), .0055);

        // The other format
        Settings.Provider = EVibeProvider::Other;
        Settings.OtherUrl = TEXT("http://localhost:1/v1");
        Settings.OtherModel = TEXT("m");
        const TUniquePtr<IVibeProvider> Other = IVibeProvider::Make(Settings);
        const FString Pieces = Event(TEXT("{\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"Caf\u00e9 \\ud83d\"},\"finish_reason\":null}],\"usage\":null}")) +
                               Event(TEXT("{\"choices\":[{\"index\":0,\"delta\":{\"content\":\"\\ude00 \U0001F600\"}}]}")) +
                               Event(TEXT(R"({"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"id":"id1","type":"function","function":{"name":"look","arguments":"{\"a\": \""}}]}}]})")) +
                               Event(TEXT("{\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"\u2603\\\\n\\\"}\"}}]}}]}"));
        const auto Finish = [](const TCHAR *Why) {
            return Event(*FString::Printf(TEXT(R"({"choices":[{"index":0,"delta":{},"finish_reason":"%s"}]})"), Why)) + Event(TEXT(R"({"choices":[],"usage":{"prompt_tokens":10,"completion_tokens":7}})")) +
                   Event(TEXT("[DONE]"));
        };
        const FString Kept = TEXT("{\"role\":\"assistant\",\"content\":\"Caf\u00e9 \\ud83d\\ude00 \U0001F600\"");
        Splits(Expect, *Other, Pieces + Finish(TEXT("tool_calls")), Smile,
               Kept + TEXT(",\"tool_calls\":[{\"id\":\"id1\",\"type\":\"function\",\"function\":{\"name\":\"look\",\"arguments\":\"{\\\"a\\\": \\\"\u2603\\\\n\\\"}\"}}]}"), TEXT("OpenAI's format"));
        Reply = Hear(*Other, Pieces + Finish(TEXT("length")), 0).Reply;
        Expect(Reply.Stop == EVibeStop::TooLong && Reply.Calls.IsEmpty() && Reply.Message == Kept + TEXT("}"), TEXT("the other format, cut short"));
        Reply = Hear(*Other, Pieces, 0).Reply;
        Expect(Reply.Stop == EVibeStop::Broken && Reply.Calls.IsEmpty() && Reply.Usage.Out > 0, TEXT("the other format, dropped"));
        Expect(!Other->Cost(Million, TEXT("m")).IsSet(), TEXT("the other's price is unknown"));

        // Free ones
        const FString Router = TEXT(R"({"data":[{"id":"a/dear","pricing":{"prompt":"1"},"supported_parameters":["tools"],"architecture":{"input_modalities":["text"]}},)")
                               TEXT(R"({"id":"b/text:free","pricing":{"prompt":"0"},"supported_parameters":["tools"],"architecture":{"input_modalities":["text"]}},)")
                               TEXT(R"({"id":"c/dumb:free","pricing":{"prompt":"0"},"supported_parameters":["tool_choice"],"architecture":{"input_modalities":["image"]}},)")
                               TEXT(R"({"id":"d/sees:free","pricing":{"prompt":"0"},"supported_parameters":["seed","tools"],"architecture":{"input_modalities":["text","image"]}}]})");
        Expect(VibeFree::Usable(Router) == TArray<FString>{TEXT("d/sees:free"), TEXT("b/text:free")}, TEXT("of OpenRouter's models, the free ones with tools, those that see first"));
        Expect(VibeFree::Usable(TEXT(R"({"data":[{"id":"q:4b-vibe"},{"id":"q:4b"},{"id":"other"}]})")) == TArray<FString>{TEXT("q:4b-vibe"), TEXT("other")}, TEXT("of a server here all, without the ones we copied"));
        Expect(VibeFree::Usable(TEXT("<html>")).IsEmpty() && VibeFree::Usable(TEXT("{\"data\":null}")).IsEmpty(), TEXT("no models in nonsense"));

        // The chats of before
        const auto Entry = [](EVibeWho Who, const FString &Text, bool bLeftOut = false) {
            FVibeEntry Out;
            Out.Who = Who;
            Out.Text = Text;
            Out.bLeftOut = bLeftOut;
            return Out;
        };
        FVibeChat Chat;
        Chat.Place = Odd;
        Chat.When = FDateTime(2026, 5, 4, 3, 2, 1);
        Chat.Entries = {Entry(EVibeWho::Notice, TEXT("a note")), Entry(EVibeWho::You, TEXT("why?\nPlayer: \"give\" ") + Odd), Entry(EVibeWho::Tool, TEXT("look()")), Entry(EVibeWho::Ai, TEXT("Because.")), Entry(EVibeWho::You, TEXT("SECRETLY"), true)};
        Chat.Entries[2].bError = true;
        Chat.Entries[2].Detail = FString::ChrN(5000, 'd');
        FVibeChat Back;
        const bool bRead = VibeChats::Read(VibeChats::Write(Chat), Back);
        Expect(bRead && Back.Entries.Num() == 5 && Back.Place.Equals(Odd) && Back.When == Chat.When && Back.Title.StartsWith(TEXT("why? Player: ")) && Back.Entries[1].Text.Equals(Chat.Entries[1].Text) &&
                   Back.Entries[2].bError && Back.Entries[2].Detail.Len() == 2000 && Back.Entries[4].bLeftOut && !Back.Entries[3].bLeftOut && Back.Entries[3].Who == EVibeWho::Ai,
               TEXT("a chat is written and read the same"));
        for (const TCHAR *Bad : {TEXT(""), TEXT("{}"), TEXT("{\"when\":\"2026-05-04T03:02:01.000Z\",\"entries\":[]}"), TEXT("{\"when\":\"2026-05-04T03:02:01.000Z\",\"entries\":[{\"who\":9,\"text\":\"a\"}]}"),
                                 TEXT("{\"when\":\"soon\",\"entries\":[{\"who\":0,\"text\":\"a\"}]}"), TEXT("{\"when\":\"2026-05-04T03:02:01.000Z\",\"entries\":{\"who\":")})
            Expect(!VibeChats::Read(Bad, Back), FString(TEXT("no chat: ")) + Bad);
        const FString Digest = VibeChats::Digest(Chat.Entries, 5000);
        Expect(Digest.StartsWith(VibeChats::DigestStart) && Digest.EndsWith(VibeChats::DigestEnd) && Digest.Contains(TEXT("\nYou used: \"look()\" (didn't work)\nYou: \"Because.\"\n")) && !Digest.Contains(TEXT("\nPlayer: \"give")) &&
                   !Digest.Contains(TEXT("SECRETLY")) && !Digest.Contains(TEXT("a note")) && !Digest.Contains(TEXT("ddd")),
               TEXT("the short version has what was said, each on its own line, and nothing else"));
        const FString Shorter = VibeChats::Digest(Chat.Entries, 45);
        Expect(Shorter.Contains(TEXT("Because.")) && !Shorter.Contains(TEXT("why?")) && Shorter.Contains(TEXT("Older parts")), TEXT("with little room the newest stays"));
        Expect(VibeChats::Digest({}, 5000).IsEmpty() && VibeChats::Digest(MakeArrayView(Chat.Entries).Right(1), 5000).IsEmpty(), TEXT("nothing said, nothing to tell"));
        const int32 Had = VibeChats::All().Num();
        TArray<FString> Ids;
        for (int32 Index = 0; Index < VibeChats::Most + 3; ++Index)
        {
            Chat.Id = FString::Printf(TEXT("selftest-%d"), Index);
            Ids.Add(Chat.Id);
            VibeChats::Keep(Chat);
        }
        const auto IsThere = [](const FString &Id) { return FPaths::FileExists(VibeChats::Folder() / Id + TEXT(".json")); };
        Expect(VibeChats::All().Num() == VibeChats::Most && VibeChats::All()[0].Id == Ids.Last() && !IsThere(Ids[0]) && IsThere(Ids.Last()), FString::Printf(TEXT("only the newest chats are kept (%d before)"), Had));
        for (const FString &Id : Ids)
            VibeChats::Forget(Id);
        Expect(VibeChats::All().IsEmpty() && !IsThere(Ids.Last()), TEXT("and a deleted one is gone from the disk"));

        // What the AI thought
        TArray<FString> Minded = {TEXT(R"({"role":"user","content":"thinking"})"), TEXT(R"({"role":"assistant","content":[{"type":"thinking","thinking":"","signature":"x"},{"type":"text","text":"a \"thinking\" b"},{"type":"redacted_thinking","data":"y"},{"type":"tool_use","id":"1","name":"look","input":{"a":[1]}}]})")};
        Claude->Unthink(Minded);
        Expect(Minded[0] == TEXT(R"({"role":"user","content":"thinking"})") && Minded[1] == TEXT(R"({"role":"assistant","content":[{"type":"text","text":"a \"thinking\" b"},{"type":"tool_use","id":"1","name":"look","input":{"a":[1]}}]})"), TEXT("thoughts are taken out: ") + Minded[1]);

        // Where a key may go
        const auto Goes = [&](const TCHAR *Url, const TCHAR *Want) {
            FString Out, Error;
            const bool bGood = VibeKeys::Origin(Url, Out, Error);
            Expect(bGood == bool(*Want) && Out == Want && Error.IsEmpty() == bGood, FString::Printf(TEXT("address %s: \"%s\""), Url, *Out));
        };
        Goes(TEXT("https://API.Example.com/v1"), TEXT("https://api.example.com"));
        Goes(TEXT(" https://api.example.com:443"), TEXT("https://api.example.com"));
        Goes(TEXT("https://api.example.com:8443/v1"), TEXT("https://api.example.com:8443"));
        Goes(TEXT("http://localhost:11434/v1"), TEXT("http://localhost:11434"));
        Goes(TEXT("http://127.0.0.1/v1"), TEXT("http://127.0.0.1"));
        Goes(TEXT("http://[::1]:8080/v1"), TEXT("http://[::1]:8080"));
        for (const TCHAR *Bad : {TEXT(""), TEXT("api.example.com"), TEXT("http://api.example.com"), TEXT("http://localhost.example.com"), TEXT("http://127.0.0.1.example.com"), TEXT("https://"),
                                 TEXT("https:///v1"), TEXT("https://me:pw@example.com"), TEXT("http://localhost@example.com"), TEXT("http://localhost\\@example.com"), TEXT("https://example.com?a"),
                                 TEXT("https://example.com#a"), TEXT("https://exa mple.com"), TEXT("https://example.com:0"), TEXT("https://example.com:99999"), TEXT("https://example.com:"),
                                 TEXT("https://example.com:8x"), TEXT("https://[::1"), TEXT("https://[::1]x80"), TEXT("ftp://example.com"), TEXT("https://ex\u00e4mple.com")})
            Goes(Bad, TEXT(""));
    }

    // --- Talking to the mock ---

    struct FStep
    {
        FString Say; // "" sends nothing
        TFunction<bool()> Ready;
        TFunction<void()> Then;
    };

    TSharedRef<FVibeSelfTest> Test;
    TFunction<void()> Next;
    UVibeAgent *Agent = nullptr;
    FVibeSettings Before;
    FVibeTool *Tool = nullptr;
    FVibeTool Real;
    FString ChatId;
    int32 Runs = 0, RunsBefore = 0, EntriesBefore = 0;
    FVibeDone Held;
    TWeakObjectPtr<AVibeTerminal> Dark; // has no power
    TArray<FStep> Steps;
    double Deadline = 0.;

    explicit FVibeAgentTest(const TSharedRef<FVibeSelfTest> &InTest) : Test(InTest) {}

    void Check(bool bPass, const FString &What) { Test->Check(bPass, What); }
    const FVibeEntry &Last(int32 Back = 0) const
    {
        static const FVibeEntry None;
        const TArray<FVibeEntry> &All = Agent->GetEntries();
        return All.IsValidIndex(All.Num() - 1 - Back) ? All[All.Num() - 1 - Back] : None;
    }
    bool Said(EVibeWho Who, const TCHAR *Words) const { return Last().Who == Who && Last().Text.Contains(Words) && Last().bDone; }

    void Add(const FString &Say, TFunction<bool()> Ready, TFunction<void()> Then) { Steps.Add({Say, MoveTemp(Ready), MoveTemp(Then)}); }
    void UntilIdle(const FString &Say, TFunction<void()> Then)
    {
        Add(Say, [this] { return Agent->GetState() == EVibeState::Idle; }, MoveTemp(Then));
    }
    /** A plain message still works: the mock found nothing wrong with the history. */
    void StillGood(const FString &After)
    {
        UntilIdle(TEXT("hello"), [this, After] { Check(Said(EVibeWho::Ai, TEXT("Bye.")), TEXT("the chat goes on after ") + After + (Last().bError ? TEXT(": ") + Last().Text : FString())); });
    }
    void UntilAsking(const FString &Say, TFunction<void()> Then)
    {
        Add(Say, [this] { return Agent->GetState() == EVibeState::Asking; }, MoveTemp(Then));
    }

    /** ping_map is this for a while: it does as its word says, and changes nothing in the world. */
    void Swap()
    {
        Tool = const_cast<FVibeTool *>(VibeTools::Find(TEXT("ping_map")));
        Real = *Tool;
        Tool->InputSchema = TEXT(R"({"type":"object","additionalProperties":false,"required":["word"],"properties":{"word":{"type":"string","maxLength":40}}})");
        Tool->bChanges = true;
        Tool->bLocal = false;
        Tool->OnlyLooks = [](const FJsonObject &Input) { return Input.GetStringField(TEXT("word")) != TEXT("change"); };
        Tool->Describe = [](const FVibeCaller &, const TSharedRef<FJsonObject> &, FVibeDone Done) { Done(FVibeToolResult::Ok(TEXT("It will change."))); };
        Tool->Run = [Weak = AsWeak()](const FVibeCaller &, const TSharedRef<FJsonObject> &Input, FVibeDone Done) {
            const TSharedPtr<FVibeAgentTest> Self = Weak.Pin();
            if (!Self)
                return Done(FVibeToolResult::Error(TEXT("too late")));
            ++Self->Runs;
            const FString Word = Input->GetStringField(TEXT("word"));
            if (Word == TEXT("hang"))
                Self->Held = MoveTemp(Done);
            else if (Word == TEXT("see"))
            {
                FVibeToolResult Picture = FVibeToolResult::Ok(TEXT("did see"));
                Picture.Jpeg = {1, 2, 3};
                Done(MoveTemp(Picture));
            }
            else
                Done(FVibeToolResult::Ok(TEXT("did ") + Word));
        };
    }

    void Script(bool bOther)
    {
        const FString Look = TEXT("ping_map {\"word\":\"look\"}"), Change = TEXT("ping_map {\"word\":\"change\"}");
        UntilIdle(FString(), [this, bOther] {
            FVibeSettings New;
            New.Provider = bOther ? EVibeProvider::Other : EVibeProvider::Anthropic;
            New.OtherUrl = FString(FVibeSelfTest::MockUrl) + TEXT("/v1");
            New.OtherModel = TEXT("mock");
            New.CapUsd = 1000.;
            New.CapTokens = 1000000000;
            Check(Agent->UseSettings(New), bOther ? TEXT("OpenAI's format is in use") : TEXT("Anthropic is in use"));
            FString Error;
            Check(Agent->UseKey(FString(), Error) && Agent->NeedsKey() == !bOther, TEXT("without a key only an AI on this computer can be used"));
            if (!bOther)
                Check(!Agent->Send(TEXT("hello")), TEXT("nothing is sent without a key"));
            Check(!Agent->UseKey(FString(FVibeSelfTest::FakeKey) + TEXT("\nX-Other: 1"), Error) && !Error.IsEmpty() && !Error.Contains(TEXT("SECRET")), TEXT("a key with a line break is refused"));
            Check(Agent->UseKey(FString(TEXT("  ")) + FVibeSelfTest::FakeKey + TEXT("\n"), Error) && !Agent->NeedsKey(), TEXT("a key is kept, trimmed"));
            Check(VibeKeys::Load(VibeKeys::OriginOf(FVibeSettings::Get())) == FVibeSelfTest::FakeKey && !VibeKeys::Has(TEXT("https://example.com")), TEXT("for its own address only"));
            Agent->Reset();
            Check(!Agent->Send(TEXT(" \n ")), TEXT("a blank message is not sent"));
        });
        UntilIdle(TEXT("hello"), [this, bOther] {
            Check(Last().Who == EVibeWho::Ai && Last().Text.Equals(TEXT("Caf\u00e9 \u2603 snow, \U0001F600 and \"quotes\" \\ done.\nBye.")), TEXT("a reply comes through whole"));
            Check(Agent->GetTokens() > 0 && Agent->GetCost().IsSet() != bOther && Agent->GetCost().Get(1.) > 0., TEXT("and is counted"));
        });

        // Tools
        UntilIdle(TEXT("call ") + Look, [this] {
            Check(Said(EVibeWho::Ai, TEXT("Tools said: ok did look")) && Last(1).Who == EVibeWho::Tool && Last(1).bDone && !Last(1).bError && Last(1).Text == TEXT("ping_map(word: look)") &&
                      Last(1).Detail == TEXT("did look"),
                  TEXT("a tool's round trip"));
        });
        UntilAsking(TEXT("call ") + Change, [this] {
            const FVibeApproval *Asked = Agent->GetApproval();
            Check(Asked && Asked->Tool == TEXT("ping_map") && Asked->Text == TEXT("It will change."), TEXT("a change asks first"));
            Check(!Agent->Send(TEXT("hello")) && !Agent->UseSettings(FVibeSettings::Get()) && !Agent->OpenChat(Agent->GetChatId()) && !Agent->DeleteChat(Agent->GetChatId()), TEXT("nothing else can be done meanwhile"));
            RunsBefore = Runs;
            Agent->Answer(EVibeAnswer::No);
        });
        UntilIdle(FString(), [this] { Check(Runs == RunsBefore && Last(1).bError && Said(EVibeWho::Ai, TEXT("The player said no")), TEXT("no means no, and the AI hears it")); });
        UntilAsking(TEXT("call ") + Change, [this] { Agent->Answer(EVibeAnswer::Yes); });
        UntilIdle(FString(), [this] { Check(Runs == RunsBefore + 1 && Said(EVibeWho::Ai, TEXT("ok did change")), TEXT("yes runs it once")); });
        UntilAsking(TEXT("call ") + Change, [this] { Agent->Answer(EVibeAnswer::Always); });
        UntilIdle(FString(), [] {});
        UntilIdle(TEXT("twice ") + Change, [this] {
            Check(Runs == RunsBefore + 4 && !Agent->IsYolo() && Said(EVibeWho::Ai, TEXT("ok did change; ok did change")), TEXT("always doesn't ask again, and two calls get two results"));
            Agent->SetYolo(false);
        });
        UntilAsking(TEXT("twice ") + Change, [this] { Agent->Answer(EVibeAnswer::Yolo); });
        UntilIdle(FString(), [this] {
            Check(Runs == RunsBefore + 6 && Agent->IsYolo(), TEXT("YOLO mode doesn't ask"));
            Agent->SetYolo(false);
            RunsBefore = Runs;
        });
        for (const TCHAR *Bad : {TEXT("ping_map {\"word\":\"lo"), TEXT("ping_map {\"word\":5}"), TEXT("ping_map {\"word\":\"look\"} and more"), TEXT("ping_map []"), TEXT("ping_map"), TEXT("format_c {}")})
            UntilIdle(FString(TEXT("call ")) + Bad, [this, Bad] {
                Check(Runs == RunsBefore && Last(1).Who == EVibeWho::Tool && Last(1).bError && Said(EVibeWho::Ai, TEXT("Tools said: error")), FString(TEXT("not run, and the AI hears why: ")) + Bad);
            });
        UntilIdle(TEXT("cut"), [this] { Check(Runs == RunsBefore && Last().Who == EVibeWho::Notice && Last().bError, TEXT("a tool's input that is cut short is not run")); });
        StillGood(TEXT("a cut"));
        UntilIdle(TEXT("forever ") + Look, [this] {
            Check(Runs == RunsBefore + 25 && Last().Who == EVibeWho::Notice, FString::Printf(TEXT("%d rounds for one message (want 25)"), Runs - RunsBefore));
        });
        StillGood(TEXT("too many rounds"));

        // Stop
        Add(TEXT("slow"), [this] { return Agent->GetState() == EVibeState::Talking && Last().Text.Len() > 10; }, [this] {
            Check(!Last().bDone, TEXT("words stream in"));
            Agent->Stop();
            Check(Agent->GetState() == EVibeState::Idle && Last(1).Who == EVibeWho::Ai && Last(1).bDone && Last(1).Text.StartsWith(TEXT("word")), TEXT("stop ends it, and what was said stays"));
        });
        StillGood(TEXT("a stop"));
        Add(TEXT("twice ping_map {\"word\":\"hang\"}"), [this] { return bool(Held); }, [this] {
            Agent->Stop();
            EntriesBefore = Agent->GetEntries().Num();
            const FVibeDone Late = MoveTemp(Held);
            Held = nullptr;
            Late(FVibeToolResult::Ok(TEXT("late")));
        });
        UntilIdle(FString(), [this] { Check(Agent->GetEntries().Num() == EntriesBefore, TEXT("stop while a tool runs; its late answer changes nothing")); });
        StillGood(TEXT("a stopped tool"));
        UntilAsking(TEXT("call ") + Change, [this] {
            RunsBefore = Runs;
            Agent->Stop();
            Agent->Answer(EVibeAnswer::Yes);
            Check(!Agent->GetApproval() && Runs == RunsBefore, TEXT("stop while it asks"));
        });
        StillGood(TEXT("a stopped question"));
        Add(TEXT("refuse late"), [this] { return Last().Who == EVibeWho::Ai; }, [this] { Deadline = FPlatformTime::Seconds() + .5; });
        Add(FString(), [this] { return FPlatformTime::Seconds() > Deadline; }, [this] {
            const bool bBusy = Agent->GetState() != EVibeState::Idle;
            Agent->Stop();
            Check(bBusy && Said(EVibeWho::Notice, TEXT("declined")) && Last(1).Who == EVibeWho::You, TEXT("stop just after it declined: that message goes too"));
        });
        StillGood(TEXT("a stopped refusal"));
        UntilIdle(FString(), [this] {
            Dark = Test->Build<AVibeTerminal>(AVibeTerminal::StaticClass(), FVibeSelfTest::Base + FVector(-9000., 0., 0.));
            Check(Dark.IsValid() && Agent->Send(TEXT("slow"), Dark.Get()), TEXT("asked at a terminal"));
        });
        UntilIdle(FString(), [this] {
            Check(Said(EVibeWho::Notice, TEXT("lost its power")) && Last().bError, TEXT("without power the turn ends: ") + Last().Text);
            if (Dark.IsValid())
                Dark->Destroy();
        });
        StillGood(TEXT("a power cut"));

        // When it goes wrong
        const auto Fails = [this](const TCHAR *Say, const TCHAR *Words) {
            UntilIdle(Say, [this, Say, Words] { Check(Said(EVibeWho::Notice, Words) && Last().bError, FString::Printf(TEXT("%s: %s"), Say, *Last().Text)); });
            StillGood(Say);
        };
        UntilIdle(TEXT("busy 1 1"), [this] { Check(Said(EVibeWho::Ai, TEXT("Bye.")), TEXT("429 once, then it works")); });
        Fails(TEXT("busy 9 1"), TEXT("limit"));
        UntilIdle(FString(), [this] { Deadline = FPlatformTime::Seconds(); }); // from here, see below
        UntilIdle(TEXT("busy 9 3600"), [this] { Check(Last().bError && FPlatformTime::Seconds() - Deadline < 10., TEXT("it doesn't wait an hour")); });
        Fails(TEXT("spent"), TEXT("spending limit"));
        Fails(TEXT("denied"), TEXT("did not accept the key"));
        Fails(TEXT("wrong"), TEXT("(key)"));
        Fails(TEXT("wrong 256"), TEXT("(key)")); // where the message is cut
        Fails(TEXT("scope"), TEXT("scope set to one workspace"));
        UntilIdle(FString(), [this] { RunsBefore = Runs; });
        Fails(TEXT("flood"), TEXT("kept on sending"));
        UntilIdle(FString(), [this] { Check(Runs == RunsBefore, TEXT("the tool of a reply that was cut off is not run")); });
        Fails(TEXT("drop"), TEXT("dropped"));
        Fails(TEXT("fail"), TEXT("overloaded"));
        Fails(TEXT("refuse"), TEXT("declined"));
        for (const TCHAR *Code : {TEXT("redirect 307"), TEXT("redirect 302")})
            Fails(Code, TEXT("another server"));
        UntilIdle(TEXT("seen"), [this] { Check(Said(EVibeWho::Ai, TEXT(", 0 with a key")) && !Last().Text.StartsWith(TEXT("0 ")), TEXT("a redirect doesn't carry the key: ") + Last().Text); });
        if (!bOther)
        {
            UntilIdle(TEXT("fall"), [this] { Check(Said(EVibeWho::Ai, TEXT("First half, second half.")), TEXT("another model takes over halfway")); });
            StillGood(TEXT("a fallback"));
        }

        else
        {
            UntilIdle(FString(), [this] { Tool->bLocal = true; }); // as look is: a server's tools give no pictures
            UntilIdle(TEXT("blind ping_map {\"word\":\"see\"}"), [this] {
                Tool->bLocal = false;
                Check(Said(EVibeWho::Ai, TEXT("Bye.")) && Last(1).Who == EVibeWho::Notice && Last(1).Text.Contains(TEXT("take pictures")), TEXT("an AI that refuses pictures goes on without them: ") + Last().Text);
            });
            StillGood(TEXT("a picture that was refused"));
        }

        // The cap
        UntilIdle(FString(), [this] {
            FVibeSettings New = FVibeSettings::Get();
            New.CapUsd = Agent->GetCost().Get(0.) + 2.;
            New.CapTokens = Agent->GetTokens() + 500000;
            Check(Agent->UseSettings(New) && !Agent->IsCapped(), TEXT("under the cap"));
        });
        UntilIdle(TEXT("big"), [this] {
            const int32 Entries = Agent->GetEntries().Num();
            Check(Agent->IsCapped() && !Agent->Send(TEXT("hello")) && Agent->GetState() == EVibeState::Idle && Agent->GetEntries().Num() == Entries + 1 && Said(EVibeWho::Notice, TEXT("cap")),
                  TEXT("at the cap nothing is sent, and it says so"));
            Agent->RaiseCap();
            Check(!Agent->IsCapped(), TEXT("the cap is raised"));
        });
        UntilIdle(TEXT("hello"), [this] { Check(Said(EVibeWho::Ai, TEXT("Bye.")), TEXT("and it goes on")); });
        UntilIdle(FString(), [this] {
            Agent->Reset();
            Check(Agent->GetEntries().IsEmpty() && Agent->GetTokens() > 0, TEXT("a new chat is empty, and what was spent stays"));
        });
        StillGood(TEXT("a new chat"));

        // A long chat is sent shorter
        UntilIdle(FString(), [this] { Agent->Reset(); });
        UntilIdle(TEXT("hello marker ") + FString::ChrN(6000, 'x'), [] {});
        UntilIdle(TEXT("refuse"), [] {});
        UntilIdle(TEXT("call ") + Look, [] {});
        UntilIdle(TEXT("hello"), [] {});
        UntilIdle(TEXT("count marker"), [this] { Check(Said(EVibeWho::Ai, TEXT("9 messages, whole")), TEXT("a short one is sent as it is: ") + Last().Text); });
        UntilIdle(FString(), [] { VibeAgentParts::LongHistory = VibeAgentParts::LongHistoryOther = 1200; });
        UntilIdle(TEXT("count marker"), [this] {
            Check(Said(EVibeWho::Ai, TEXT("5 messages, shortened, has it")), TEXT("a long one with only the newest turns whole: ") + Last().Text);
            VibeAgentParts::LongHistory = VibeAgentParts::LongHistoryOther = 30000;
        });
        UntilIdle(TEXT("count marker"), [this] { Check(Said(EVibeWho::Ai, TEXT("7 messages, shortened, has it")), TEXT("then it grows again, unchanged: ") + Last().Text); });
        UntilIdle(FString(), [] { VibeAgentParts::LongHistory = VibeAgentParts::LongHistoryOther = 1; });
        UntilIdle(TEXT("count marker"), [this] {
            Check(Said(EVibeWho::Ai, TEXT("1 messages, shortened, has it")), TEXT("or with none of them: ") + Last().Text);
            VibeAgentParts::LongHistory = VibeAgentParts::LongHistoryOther = 30000;
        });
        StillGood(TEXT("a cut"));

        // The chats of before
        UntilIdle(FString(), [this] {
            ChatId = Agent->GetChatId();
            EntriesBefore = Agent->GetEntries().Num();
            const TArray<FVibeChat> &All = Agent->GetChats();
            FString File;
            Check(All.Num() && !ChatId.IsEmpty() && All[0].Id == ChatId && All[0].Title.StartsWith(TEXT("hello marker xxx")) && All[0].Entries.Num() == EntriesBefore, TEXT("the chat is kept"));
            Check(FFileHelper::LoadFileToString(File, *(VibeChats::Folder() / ChatId + TEXT(".json"))) && File.Contains(TEXT("hello marker")) && !File.Contains(TEXT("SECRET")), TEXT("on disk, without the key"));
            Agent->Reset();
            Check(Agent->GetChatId().IsEmpty() && Agent->GetEntries().IsEmpty() && !Agent->OpenChat(TEXT("../settings")) && !Agent->OpenChat(FString()), TEXT("a new chat has no name yet, and only one of the list opens"));
            Check(Agent->OpenChat(ChatId) && Agent->GetChatId() == ChatId && Agent->GetEntries().Num() == EntriesBefore, TEXT("an old one opens"));
        });
        UntilIdle(TEXT("count marker"), [this] {
            Check(Said(EVibeWho::Ai, TEXT("1 messages, shortened, has it")) && Agent->GetEntries().Num() == EntriesBefore + 2, TEXT("and the AI knows what was said in it: ") + Last().Text);
        });
        StillGood(TEXT("an old chat"));
        UntilIdle(FString(), [this] {
            const int32 Had = Agent->GetChats().Num();
            Check(Agent->DeleteChat(ChatId) && Agent->GetEntries().IsEmpty() && Agent->GetChats().Num() == Had - 1 && !FPaths::FileExists(VibeChats::Folder() / ChatId + TEXT(".json")) && !Agent->OpenChat(ChatId), TEXT("deleted, it is gone"));
        });
        StillGood(TEXT("a deleted chat"));
    }

    void Run(int32 Index)
    {
        if (!Steps.IsValidIndex(Index))
            return Done();
        const FString &Say = Steps[Index].Say;
        if (!Say.IsEmpty() && !Agent->Send(Say))
            Check(false, TEXT("could not send: ") + Say);
        Wait(Index, FPlatformTime::Seconds() + 30.);
    }

    void Wait(int32 Index, double Until)
    {
        Test->Later(.05f, [Self = AsShared(), Index, Until] {
            const bool bReady = Self->Steps[Index].Ready();
            const double Left = Until - FPlatformTime::Seconds();
            if (!bReady && Left > (Self->Agent->GetState() == EVibeState::Idle ? 27. : 0.)) // once it is idle nothing more will come
                return Self->Wait(Index, Until);
            if (bReady)
                Self->Steps[Index].Then();
            else
            {
                Self->Check(false, FString::Printf(TEXT("step %d (%s) came to an end"), Index, *Self->Steps[Index].Say));
                Self->Agent->Stop();
            }
            for (const FVibeEntry &Entry : Self->Agent->GetEntries())
                if (Entry.Text.Contains(TEXT("SECRET")) || Entry.Detail.Contains(TEXT("SECRET")) || Entry.Text.Contains(TEXT("mock:")))
                {
                    Self->Check(false, FString::Printf(TEXT("step %d (%s): a key, or the mock found fault: %s"), Index, *Self->Steps[Index].Say, *Entry.Text.Replace(FVibeSelfTest::FakeKey, TEXT("(key)"))));
                    Self->Agent->Reset();
                    break;
                }
            Self->Run(Index + 1);
        });
    }

    void Done()
    {
        FString Error;
        for (const EVibeProvider Each : {EVibeProvider::Anthropic, EVibeProvider::Other})
        {
            FVibeSettings Mine = FVibeSettings::Get();
            Mine.Provider = Each;
            VibeKeys::Save(VibeKeys::OriginOf(Mine), FString(), Error);
        }
        FString File;
        Check(!FFileHelper::LoadFileToString(File, *VibeKeys::File()) || !File.Contains(TEXT("SECRET")), TEXT("a key that is forgotten is gone from its file"));
        Agent->Reset();
        VibeWire::Anthropic = TEXT("https://api.anthropic.com");
        Agent->UseSettings(Before);
        Agent->Reset();
        for (const FVibeChat &Each : TArray<FVibeChat>(Agent->GetChats()))
            Agent->DeleteChat(Each.Id);
        Check(Agent->GetChats().IsEmpty(), TEXT("no chat of the test is left"));
        *Tool = Real;
        Next();
    }

    void Start()
    {
        Pure([this](bool bPass, const FString &What) { Check(bPass, What); });
        Agent = UVibeAgent::Get(Test->World);
        Check(Agent != nullptr, TEXT("there is an agent"));
        if (!Agent)
            return Next();
        Before = FVibeSettings::Get();
        VibeWire::Anthropic = FVibeSelfTest::MockUrl;
        Swap();
        Script(false);
        Script(true);
        const FString Mock = FVibeSelfTest::MockUrl;
        VibeFree::List(Mock + TEXT("/v1"), [Self = AsShared(), Mock](TArray<FString> Models, FString Error) {
            Self->Check(Models == TArray<FString>{TEXT("mock")} && Error.IsEmpty(), TEXT("finds the models of a server"));
            VibeFree::Widen(Mock, TEXT("mock"), [Self, Mock](FString Made, FString Error) {
                Self->Check(Made == TEXT("mock-vibe") && Error.IsEmpty(), TEXT("makes one with more room: ") + Error);
                VibeFree::Widen(Mock, TEXT("none"), [Self, Mock](FString Made, FString Error) {
                    Self->Check(Made.IsEmpty() && Error.Contains(TEXT("no such model")), TEXT("and says why it can't: ") + Error);
                    VibeFree::List(TEXT("http://127.0.0.1:9/v1"), [Self](TArray<FString> Models, FString Error) {
                        Self->Check(Models.IsEmpty() && !Error.IsEmpty(), TEXT("no server there"));
                        Self->Run(0);
                    });
                });
            });
        });
    }
};

void SelfTestAgent(const TSharedRef<FVibeSelfTest> &Test, TFunction<void()> Next)
{
    const TSharedRef<FVibeAgentTest> Mine = MakeShared<FVibeAgentTest>(Test);
    Mine->Next = MoveTemp(Next);
    Mine->Start();
}
