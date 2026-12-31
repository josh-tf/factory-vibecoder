#pragma once
// What the window and the CRT share: colours, font and buttons (VibeUi, client only), plain text work (VibeText) and what the CRT says
// (VibeCrt). The last two make no widgets, so the checks can run them on a server. Inline and in namespaces, as everything is one unity file.
#include "Algo/Reverse.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "CoreMinimal.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "VibeAgent.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace VibeText
{
enum class ELook : uint8
{
    Plain,
    Bold,
    Head,
    Code
};
struct FSpan
{
    int32 Begin = 0, End = 0;
    ELook Look = ELook::Plain;
};
/** Spans cover Text from end to end; an empty line has one, empty. */
struct FLine
{
    FString Text;
    TArray<FSpan> Spans;
};

/** One line's **bold** and `code`; a mark without its other half stays as it is. */
inline void Inline(const FString &From, ELook Base, FLine &Out)
{
    const auto Add = [&Out](const FString &Piece, ELook Look) {
        if (Piece.IsEmpty())
            return;
        const int32 Begin = Out.Text.Len();
        Out.Text += Piece;
        Out.Spans.Add({Begin, Out.Text.Len(), Look});
    };
    int32 Done = 0;
    for (int32 At = 0; At < From.Len();)
    {
        const bool bCode = From[At] == '`', bBold = From[At] == '*' && At + 1 < From.Len() && From[At + 1] == '*';
        const int32 Size = bCode ? 1 : 2, Close = bCode || bBold ? From.Find(bCode ? TEXT("`") : TEXT("**"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Size) : INDEX_NONE;
        if (Close <= At + Size || (bBold && FChar::IsWhitespace(From[At + Size])))
        {
            ++At;
            continue;
        }
        Add(From.Mid(Done, At - Done), Base);
        Add(From.Mid(At + Size, Close - At - Size), bCode ? ELook::Code : ELook::Bold);
        At = Done = Close + Size;
    }
    Add(From.Mid(Done), Base);
}

/** The little Markdown we show: headings, lists, bold, code. Never empty. */
inline TArray<FLine> Parse(const FString &Source)
{
    TArray<FString> Lines;
    Source.Replace(TEXT("\t"), TEXT("    ")).ParseIntoArrayLines(Lines, false);
    TArray<FLine> Out;
    bool bFenced = false;
    for (const FString &Line : Lines)
    {
        const FString Rest = Line.TrimStart();
        if (Rest.StartsWith(TEXT("```")))
        {
            bFenced = !bFenced;
            continue;
        }
        FLine &New = Out.AddDefaulted_GetRef();
        int32 Hashes = 0;
        while (Hashes < Rest.Len() && Rest[Hashes] == '#')
            ++Hashes;
        if (bFenced)
        {
            New.Text = TEXT("  ") + Line;
            New.Spans.Add({0, New.Text.Len(), ELook::Code});
        }
        else if (Hashes > 0 && Hashes <= 6 && Hashes < Rest.Len() && Rest[Hashes] == ' ')
            Inline(Rest.Mid(Hashes + 1), ELook::Head, New);
        else if (Rest.StartsWith(TEXT("- ")) || Rest.StartsWith(TEXT("* ")) || Rest.StartsWith(TEXT("+ ")))
            Inline(Line.Left(Line.Len() - Rest.Len()) + TEXT("\u2022 ") + Rest.Mid(2), ELook::Plain, New);
        else
            Inline(Line, ELook::Plain, New);
        if (New.Spans.IsEmpty())
            New.Spans.AddDefaulted();
    }
    if (Out.IsEmpty())
        Out.AddDefaulted_GetRef().Spans.AddDefaulted();
    return Out;
}

/** How many columns of a monospaced screen the character at At takes, and how many TCHARs it is. About right: other scripts come from another font. */
inline int32 Columns(const FString &Of, int32 At, int32 &OutUnits)
{
    const uint32 Char = uint32(Of[At]);
    const bool bPair = StringConv::IsHighSurrogate(Of[At]) && At + 1 < Of.Len() && StringConv::IsLowSurrogate(Of[At + 1]);
    OutUnits = bPair ? 2 : 1;
    return bPair || (Char >= 0x1100 && Char < 0x1160) || (Char >= 0x2E80 && Char < 0xD800) || (Char >= 0xF900 && Char < 0xFB00) || (Char >= 0xFF00 && Char < 0xFF61) ? 2 : 1;
}

/** Between words where it can; every line but an entry's first is indented. By hand, because Slate needs a second frame to wrap and the CRT draws
 *  only one. Width has to be more than Indent + 1. */
inline TArray<FString> Wrap(const FString &Source, int32 Width, int32 Indent)
{
    TArray<FString> Lines, Out;
    Source.ParseIntoArrayLines(Lines, false);
    const FString Pad = FString::ChrN(Indent, ' ');
    for (const FString &From : Lines)
    {
        FString Line = Out.IsEmpty() ? FString() : Pad;
        int32 Used = Line.Len(), Space = INDEX_NONE, Units = 1;
        bool bWord = false; // a space before the first word is no place to break
        for (int32 At = 0; At < From.Len();)
        {
            const int32 Wide = Columns(From, At, Units);
            const bool bSpace = From[At] == ' ';
            if (Used + Wide > Width)
            {
                const FString Rest = bSpace || Space == INDEX_NONE ? FString() : Line.Mid(Space + 1);
                Out.Add(bSpace || Space == INDEX_NONE ? Line : Line.Left(Space));
                Line = Pad + Rest;
                Used = Indent;
                for (int32 Next = 0, Size = 1; Next < Rest.Len(); Next += Size)
                    Used += Columns(Rest, Next, Size);
                Space = INDEX_NONE;
                bWord = !Rest.IsEmpty();
                if (bSpace)
                    ++At;
                continue;
            }
            if (bSpace && bWord)
                Space = Line.Len();
            bWord |= !bSpace;
            Line.AppendChars(&From[At], Units);
            Used += Wide;
            At += Units;
        }
        Out.Add(Line);
    }
    return Out;
}

/** How long ago, roughly. */
inline FText Ago(const FTimespan &Since)
{
    const int32 Minutes = FMath::Max(0, int32(Since.GetTotalMinutes()));
    if (Minutes < 2)
        return NSLOCTEXT("FactoryVibecoder", "AgoNow", "just now");
    if (Minutes < 120)
        return FText::Format(NSLOCTEXT("FactoryVibecoder", "AgoMinutes", "{0} minutes ago"), Minutes);
    if (Minutes < 48 * 60)
        return FText::Format(NSLOCTEXT("FactoryVibecoder", "AgoHours", "{0} hours ago"), Minutes / 60);
    return FText::Format(NSLOCTEXT("FactoryVibecoder", "AgoDays", "{0} days ago"), Minutes / (24 * 60));
}

/** A typed amount. Whole: "500,000" or "500 000"; else "1.50" or "1,50". False when it can't be read or is out of range. */
inline bool Number(const FString &Typed, bool bWhole, double Least, double Most, double &Out)
{
    const FString Kept = bWhole ? Typed.Replace(TEXT(","), TEXT("")).Replace(TEXT(" "), TEXT("")).TrimStartAndEnd() : Typed.Replace(TEXT(","), TEXT(".")).TrimStartAndEnd();
    if (Kept.IsEmpty() || Kept.Len() > 15 || !Kept.IsNumeric() || (bWhole && Kept.Contains(TEXT("."))))
        return false;
    Out = FCString::Atod(*Kept);
    return Out >= Least && Out <= Most;
}

/** While waiting. The jokes are on the AI and on whoever is holding the coffee. */
inline const TCHAR *const Jokes[] = {
    TEXT("Vibing"),
    TEXT("Reticulating conveyors"),
    TEXT("Asking the rubber duck"),
    TEXT("Pretending to read the docs"),
    TEXT("Hallucinating responsibly"),
    TEXT("Counting screws. Losing count"),
    TEXT("Blaming the previous prompt"),
    TEXT("Straightening your spaghetti"),
    TEXT("Admiring your spaghetti"),
    TEXT("Turning coffee into tokens"),
    TEXT("Turning tokens into heat"),
    TEXT("Consulting the vibes"),
    TEXT("Deleting the tests that failed"),
    TEXT("Writing TODO: write TODO"),
    TEXT("Adding one more abstraction"),
    TEXT("Removing that abstraction"),
    TEXT("Confidently guessing"),
    TEXT("Preparing to be absolutely right"),
    TEXT("Preparing an apology, just in case"),
    TEXT("Thinking outside the bounding box"),
    TEXT("Petting a Lizard Doggo"),
    TEXT("Computing 2 + 2 with 400 billion parameters"),
    TEXT("Looking for the any key"),
    TEXT("Renaming final_v2 to final_v3"),
    TEXT("Shipping it"),
    TEXT("Unshipping it"),
    TEXT("Calling it a feature"),
    TEXT("Aligning belts, and myself"),
    TEXT("Load balancing my thoughts"),
    TEXT("Checking whether it is plugged in"),
    TEXT("Refactoring the coffee mug"),
    TEXT("Generating efficiency. For FICSIT"),
    TEXT("Filling the context window with screws"),
    TEXT("Trying it in production"),
    TEXT("Overclocking the vibes"),
    TEXT("Estimating: two weeks"),
    TEXT("Asking ADA. She left me on read"),
    TEXT("Updating my CV"),
};
/** Changes every 4 s, in an order that looks random. Now is FPlatformTime::Seconds(), so the window and the CRT say the same. */
inline const TCHAR *Joke(double Now) { return Jokes[(int64(Now / 4.) * 7) % UE_ARRAY_COUNT(Jokes)]; }
inline TCHAR Spinner(double Now) { return TEXT("|/-\\")[int64(Now * 8.) % 4]; }
} // namespace VibeText

namespace VibeUi
{
inline FLinearColor Hex(const TCHAR *Value) { return FLinearColor(FColor::FromHex(Value)); }
inline const FLinearColor Glass = Hex(TEXT("07110B")), Well = Hex(TEXT("0E1D13")), Edge = Hex(TEXT("1E4A2E"));
inline const FLinearColor Green = Hex(TEXT("A6EDB8")), Bright = Hex(TEXT("E4FFEA")), Muted = Hex(TEXT("6DB386"));
inline const FLinearColor Amber = Hex(TEXT("FFC46B")), Red = Hex(TEXT("FF8A73")), Blue = Hex(TEXT("8FD8F0"));
/** The case, and what is written on it. */
inline const FLinearColor Beige = Hex(TEXT("D9CFB8")), BeigeDark = Hex(TEXT("BDB197")), Ink = Hex(TEXT("2B2A26")), InkMuted = Hex(TEXT("5E5747")), Orange = Hex(TEXT("E8752A"));
inline const FLinearColor ButtonDark = Hex(TEXT("1C3A27")), ButtonGreen = Hex(TEXT("2F7A48")), ButtonRed = Hex(TEXT("9C3826"));
/** The phone's case. */
inline const FLinearColor Rubber = Hex(TEXT("242527")), Black = Hex(TEXT("070809"));

/** The engine's own monospaced font, which the game ships. It has no bold: bold is a brighter colour. */
inline FSlateFontInfo Mono(float Size) { return FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), Size); }

