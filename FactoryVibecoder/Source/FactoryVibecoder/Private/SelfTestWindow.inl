// The window's checks. A dedicated server has no Slate, so these are of the text work under it; the rest is for a look in the game.
#include "VibeScreen.h"
#include "VibeStyle.h"

void SelfTestWindow(const TSharedRef<FVibeSelfTest> &Test, TFunction<void()> Next)
{
    // Markdown
    const auto Shown = [](const FString &Source) {
        FString Out;
        for (const VibeText::FLine &Line : VibeText::Parse(Source))
        {
            int32 End = 0;
            for (const VibeText::FSpan &Span : Line.Spans)
            {
                if (Span.Begin != End || Span.End < Span.Begin)
                    return FString(TEXT("spans don't join up"));
                End = Span.End;
                Out += FString::Printf(TEXT("%c<%s>"), TEXT("pbhc")[int32(Span.Look)], *Line.Text.Mid(Span.Begin, Span.End - Span.Begin));
            }
            if (End != Line.Text.Len())
                return FString(TEXT("spans don't reach the end"));
            Out += TEXT("/");
        }
        return Out;
    };
    const TPair<const TCHAR *, const TCHAR *> Cases[] = {
        {TEXT(""), TEXT("p<>/")},
        {TEXT("a **b** `c` d"), TEXT("p<a >b<b>p< >c<c>p< d>/")},
        {TEXT("a **b"), TEXT("p<a **b>/")},
        {TEXT("2 ** 3 ** 4"), TEXT("p<2 ** 3 ** 4>/")},
        {TEXT("``****"), TEXT("p<``****>/")},
        {TEXT("# Big\n\n- one\n  * two"), TEXT("h<Big>/p<>/p<\u2022 one>/p<  \u2022 two>/")},
        {TEXT("#no\n```cpp\n**x**\n```\nend"), TEXT("p<#no>/c<  **x**>/p<end>/")},
        {TEXT("```\nopen"), TEXT("c<  open>/")},
    };
    for (const auto &[Source, Want] : Cases)
        Test->Check(Shown(Source).Equals(Want), FString::Printf(TEXT("markdown: %s"), *Shown(Source)));
    // As it streams in, cut anywhere
    const FString Whole = TEXT("# T\n**bold** and `code`\n```\nx\n```\n- \U0001F600 **b");
    bool bSound = true;
    for (int32 Length = 0; Length <= Whole.Len(); ++Length)
        bSound &= !Shown(Whole.Left(Length)).StartsWith(TEXT("spans"));
    Test->Check(bSound, TEXT("markdown cut anywhere"));

    // The CRT's wrapping
    const auto Wrapped = [](const TCHAR *Source, int32 Width, int32 Indent) { return FString::Join(VibeText::Wrap(Source, Width, Indent), TEXT("|")); };
    Test->Check(Wrapped(TEXT("one two three"), 8, 0).Equals(TEXT("one two|three")), TEXT("wraps between words"));
    Test->Check(Wrapped(TEXT("> one two three"), 9, 2).Equals(TEXT("> one two|  three")), TEXT("wraps with an indent"));
    Test->Check(Wrapped(TEXT("abcdefghij"), 4, 0).Equals(TEXT("abcd|efgh|ij")), TEXT("cuts a long word"));
    Test->Check(Wrapped(TEXT("\U0001F600\U0001F600\U0001F600"), 5, 0).Equals(TEXT("\U0001F600\U0001F600|\U0001F600")), TEXT("counts wide characters, and keeps them whole"));
    TArray<FVibeEntry> Entries;
    for (int32 Index = 0; Index < 30; ++Index)
    {
        FVibeEntry &Entry = Entries.AddDefaulted_GetRef();
        Entry.Who = EVibeWho(Index % 4);
        Entry.Text = FString::Printf(TEXT("entry %d **with** a good many words in it, more than fit on one line of the screen"), Index);
    }
    bool bFits = true;
    for (const EVibeState State : {EVibeState::Idle, EVibeState::Waiting, EVibeState::Talking, EVibeState::Working, EVibeState::Asking})
        for (int32 Half = 0; Half < 400; ++Half)
        {
            const TArray<VibeCrt::FRow> Rows = VibeCrt::Chat(Entries, State, Half * .5);
            bFits &= Rows.Num() == VibeCrt::Rows && !Rows.ContainsByPredicate([](const VibeCrt::FRow &Row) { return Row.Text.Len() > VibeCrt::Width; });
        }
    for (int32 Half = 0; Half < 400; ++Half)
        for (const bool bNeedsKey : {false, true})
        {
            const TArray<VibeCrt::FRow> Rows = VibeCrt::Idle(TEXT("Thumb Mo"), bNeedsKey, Half * .5);
            bFits &= Rows.Num() <= VibeCrt::Rows && !Rows.ContainsByPredicate([](const VibeCrt::FRow &Row) { return Row.Text.Len() > VibeCrt::Width; });
        }
    Test->Check(bFits, TEXT("the CRT's text fits on it"));

    TSet<FString> Jokes;
    for (int32 At = 0; At < 4 * int32(UE_ARRAY_COUNT(VibeText::Jokes)); At += 4)
        Jokes.Add(VibeText::Joke(At));
    Test->Check(Jokes.Num() >= 25 && Jokes.Num() == int32(UE_ARRAY_COUNT(VibeText::Jokes)), FString::Printf(TEXT("%d jokes, and each has its turn"), Jokes.Num()));

    Test->Check(VibeText::Ago(FTimespan::FromMinutes(-5.)).ToString() == TEXT("just now") && VibeText::Ago(FTimespan::FromMinutes(90.)).ToString() == TEXT("90 minutes ago") &&
                    VibeText::Ago(FTimespan::FromHours(47.)).ToString() == TEXT("47 hours ago") && VibeText::Ago(FTimespan::FromHours(49.)).ToString() == TEXT("2 days ago"),
                TEXT("says how long ago a chat was"));

    // The limit as typed
    double Amount = 0.;
    Test->Check(VibeText::Number(TEXT(" 1,50 "), false, .01, 1000., Amount) && Amount == 1.5 && VibeText::Number(TEXT("500,000"), true, 1000., 1e9, Amount) && Amount == 500000., TEXT("reads a limit"));
    bool bRefuses = true;
    for (const TCHAR *Bad : {TEXT(""), TEXT("."), TEXT("-1"), TEXT("0"), TEXT("abc"), TEXT("1e3"), TEXT("nan"), TEXT("1001"), TEXT("1.2.3")})
        bRefuses &= !VibeText::Number(Bad, false, .01, 1000., Amount);
    Test->Check(bRefuses && !VibeText::Number(TEXT("1500.5"), true, 1000., 1e9, Amount), TEXT("refuses an odd limit"));

    // Nothing of the CRT on a server
    if (auto *Terminal = Test->Build<AVibeTerminal>(AVibeTerminal::StaticClass(), FVibeSelfTest::Base + FVector(-6000., 0., 0.)))
    {
        Test->Check(!UVibeScreen::Make(Terminal, FVector::ZeroVector, FRotator::ZeroRotator, FVector2D(64., 48.)) && !Terminal->FindComponentByClass<UVibeScreen>(), TEXT("a server makes no CRT"));
        Terminal->Destroy();
    }
    Next();
}