inline const FTextBlockStyle &Look(VibeText::ELook Which)
{
    static const auto Make = [](const FLinearColor &Color) {
        return FTextBlockStyle().SetFont(Mono(14)).SetColorAndOpacity(Color).SetSelectedBackgroundColor(Hex(TEXT("2F7A48"))).SetHighlightColor(Hex(TEXT("2F7A48")));
    };
    static const FTextBlockStyle Plain = Make(Green), Strong = Make(Bright), Code = Make(Blue);
    return Which == VibeText::ELook::Plain ? Plain : Which == VibeText::ELook::Code ? Code : Strong;
}
inline TSharedRef<SWidget> Panel(const TSharedRef<SWidget> &Body, const TAttribute<FSlateColor> &Color, const FMargin &Padding = FMargin(0))
{
    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"))).BorderBackgroundColor(Color).Padding(Padding)[Body];
}
/** Panel with round corners, for the phone. */
template <int32 Radius> TSharedRef<SWidget> Rounded(const TSharedRef<SWidget> &Body, const FLinearColor &Color, const FMargin &Padding = FMargin(0))
{
    static const FSlateRoundedBoxBrush Brush(FLinearColor::White, float(Radius));
    return SNew(SBorder).BorderImage(&Brush).BorderBackgroundColor(Color).Padding(Padding)[Body];
}
inline TSharedRef<STextBlock> Words(const TAttribute<FText> &Value, const TAttribute<FSlateColor> &Color = FSlateColor(Green), float Size = 14, bool bWrap = true)
{
    return SNew(STextBlock).Text(Value).Font(Mono(Size)).ColorAndOpacity(Color).AutoWrapText(bWrap).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
}
/** Shades of the button's own colour, as in our other mods' windows. */
inline const FButtonStyle &ButtonStyle()
{
    static const FButtonStyle Style = [] {
        FButtonStyle V;
        V.SetNormal(FSlateColorBrush(FLinearColor::White)).SetHovered(FSlateColorBrush(FLinearColor(1.5f, 1.5f, 1.5f)));
        V.SetPressed(FSlateColorBrush(FLinearColor(2.2f, 2.2f, 2.2f))).SetDisabled(FSlateColorBrush(FLinearColor(.4f, .4f, .4f)));
        V.SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
        return V;
    }();
    return Style;
}
/** A button for the keyboard too: the game never draws the focus, and leaves Enter and Space out of its menus. */
class SVibeButton : public SButton
{
  public:
    virtual FReply OnKeyDown(const FGeometry &Geometry, const FKeyEvent &Key) override
    {
        if (Key.GetKey() != EKeys::Enter && Key.GetKey() != EKeys::SpaceBar)
            return SButton::OnKeyDown(Geometry, Key);
        return Key.IsRepeat() ? FReply::Handled() : ExecuteOnClick();
    }
    virtual int32 OnPaint(const FPaintArgs &Args, const FGeometry &Geometry, const FSlateRect &Culling, FSlateWindowElementList &Out, int32 Layer, const FWidgetStyle &Parent, bool bParentEnabled) const override
    {
        Layer = SButton::OnPaint(Args, Geometry, Culling, Out, Layer, Parent, bParentEnabled);
        // Not after a click.
        if (HasAnyUserFocus().Get(EFocusCause::Cleared) != EFocusCause::Navigation)
            return Layer;
        // White for the dark screen, with black inside it for the beige case.
        static const FSlateRoundedBoxBrush Inner(FLinearColor::Transparent, 0.f, FLinearColor::Black, 4.f), Ring(FLinearColor::Transparent, 0.f, FLinearColor::White, 2.f);
        for (const FSlateBrush *Each : {&Inner, &Ring})
            FSlateDrawElement::MakeBox(Out, ++Layer, Geometry.ToPaintGeometry(), Each, ESlateDrawEffect::None, FLinearColor::Transparent);
        return Layer;
    }
};
inline TSharedRef<SButton> Action(const TAttribute<FText> &Label, TFunction<void()> Do, const TAttribute<FSlateColor> &Color = FSlateColor(ButtonDark), const FLinearColor &Text = Bright)
{
    return SNew(SVibeButton)
        .ButtonStyle(&ButtonStyle())
        .ContentPadding(FMargin(14, 6))
        .ButtonColorAndOpacity(Color)
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        .OnClicked_Lambda([Do] {
            Do();
            return FReply::Handled();
        })[Words(Label, FSlateColor(Text), 13, false)];
}
inline const FScrollBarStyle &BarStyle()
{
    static const FScrollBarStyle Style = [] {
        FScrollBarStyle V = FCoreStyle::Get().GetWidgetStyle<FScrollBarStyle>(TEXT("ScrollBar"));
        V.SetVerticalBackgroundImage(FSlateColorBrush(Glass)).SetNormalThumbImage(FSlateColorBrush(Edge)).SetHoveredThumbImage(FSlateColorBrush(ButtonGreen)).SetDraggedThumbImage(FSlateColorBrush(Muted));
        return V;
    }();
    return Style;
}
inline const FEditableTextBoxStyle &InputStyle()
{
    static const FEditableTextBoxStyle Style = [] {
        auto V = FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>(TEXT("NormalEditableTextBox"));
        V.SetTextStyle(Look(VibeText::ELook::Bold)).SetForegroundColor(Bright).SetFocusedForegroundColor(Bright).SetBackgroundColor(FLinearColor::White).SetPadding(FMargin(12, 8));
        V.SetBackgroundImageNormal(FSlateColorBrush(Well)).SetBackgroundImageHovered(FSlateColorBrush(Hex(TEXT("12261A"))));
        V.SetBackgroundImageFocused(FSlateRoundedBoxBrush(Hex(TEXT("163020")), 0.f, Green, 2.f)).SetBackgroundImageReadOnly(FSlateColorBrush(Well));
        V.SetScrollBarStyle(BarStyle());
        return V;
    }();
    return Style;
}
} // namespace VibeUi

/** The CRT's lines, from what there is to show. */
namespace VibeCrt
{
constexpr double PixelsPerCm = 16.;
constexpr float CheckSeconds = .5f;
constexpr double Range = 2500., LivelyRange = 800.; // further than that it doesn't blink
// 40 characters of 22.4 pixels, and 14 lines, in 1024 x 768 with the edge the case hides.
constexpr int32 Width = 40, Rows = 14;
constexpr float FontSize = 28.f;

struct FRow
{
    FString Text;
    FLinearColor Color = VibeUi::Green;
};

/** The last lines of the chat that fit, and what is going on. */
inline TArray<FRow> Chat(const TArray<FVibeEntry> &Entries, EVibeState State, double Now)
{
    using namespace VibeUi;
    const bool bBlink = int64(Now * 2.) % 2 == 0;
    FRow Last;
    switch (State)
    {
    case EVibeState::Waiting: Last = {FString::Printf(TEXT("%c %s..."), VibeText::Spinner(Now), VibeText::Joke(Now)), Bright}; break;
    case EVibeState::Working: Last = {FString::Printf(TEXT("%c Working"), VibeText::Spinner(Now)), Bright}; break;
    case EVibeState::Talking: Last = {bBlink ? TEXT("_") : TEXT(""), Bright}; break;
    case EVibeState::Asking: Last = {bBlink ? TEXT("ALLOW? It waits for your answer") : TEXT(""), Amber}; break;
    default: Last = {bBlink ? TEXT("> _") : TEXT(">"), Amber};
    }
    Last.Text.LeftInline(Width);
    TArray<FRow> Out = {Last}; // from the bottom up
    for (int32 Index = Entries.Num() - 1; Index >= 0 && Out.Num() < Rows; --Index)
    {
        const FVibeEntry &Entry = Entries[Index];
        FString Text = Entry.Text.Right(3000); // more than fits
        if (Entry.Who == EVibeWho::Ai)
        {
            TArray<FString> Plain;
            for (VibeText::FLine &Line : VibeText::Parse(Text))
                Plain.Add(MoveTemp(Line.Text));
            Text = FString::Join(Plain, TEXT("\n")).TrimEnd();
        }
        else
            Text = (Entry.Who == EVibeWho::You ? TEXT("> ") : Entry.Who == EVibeWho::Tool ? TEXT("* ") : TEXT("- ")) + Text;
        if (Text.IsEmpty())
            continue;
        const FLinearColor Color = Entry.bError ? Red : Entry.Who == EVibeWho::You ? Amber : Entry.Who == EVibeWho::Ai ? Green : Muted;
        const TArray<FString> Lines = VibeText::Wrap(Text, Width, Entry.Who == EVibeWho::Ai ? 0 : 2);
        for (int32 Line = Lines.Num() - 1; Line >= 0 && Out.Num() < Rows; --Line)
            Out.Add({Lines[Line], Color});
    }
    Algo::Reverse(Out);
    return Out;
}

inline TArray<FRow> Idle(const FString &UseKey, bool bNeedsKey, double Now)
{
    using namespace VibeUi;
    static const TCHAR *const Slogans[] = {
        TEXT("IT COMPILES. SHIP IT."),
        TEXT("YOUR FACTORY. MY PROBLEM NOW."),
        TEXT("NO THOUGHTS. ONLY CONVEYORS."),
        TEXT("WORKS ON MY PLANET."),
        TEXT("TRUST ME, I AM AUTOCOMPLETE."),
        TEXT("MORE SCREWS WILL FIX IT."),
        TEXT("BUGS ARE FEATURES WITH LEGS."),
        TEXT("99 BELTS IN THE CODE."),
        TEXT("NOT ADA. ADA HAS A BUDGET."),
        TEXT("VERY IMPROVISED BUILDING EXPERT"),
        TEXT("INTERN OF THE MONTH. SELF-AWARDED."),
    };
    static const TCHAR *const Stats[] = {
        TEXT("Confidence ............... 100%"),
        TEXT("Tests written ............ 0"),
        TEXT("Coffee ................... LOW"),
        TEXT("Conveyors reviewed ....... LGTM"),
        TEXT("Spaghetti ................ AL DENTE"),
        TEXT("Lizard Doggos petted ..... NOT ENOUGH"),
        TEXT("Promotion to ADA ......... PENDING"),
    };
    const int64 Turn = int64(Now / 5.);
    // The icon's face, >_<, which shuts its eyes for a moment: half a second, as often as the screen is drawn.
    const bool bShut = int64(Now * 2.) % 9 == 0;
    TArray<FRow> Out = {{TEXT("VIBE-OS 0.1   64K RAM   0K TESTS"), Muted},
                        {},
                        {bShut ? TEXT("") : TEXT("###                       ###"), Bright},
                        {bShut ? TEXT("") : TEXT("   ###                 ###"), Bright},
                        {bShut ? TEXT("#########           #########") : TEXT("      ###           ###"), Bright},
                        {bShut ? TEXT("") : TEXT("   ###                 ###"), Bright},
                        {bShut ? TEXT("           #######") : TEXT("###        #######        ###"), Bright},
                        {},
                        {Slogans[Turn % UE_ARRAY_COUNT(Slogans)], Amber},
                        {},
                        {Stats[Turn % UE_ARRAY_COUNT(Stats)], Muted},
                        {Stats[(Turn + 1) % UE_ARRAY_COUNT(Stats)], Muted},
                        {}};
    Out.Add({(bNeedsKey ? FString::Printf(TEXT("> no AI yet: [%s] to set up"), *UseKey) : FString::Printf(TEXT("> [%s] to vibe"), *UseKey)) + (int64(Now * 2.) % 2 ? TEXT("") : TEXT("_")), Green});
    return Out;
}
} // namespace VibeCrt
