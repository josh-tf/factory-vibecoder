// The window: the chat, the question before a change, the chats of before, and the settings. It shows UVibeAgent and tells it what the player wants; only a
// half-typed message is its own.
#include "VibeWidget.h"
#include "FGHUD.h"
#include "FGPlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/BaseTextLayoutMarshaller.h"
#include "Framework/Text/SlateTextRun.h"
#include "Framework/Text/TextLayout.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UI/FGGameUI.h"
#include "VibeAgent.h"
#include "VibeBuild.h"
#include "VibeFree.h"
#include "VibeSettings.h"
#include "VibeStyle.h"
#include "VibeTerminal.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SMultiLineEditableText.h"

#define LOCTEXT_NAMESPACE "FactoryVibecoder"

namespace VibeWindowParts
{
constexpr float WindowWidth = 1120.f, WindowHeight = 760.f;
constexpr float PhoneWidth = 500.f, PhoneHeight = 940.f; // about as the model
constexpr int32 LongestMessage = 20000;
/** After a question appears, so a double click or a held key can't answer one that nobody has read. */
constexpr double ReadSeconds = .4;

/** Draws the AI's Markdown in a text that can still be selected; what is copied has no marks in it. */
class FMarkdown : public FBaseTextLayoutMarshaller
{
  public:
    virtual void SetText(const FString &Source, FTextLayout &Layout) override
    {
        TArray<FTextLayout::FNewLineData> Lines;
        for (const VibeText::FLine &Line : VibeText::Parse(Source))
        {
            const TSharedRef<FString> Whole = MakeShared<FString>(Line.Text);
            TArray<TSharedRef<IRun>> Runs;
            for (const VibeText::FSpan &Span : Line.Spans)
                Runs.Add(FSlateTextRun::Create(FRunInfo(), Whole, VibeUi::Look(Span.Look), FTextRange(Span.Begin, Span.End)));
            Lines.Emplace(Whole, MoveTemp(Runs));
        }
        Layout.AddLines(Lines);
    }
    virtual void GetText(FString &Out, const FTextLayout &Layout) override { Layout.GetAsText(Out); }
};

/** Text to select with the mouse. Tab passes it by, or it would stop at every message. */
class SVibeText : public SMultiLineEditableText
{
  public:
    virtual bool SupportsKeyboardFocus() const override { return IsHovered(); }
};

/** To read, select and copy (Ctrl+C). */
TSharedRef<SMultiLineEditableText> Readable(const FString &Text, const FLinearColor &Color, const TSharedPtr<ITextLayoutMarshaller> &Marshaller = nullptr)
{
    static const auto Make = [](const FLinearColor &Of) { return FTextBlockStyle(VibeUi::Look(VibeText::ELook::Plain)).SetColorAndOpacity(Of); };
    static const FTextBlockStyle Amber = Make(VibeUi::Amber), Red = Make(VibeUi::Red), Muted = Make(VibeUi::Muted), Green = Make(VibeUi::Green);
    const FTextBlockStyle &Style = Color == VibeUi::Amber ? Amber : Color == VibeUi::Red ? Red : Color == VibeUi::Muted ? Muted : Green;
    return SNew(SVibeText).TextStyle(&Style).Marshaller(Marshaller).Text(FText::FromString(Text)).IsReadOnly(true).AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping).AllowContextMenu(false);
}

FText Privacy()
{
    return LOCTEXT("Privacy", "What is sent to the AI: what you type, what its tools read from your factory (names on signs too), and a picture of your screen when it "
                              "uses look. It goes straight from your game to the AI you choose, and that provider may bill you. Nothing goes to the maker of this mod. "
                              "Your last chats are kept on this computer, as plain text; delete them under Chats.");
}
} // namespace VibeWindowParts

class SVibeWindow : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(SVibeWindow) {}
    SLATE_END_ARGS()

    void Construct(const FArguments &, UVibeWindow *InWindow)
    {
        using namespace VibeUi;
        Window = InWindow;
        bPhone = InWindow->IsPhone();
        const FLinearColor On = bPhone ? Bright : Ink, Knob = bPhone ? ButtonDark : BeigeDark; // written on the phone's glass, or on the terminal's case
        const auto Spent = Words(TAttribute<FText>::CreateSP(this, &SVibeWindow::About), FSlateColor(bPhone ? Muted : InkMuted), 12, false);
        Spent->SetOverflowPolicy(ETextOverflowPolicy::Ellipsis); // another AI's model can have a long name
        const auto Mark = SNew(SBox).WidthOverride(14).HeightOverride(14)[Panel(SNullWidget::NullWidget, FSlateColor(Orange))];
        const auto Title = Words(LOCTEXT("Title", "FACTORY VIBECODER"), FSlateColor(On), 13, false);
        const auto Yolo = SNew(SBox).Visibility_Lambda([this] {
            const auto *Of = Agent();
            return Of && Of->IsYolo() ? EVisibility::Visible : EVisibility::Collapsed;
        })[Action(LOCTEXT("YoloOff", "YOLO: turn off"), [this] {
            if (auto *Of = Agent())
                Of->SetYolo(false);
            FocusFirst(); // this button goes away
        }, FSlateColor(ButtonRed))];
        const auto NewChat = SNew(SBox).Visibility_Lambda([this] { return bChat || bList ? EVisibility::Visible : EVisibility::Collapsed; })
            [Action(LOCTEXT("NewChat", "New chat"), [this] {
                if (auto *Of = Agent())
                    Of->Reset();
                bStick = true;
                Refresh();
                ShowPage(true);
            }, FSlateColor(Knob), On)];
        const auto Chats = SNew(SBox).Visibility_Lambda([this] { return bChat ? EVisibility::Visible : EVisibility::Collapsed; })
            [Action(LOCTEXT("Chats", "Chats"), [this] { ShowChats(); }, FSlateColor(Knob), On)];
        const auto Turn = SNew(SBox).Visibility_Lambda([this] { return bChat || bList || !NeedsKey() ? EVisibility::Visible : EVisibility::Collapsed; })
            [Action(TAttribute<FText>::CreateLambda([this] { return bChat ? LOCTEXT("Settings", "Settings") : LOCTEXT("Back", "Back to the chat"); }), [this] { ShowPage(!bChat); }, FSlateColor(Knob), On)];
        const auto Shut = Action(INVTEXT("\u00D7"), [this] {
            if (Window.IsValid())
                Window->Close();
        }, FSlateColor(Knob), On);
        Shut->SetToolTipText(LOCTEXT("Close", "Close"));
        if (bPhone)
        {
            const auto Top = SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[Mark] + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Title] +
                             SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Shut];
            const auto Buttons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8., 8.)) + SWrapBox::Slot()[NewChat] + SWrapBox::Slot()[Chats] + SWrapBox::Slot()[Turn] + SWrapBox::Slot()[Yolo];
            ChildSlot[Case(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().Padding(Side(), 10, Side(), 0)[Top] + SVerticalBox::Slot().AutoHeight().Padding(Side(), 4, Side(), 8)[Spent] +
                           SVerticalBox::Slot().AutoHeight().Padding(Side(), 0, Side(), 10)[Buttons] +
                           SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(2)[Panel(SNullWidget::NullWidget, FSlateColor(Edge))]] + SVerticalBox::Slot().FillHeight(1)[SAssignNew(Page, SBox)])];
        }
        else
        {
            const auto Header = SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 14, 0)[Mark] + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Title] +
                                SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(18, 0)[Spent] + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[Yolo] +
                                SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[NewChat] + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[Chats] +
                                SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[Turn] +
                                SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Shut];
            // A beige case with a dark screen in it, like the terminal itself.
            ChildSlot[Panel(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(50).VAlign(VAlign_Center)[Header]] +
                                SVerticalBox::Slot().FillHeight(1)[Panel(SAssignNew(Page, SBox), FSlateColor(Glass))],
                            FSlateColor(Beige), FMargin(12, 0, 12, 12))];
        }
        Chat = MakeChat();
        ShowPage(!NeedsKey());
        Refresh();
    }

    virtual void Tick(const FGeometry &Geometry, const double Now, const float Delta) override
    {
        SCompoundWidget::Tick(Geometry, Now, Delta);
        // The game gives the focus to the window as a whole, also after a click beside everything: typing must go somewhere.
        // At first it can take a few frames before anything can have it.
        if (Window.IsValid() && (Window->HasKeyboardFocus() || (Frames < 10 && !HasFocusedDescendants())))
            FocusFirst();
        Frames = FMath::Min(Frames + 1, 10);
        // Each frame, as wrapped text gets its height a frame late. Not away from a row that Tab went to.
        const auto Focused = List->HasFocusedDescendants() ? FSlateApplication::Get().GetKeyboardFocusedWidget() : nullptr;
        if (bStick && !(Focused && Focused->HasAnyUserFocus().Get(EFocusCause::Cleared) == EFocusCause::Navigation))
            Scroll->ScrollToEnd();
    }

    /** Before anything in the window sees it. True if it was for us. */
    bool TakeKey(const FKeyEvent &Key)
    {
        if (!bChat || Key.IsAltDown() || Key.IsControlDown() || Key.IsCommandDown())
            return false;
        const FKey Pressed = Key.GetKey();
        if (Pressed == EKeys::PageUp || Pressed == EKeys::PageDown)
        {
            const float Shown = Scroll->GetTickSpaceGeometry().GetLocalSize().Y, End = Scroll->GetScrollOffsetOfEnd();
            const float To = FMath::Clamp(Scroll->GetScrollOffset() + (Pressed == EKeys::PageUp ? -.85f : .85f) * Shown, 0.f, End);
            Scroll->SetScrollOffset(To);
            OnScrolled(To);
            return true;
        }
        if (Asked.IsSet() && !Key.IsShiftDown())
        {
            // Function keys, because nobody types one by accident in the middle of a message.
            const TPair<FKey, EVibeAnswer> Answers[] = {{EKeys::F1, EVibeAnswer::Yes}, {EKeys::F2, EVibeAnswer::No}, {EKeys::F3, EVibeAnswer::Always}, {EKeys::F4, EVibeAnswer::Yolo}};
            for (const auto &[Each, Given] : Answers)
                if (Pressed == Each)
                {
                    if (!Key.IsRepeat())
                        Answer(Given);
                    return true;
                }
        }
        // Typing after a click on the transcript: the letter itself comes after this, to whoever has the focus by then.
        if (Key.GetCharacter() > ' ' && !Input->HasKeyboardFocus())
            FocusFirst();
        return false;
    }

    /** What changed since last time, and no more: a selection and an opened detail stay. */
    void Refresh()
    {
        const auto *Of = Agent();
        if (!Of)
            return;
        const TArray<FVibeEntry> &Entries = Of->GetEntries();
        if (Entries.Num() < Rows.Num() || !ShownChat.Equals(Of->GetChatId())) // another chat
        {
            ShownChat = Of->GetChatId();
            List->ClearChildren();
            Rows.Reset();
        }
        for (int32 Index = 0; Index < Entries.Num(); ++Index)
        {
            const FVibeEntry &Entry = Entries[Index];
            if (!Rows.IsValidIndex(Index))
            {
                FRow &New = Rows.AddDefaulted_GetRef();
                const bool bTight = Index && Entry.Who == EVibeWho::Tool && Entries[Index - 1].Who == EVibeWho::Tool;
                List->AddSlot().AutoHeight().Padding(0, bTight ? 0 : 12, 0, 0)[SAssignNew(New.Box, SBox)];
                Fill(New, Entry);
                continue;
            }
            FRow &Row = Rows[Index];
            const bool bSameText = Row.Shown.Text.Equals(Entry.Text);
            if (Row.Shown.Who == Entry.Who && Row.Shown.bDone == Entry.bDone && Row.Shown.bError == Entry.bError && bSameText && Row.Shown.Detail.Equals(Entry.Detail))
                continue;
            if (Entry.Who == EVibeWho::Ai && Row.Shown.Who == EVibeWho::Ai && Row.Words)
            {
                // Streaming: the same widget, or it would lose its width each frame.
                Row.Shown = Entry;
                if (!bSameText)
                    Row.Words->SetText(FText::FromString(Entry.Text.TrimEnd()));
                Row.Box->SetVisibility(Entry.Text.TrimStartAndEnd().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
            }
            else
                Fill(Row, Entry);
        }

        if (bList && !Listed.Equals(Stamp()))
            ShowChats();

        const bool bBusy = Of->GetState() != EVibeState::Idle;
        if (bBusy != BusySince.IsSet())
            BusySince = bBusy ? TOptional<double>(FPlatformTime::Seconds()) : TOptional<double>();

        const FVibeApproval *Now = Of->GetApproval();
        if (!Now)
        {
            if (Asked.IsSet())
                Question->SetContent(SNullWidget::NullWidget);
            Asked.Reset();
        }
        else if (!IsAsked(*Now))
        {
            Asked = *Now;
            AskedAt = FPlatformTime::Seconds();
            Question->SetContent(MakeQuestion(*Now));
        }
    }

  private:
    struct FRow
    {
        FVibeEntry Shown;
        TSharedPtr<SBox> Box;
        TSharedPtr<SMultiLineEditableText> Words; // the AI's
    };

    UVibeAgent *Agent() const { return Window.IsValid() ? UVibeAgent::Get(Window.Get()) : nullptr; }
    bool NeedsKey() const
    {
        const auto *Of = Agent();
        return Of && Of->NeedsKey();
    }
    const AVibeTerminal *Terminal() const
    {
        const auto *Its = Window.IsValid() ? Cast<AVibeTerminal>(Window->mInteractObject) : nullptr;
        return IsValid(Its) ? Its : nullptr;
    }
    bool HasPower() const { return bPhone || (Terminal() && Terminal()->IsOn()); }
    float Side() const { return bPhone ? 12.f : 20.f; }

    /** The phone in its rugged case: rubber, orange corners that stick out, a beige rim, black glass. */
    static TSharedRef<SWidget> Case(const TSharedRef<SWidget> &Screen)
    {
        using namespace VibeUi;
        const auto Out = SNew(SOverlay);
        for (const EHorizontalAlignment Across : {HAlign_Left, HAlign_Right})
        {
            for (const EVerticalAlignment Down : {VAlign_Top, VAlign_Bottom})
                Out->AddSlot().HAlign(Across).VAlign(Down)[SNew(SBox).WidthOverride(120).HeightOverride(120)[Rounded<44>(SNullWidget::NullWidget, Orange)]];
            // Volume at the left, power at the right.
            Out->AddSlot().HAlign(Across).VAlign(VAlign_Top).Padding(1, 190, 1, 0)[SNew(SBox).WidthOverride(12).HeightOverride(Across == HAlign_Left ? 130 : 80)[Rounded<4>(SNullWidget::NullWidget, Black)]];
        }
        const auto Speaker = SNew(SBox).HeightOverride(18).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SBox).WidthOverride(80).HeightOverride(5)[Rounded<2>(SNullWidget::NullWidget, Rubber)]];
        const auto Front = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Speaker] + SVerticalBox::Slot().FillHeight(1)[Rounded<20>(Screen, Glass)];
        Out->AddSlot().Padding(6)[Rounded<40>(Rounded<30>(Rounded<27>(Front, Black, FMargin(6, 0, 6, 6)), Beige, FMargin(3)), Rubber, FMargin(10))];
        return Out;
    }
    EVibeState State() const
    {
        const auto *Of = Agent();
        return Of ? Of->GetState() : EVibeState::Idle;
    }
    bool IsAsked(const FVibeApproval &Now) const { return Asked.IsSet() && Asked->Tool.Equals(Now.Tool) && Asked->Text.Equals(Now.Text); }

    void FocusFirst()
    {
        const TSharedPtr<SWidget> To = bChat ? TSharedPtr<SWidget>(Input) : TSharedPtr<SWidget>(KeyBox);
        if (To)
            FSlateApplication::Get().SetKeyboardFocus(To);
        else if (Window.IsValid())
            Window->SetKeyboardFocus(); // the list of chats: Esc has to reach the window
    }

    /** The model, and what this session has cost. */
    FText About() const
    {
        const auto *Of = Agent();
        if (!Of)
            return FText();
        const FVibeSettings &Settings = FVibeSettings::Get();
        const FText Model = FText::FromString(Settings.Provider == EVibeProvider::Anthropic ? Settings.Model : Settings.OtherModel);
        if (const TOptional<double> Cost = Of->GetCost())
        {
            FNumberFormattingOptions Digits;
            Digits.SetMinimumFractionalDigits(2).SetMaximumFractionalDigits(*Cost < 1. ? 4 : 2);
            return FText::Format(LOCTEXT("CostUsd", "{0}  about ${1} (estimate)"), Model, FText::AsNumber(*Cost, &Digits));
        }
        return FText::Format(LOCTEXT("CostTokens", "{0}  {1} tokens"), Model, FText::AsNumber(Of->GetTokens()));
    }

    void Say(const FText &What)
    {
        Note = What;
        NoteUntil = FPlatformTime::Seconds() + 5.;
    }

    /** The line above the input. It never stands still while the player waits. */
    FText Status() const
    {
        const double Now = FPlatformTime::Seconds();
        if (Now < NoteUntil)
            return Note;
        const EVibeState Is = State();
        if (Is == EVibeState::Asking)
            return LOCTEXT("Asking", "Waiting for you. Esc closes this window so you can look around; the question waits.");
        if (Is != EVibeState::Idle)
        {
            const FString What = Is == EVibeState::Waiting ? FString(VibeText::Joke(Now)) : Is == EVibeState::Talking ? LOCTEXT("Talking", "Typing").ToString() : LOCTEXT("Working", "Using a tool").ToString();
            return FText::FromString(FString::Printf(TEXT("%c %s... %ds"), VibeText::Spinner(Now), *What, int32(Now - BusySince.Get(Now))));
        }
        if (!HasPower())
            return LOCTEXT("NoPower", "NO POWER. No power, no vibes: give this terminal 5 MW to talk. Your chat and the settings are still here.");
        if (bPhone)
            return LOCTEXT("HintsPhone", "Enter: send   Esc: close, to look elsewhere");
        return LOCTEXT("Hints", "Enter: send   Shift+Enter: new line   Page Up/Down: scroll   Esc: close");
    }
    FSlateColor StatusColor() const
    {
        const EVibeState Is = State();
        return FSlateColor(FPlatformTime::Seconds() < NoteUntil || Is == EVibeState::Asking || (Is == EVibeState::Idle && !HasPower()) ? VibeUi::Amber : Is == EVibeState::Idle ? VibeUi::Muted : VibeUi::Bright);
    }

    void OnScrolled(float Offset) { bStick = Offset >= Scroll->GetScrollOffsetOfEnd() - 8.f; }

    void Submit()
    {
        auto *Of = Agent();
        const FString Typed = Input->GetText().ToString().TrimStartAndEnd();
        if (!Of || Typed.IsEmpty())
            return;
        if (!HasPower())
            return Say(LOCTEXT("SendNoPower", "Not sent: the terminal has no power."));
        if (Of->GetState() != EVibeState::Idle)
            return Say(LOCTEXT("SendBusy", "Not sent: it is still busy. Your message waits here; Stop ends its turn."));
        if (Of->NeedsKey())
            return ShowPage(false);
        if (!FVibeSettings::Get().bToldPrivacy)
            return Say(LOCTEXT("SendPrivacy", "Not sent: read the note above first, and press Got it."));
        if (Typed.Len() > VibeWindowParts::LongestMessage)
            return Say(FText::Format(LOCTEXT("SendLong", "Not sent: at most {0} characters."), VibeWindowParts::LongestMessage));
        if (Of->Send(Typed, Terminal()))
            Input->SetText(FText::GetEmpty());
        bStick = true;
        Refresh();
    }

    void Answer(EVibeAnswer Given)
    {
        auto *Of = Agent();
        const FVibeApproval *Now = Of ? Of->GetApproval() : nullptr;
        // Only what the player has seen: a newer question may have come since it was drawn.
        if (!Now || !IsAsked(*Now))
            return Refresh();
        if (FPlatformTime::Seconds() - AskedAt < VibeWindowParts::ReadSeconds)
            return;
        Asked.Reset(); // the next one is new, also when it says the same
        Question->SetContent(SNullWidget::NullWidget);
        Of->Answer(Given);
        Refresh();
        FocusFirst();
    }

    void Fill(FRow &Row, const FVibeEntry &Entry)
    {
        using namespace VibeUi;
        using namespace VibeWindowParts;
        Row.Shown = Entry;
        Row.Words.Reset();
        Row.Box->SetVisibility(EVisibility::Visible);
        const auto Marked = [](const TCHAR *Mark, const FLinearColor &Color, const FString &Text) {
            return SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()[Words(FText::FromString(Mark), FSlateColor(Color), 14, false)] + SHorizontalBox::Slot().FillWidth(1)[Readable(Text, Color)];
        };
        switch (Entry.Who)
        {
        case EVibeWho::You: Row.Box->SetContent(Marked(TEXT("> "), Amber, Entry.Text)); break;
        case EVibeWho::Notice: Row.Box->SetContent(Marked(Entry.bError ? TEXT("! ") : TEXT("- "), Entry.bError ? Red : Muted, Entry.Text)); break;
        case EVibeWho::Ai:
            Row.Box->SetContent(SAssignNew(Row.Words, VibeWindowParts::SVibeText)
                                    .TextStyle(&Look(VibeText::ELook::Plain))
                                    .Marshaller(MakeShared<FMarkdown>())
                                    .Text(FText::FromString(Entry.Text.TrimEnd()))
                                    .IsReadOnly(true)
                                    .AutoWrapText(true)
                                    .WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
                                    .AllowContextMenu(false));
            Row.Box->SetVisibility(Entry.Text.TrimStartAndEnd().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
            break;
        case EVibeWho::Tool: Row.Box->SetContent(ToolRow(Entry)); break;
        }
    }

    /** One line; a click shows what it said back. */
    static TSharedRef<SWidget> ToolRow(const FVibeEntry &Entry)
    {
        using namespace VibeUi;
        const FLinearColor Color = Entry.bError ? Red : Muted;
        const FString Text = TEXT("* ") + Entry.Text + (!Entry.bDone ? TEXT(" ...") : Entry.bError ? TEXT("  didn't work") : TEXT(""));
        if (Entry.Detail.IsEmpty())
            return Words(FText::FromString(Text), FSlateColor(Color));
        const TSharedRef<bool> bOpen = MakeShared<bool>(false);
        const TSharedRef<SBox> Detail = SNew(SBox).MaxDesiredHeight(260).Padding(FMargin(24, 4, 0, 8));
        const auto Label = TAttribute<FText>::CreateLambda([bOpen, Text] { return FText::FromString(Text + (*bOpen ? TEXT(" [-]") : TEXT(" [+]"))); });
        return SNew(SVerticalBox) +
               SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
                   [SNew(SVibeButton).ButtonStyle(&ButtonStyle()).ContentPadding(FMargin(0)).ButtonColorAndOpacity(Glass).OnClicked_Lambda([bOpen, Detail, Said = Entry.Detail, Color] {
                       *bOpen = !*bOpen;
                       // Made when asked for: a result can be 24 KB, and there can be many.
                       if (*bOpen)
                           Detail->SetContent(SNew(SScrollBox).ScrollBarStyle(&BarStyle()).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[VibeWindowParts::Readable(Said, Color)]);
                       else
                           Detail->SetContent(SNullWidget::NullWidget);
                       return FReply::Handled();
                   })[Words(Label, FSlateColor(Color))]] +
               SVerticalBox::Slot().AutoHeight()[Detail];
    }

    TSharedRef<SWidget> MakeQuestion(const FVibeApproval &What)
    {
        using namespace VibeUi;
        const auto Button = [this](const FText &Label, EVibeAnswer Given, const FLinearColor &Color) { return Action(Label, [this, Given] { Answer(Given); }, FSlateColor(Color)); };
        const auto Buttons = SNew(SWrapBox).UseAllottedSize(true) + SWrapBox::Slot().Padding(0, 10, 10, 0)[Button(LOCTEXT("Yes", "F1  Yes"), EVibeAnswer::Yes, ButtonGreen)] +
                             SWrapBox::Slot().Padding(0, 10, 10, 0)[Button(LOCTEXT("No", "F2  No"), EVibeAnswer::No, ButtonDark)] +
                             SWrapBox::Slot().Padding(0, 10, 10, 0)[Button(FText::Format(LOCTEXT("Always", "F3  Always allow {0}"), FText::FromString(What.Tool)), EVibeAnswer::Always, ButtonDark)] +
                             SWrapBox::Slot().Padding(0, 10, 0, 0)[Button(LOCTEXT("Yolo", "F4  YOLO mode: allow everything"), EVibeAnswer::Yolo, ButtonRed)];
        return Boxed(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Words(FText::Format(LOCTEXT("Allow", "ALLOW?  {0}"), FText::FromString(What.Tool)), FSlateColor(Amber))] +
                         SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[SNew(SBox).MaxDesiredHeight(230)[SNew(SScrollBox).ScrollBarStyle(&BarStyle()).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[Words(FText::FromString(What.Text), FSlateColor(Bright))]]] +
                         SVerticalBox::Slot().AutoHeight()[Buttons] +
                         SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[Words(LOCTEXT("AllowHint", "Always and YOLO mode last until you close the game."), FSlateColor(Muted), 11)],
                     Amber);
    }

    /** A box that asks for attention, with a coloured edge. */
    TSharedRef<SWidget> Boxed(const TSharedRef<SWidget> &Body, const FLinearColor &Color) const
    {
        using namespace VibeUi;
        return SNew(SBox).Padding(FMargin(Side(), 0, Side(), 12))[Panel(Panel(Body, FSlateColor(Hex(TEXT("15251A"))), FMargin(16, 12)), FSlateColor(Color), FMargin(6, 0, 0, 0))];
    }

    TSharedRef<SWidget> MakeWelcome()
    {
        using namespace VibeUi;
        const auto Starts = SNew(SVerticalBox);
        // The phone's are short, as a button's label doesn't wrap, and about what it is pointed at.
        const TArray<FText> Phone = {LOCTEXT("PhoneAsk", "What am I looking at?"), LOCTEXT("PhoneStart2", "Why isn't this running?"), LOCTEXT("PhoneStart3", "Roast this spaghetti."), LOCTEXT("PhoneStart4", "Build something nice here.")};
        const TArray<FText> Desk = {LOCTEXT("Start1", "What is wrong with my factory?"), LOCTEXT("Start2", "Look at this and roast my spaghetti."), LOCTEXT("Start3", "Build me a small iron plate line right here."),
                                  LOCTEXT("Start4", "Will I blow a fuse?")};
        for (const FText &Each : bPhone ? Phone : Desk)
            Starts->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 8)[Action(Each, [this, Each] {
                Input->SetText(Each);
                FocusFirst();
            })];
        return SNew(SBox).Visibility_Lambda([this] { return Rows.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
            [SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 6)[Words(LOCTEXT("Welcome", "Hello, Pioneer. I am VIBE, your Very Improvised Building Expert."), FSlateColor(Bright), 18)] +
             SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 18)
                 [Words(LOCTEXT("WelcomeMore", "I can see your factory, change it and build in it. I ask before I touch anything. I am confident about all of it and right about most of it."), FSlateColor(Muted))] +
             SVerticalBox::Slot().AutoHeight()[Starts]];
    }

    TSharedRef<SWidget> MakeChat()
    {
        using namespace VibeUi;
        const auto When = [](TFunction<bool()> Shown) { return TAttribute<EVisibility>::CreateLambda([Shown] { return Shown() ? EVisibility::Visible : EVisibility::Collapsed; }); };

        const auto Told = SNew(SBox).Visibility(When([] { return !FVibeSettings::Get().bToldPrivacy; }))[Boxed(
            SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Words(VibeWindowParts::Privacy())] +
                SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 10, 0, 0)[Action(LOCTEXT("GotIt", "Got it"), [this] {
                    FVibeSettings New = FVibeSettings::Get();
                    New.bToldPrivacy = true;
                    if (auto *Of = Agent(); !Of || !Of->UseSettings(New))
                        Say(LOCTEXT("GotItBusy", "It is still busy. Try again when it is done."));
                    FocusFirst();
                }, FSlateColor(ButtonGreen))],
            Green)];

        const auto Capped = SNew(SBox).Visibility(When([this] {
            const auto *Of = Agent();
            return Of && Of->IsCapped();
        }))[Boxed(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Words(LOCTEXT("Capped", "This session has reached the limit you set, so nothing more is sent."), FSlateColor(Amber))] +
                      SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 10, 0, 0)[Action(TAttribute<FText>::CreateLambda([] {
                          const FVibeSettings &Settings = FVibeSettings::Get();
                          return Settings.Provider == EVibeProvider::Anthropic ? FText::Format(LOCTEXT("RaiseUsd", "Allow another ${0}"), FText::AsNumber(Settings.CapUsd))
                                                                               : FText::Format(LOCTEXT("RaiseTokens", "Allow another {0} tokens"), FText::AsNumber(Settings.CapTokens));
                      }), [this] {
                          if (auto *Of = Agent())
                              Of->RaiseCap();
                          FocusFirst();
                      }, FSlateColor(ButtonGreen))],
                  Amber)];

        const auto Bar = SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [Words(TAttribute<FText>::CreateSP(this, &SVibeWindow::Status), TAttribute<FSlateColor>::CreateSP(this, &SVibeWindow::StatusColor), 12)] +
            SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 0, 0)[SNew(SBox).Visibility(When([this] { return !bStick; }))[Action(LOCTEXT("Newest", "To the newest"), [this] {
                bStick = true;
                FocusFirst();
            })]];

        const auto Typing = SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().Padding(0, 9, 10, 0)[bPhone ? SNullWidget::NullWidget : TSharedRef<SWidget>(Words(INVTEXT(">"), FSlateColor(Amber), 14, false))] +
            SHorizontalBox::Slot().FillWidth(1)[SNew(SBox).MinDesiredHeight(66).MaxDesiredHeight(180)
                [SAssignNew(Input, SMultiLineEditableTextBox)
                     .Style(&InputStyle())
                     .AutoWrapText(true)
                     .AllowContextMenu(false)
                     .ClearKeyboardFocusOnCommit(false)
                     .HintText(bPhone ? LOCTEXT("InputHintPhone", "Point, and ask about it") : LOCTEXT("InputHint", "Ask, or tell it what to build"))
                     .OnKeyDownHandler_Lambda([this](const FGeometry &, const FKeyEvent &Key) {
                         if (Key.GetKey() != EKeys::Enter || Key.IsShiftDown())
                             return FReply::Unhandled();
                         if (!Key.IsRepeat())
                             Submit();
                         return FReply::Handled();
                     })
                     .OnKeyCharHandler_Lambda([this](const FGeometry &, const FCharacterEvent &Char) {
                         // The Use key that opened the window may still be held: its repeats are not typing.
                         bTyped |= !Char.IsRepeat();
                         return bTyped ? FReply::Unhandled() : FReply::Handled();
                     })]] +
            SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 0, 0)[SNew(SBox).MinDesiredWidth(bPhone ? 72 : 96)[Action(
                TAttribute<FText>::CreateLambda([this] { return State() == EVibeState::Idle ? LOCTEXT("Send", "Send") : LOCTEXT("Stop", "Stop"); }),
                [this] {
                    if (State() == EVibeState::Idle)
                        Submit();
                    else if (auto *Of = Agent())
                    {
                        Of->Stop();
                        Refresh();
                    }
                    FocusFirst();
                },
                TAttribute<FSlateColor>::CreateLambda([this] { return FSlateColor(State() != EVibeState::Idle ? ButtonRed : HasPower() ? ButtonGreen : ButtonDark); }))]];

        return SNew(SVerticalBox) +
               SVerticalBox::Slot().FillHeight(1).Padding(Side(), 4, 8, 12)
                   [SAssignNew(Scroll, SScrollBox).ScrollBarStyle(&BarStyle()).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll).OnUserScrolled(this, &SVibeWindow::OnScrolled) + SScrollBox::Slot().Padding(0, 0, Side() - 8, 0)[MakeWelcome()] +
                    SScrollBox::Slot().Padding(0, 0, Side() - 8, 0)[SAssignNew(List, SVerticalBox)]] +
               SVerticalBox::Slot().AutoHeight()[Told] + SVerticalBox::Slot().AutoHeight()[Capped] + SVerticalBox::Slot().AutoHeight()[SAssignNew(Question, SBox)] +
               SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(2)[Panel(SNullWidget::NullWidget, FSlateColor(Edge))]] +
               SVerticalBox::Slot().AutoHeight().Padding(Side(), 8, Side(), 8)[SNew(SBox).MinDesiredHeight(28)[Bar]] + SVerticalBox::Slot().AutoHeight().Padding(Side(), 0, Side(), 14)[Typing];
    }

    // --- The chats of before ---------------------------------------------------------------------------------------------------

    /** Changes when the list does. */
    FString Stamp() const
    {
        const auto *Of = Agent();
        return Of && Of->GetChats().Num() ? FString::Printf(TEXT("%d %lld"), Of->GetChats().Num(), Of->GetChats()[0].When.GetTicks()) : FString();
    }

    void ShowChats()
    {
        const auto *Of = Agent();
        if (!Of)
            return;
        using namespace VibeUi;
        bChat = false;
        bList = true;
        Listed = Stamp();
        const auto Lines = SNew(SVerticalBox);
        for (const FVibeChat &Each : Of->GetChats())
        {
            const bool bThis = Each.Id.Equals(Of->GetChatId());
            const auto Name = Words(FText::FromString(Each.Title), FSlateColor(bThis ? Amber : Bright), 14, false);
            Name->SetOverflowPolicy(ETextOverflowPolicy::Ellipsis);
            const FText About = FText::Format(LOCTEXT("ChatAbout", "{0}  {1}"), bThis ? LOCTEXT("ChatThis", "this chat") : VibeText::Ago(FDateTime::UtcNow() - Each.When), FText::FromString(Each.Place));
            const auto Place = Words(About, FSlateColor(Muted), 11, false);
            Place->SetOverflowPolicy(ETextOverflowPolicy::Ellipsis);
            const auto Row = SNew(SVibeButton)
                                 .ButtonStyle(&ButtonStyle())
                                 .ContentPadding(FMargin(14, 8))
                                 .ButtonColorAndOpacity(Hex(TEXT("15251A")))
                                 .HAlign(HAlign_Fill)
                                 .OnClicked_Lambda([this, Id = Each.Id] {
                                     OpenChat(Id);
                                     return FReply::Handled();
                                 })[SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Name] + SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[Place]];
            const auto Delete = Action(TAttribute<FText>::CreateLambda([this, Id = Each.Id] { return Doomed.Equals(Id) ? LOCTEXT("DeleteSure", "Sure?") : LOCTEXT("Delete", "Delete"); }),
                                       [this, Id = Each.Id] { DeleteChat(Id); }, TAttribute<FSlateColor>::CreateLambda([this, Id = Each.Id] { return FSlateColor(Doomed.Equals(Id) ? ButtonRed : ButtonDark); }));
            Lines->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1)[Row] + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)[SNew(SBox).MinDesiredWidth(92)[Delete]]];
        }
        const auto Hint = TAttribute<FText>::CreateLambda([this, bNone = Of->GetChats().IsEmpty()] {
            return bNone                          ? LOCTEXT("ChatsNone", "No chats yet. Each one is kept here once the AI has answered, on this computer only.")
                   : State() != EVibeState::Idle ? LOCTEXT("ChatsBusy", "It is still busy. Go back and stop it before you open or delete one.")
                                                  : LOCTEXT("ChatsHint", "Click one to go on with it. The AI then gets a short version of it with your next message.");
        });
        Page->SetContent(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().Padding(Side() + 4, 16, Side() + 4, 14)[Words(Hint, TAttribute<FSlateColor>::CreateLambda([this] { return FSlateColor(State() != EVibeState::Idle ? Amber : Green); }))] +
                         SVerticalBox::Slot().FillHeight(1).Padding(Side() + 4, 0, 10, 12)[SNew(SScrollBox).ScrollBarStyle(&BarStyle()).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot().Padding(0, 0, Side() - 6, 0)[Lines]]);
        FocusFirst();
    }

    void OpenChat(const FString &Id)
    {
        auto *Of = Agent();
        const bool bOther = Of && !Id.Equals(Of->GetChatId());
        if (!Of || (bOther && !Of->OpenChat(Id)))
            return; // busy: the page says so
        if (bOther)
            Say(LOCTEXT("ChatOpened", "Go on where you were: the AI gets a short version of this with your next message."));
        bStick = true;
        Refresh();
        ShowPage(true);
    }

    /** The first click asks. */
    void DeleteChat(const FString &Id)
    {
        if (!Doomed.Equals(Id))
        {
            Doomed = Id;
            return;
        }
        if (auto *Of = Agent(); Of && Of->DeleteChat(Id))
        {
            Doomed.Reset();
            Refresh();
        }
    }

    // --- Settings ------------------------------------------------------------------------------------------------------------

    void ShowPage(bool bToChat)
    {
        bChat = bToChat;
        bList = false;
        Doomed.Reset();
        if (bChat)
        {
            KeyBox.Reset(); // and what was typed in it
            Page->SetContent(Chat.ToSharedRef());
        }
        else
        {
            Draft = FVibeSettings::Get();
            Cap.Reset();
            Trouble = FText();
            Page->SetContent(MakeSettings());
        }
        FocusFirst();
    }

    TSharedRef<SEditableTextBox> Field(const FString &Value, const FText &Hint, TFunction<void(const FString &)> Typed)
    {
        return SNew(SEditableTextBox)
            .Style(&VibeUi::InputStyle())
            .Text(FText::FromString(Value))
            .HintText(Hint)
            .AllowContextMenu(false)
            .ClearKeyboardFocusOnCommit(false) // or Esc no longer reaches the window
            .OnTextChanged_Lambda([this, Typed](const FText &Now) {
                Trouble = FText();
                Typed(Now.ToString());
            })
            .OnTextCommitted(this, &SVibeWindow::OnFieldDone);
    }
    void OnFieldDone(const FText &, ETextCommit::Type Type)
    {
        if (Type == ETextCommit::OnEnter)
            SaveSettings();
    }

    /** Where the draft's key goes and whether there is one. Looked up on a change, not each frame. */
    void NoteKey()
    {
        const FString Origin = VibeKeys::OriginOf(Draft);
        bHasKey = !Origin.IsEmpty() && VibeKeys::Has(Origin);
        KeyNote = Origin.IsEmpty() ? LOCTEXT("KeyNoAddress", "Needs an address first: a key is only ever sent to its own.")
                                   : FText::Format(LOCTEXT("KeyNote", "Sent only to {0}. Kept as plain text on this computer, so don't share the file: {1}"), FText::FromString(Origin),
                                                   FText::FromString(FPaths::ConvertRelativePathToFull(VibeKeys::File())));
    }

    TSharedRef<SWidget> MakeSettings()
    {
        using namespace VibeUi;
        NoteKey();
        const EKind Kind = KindOf(Draft);
        const bool bClaude = Kind == EKind::Claude;
        const auto Lines = SNew(SVerticalBox);
        const auto Part = [&Lines](const FText &Name, const TSharedRef<SWidget> &Body) {
            Lines->AddSlot().AutoHeight().Padding(0, 16, 0, 6)[Words(Name, FSlateColor(Muted), 12)];
            Lines->AddSlot().AutoHeight()[Body];
        };
        const auto Choice = [this](const FText &Name, TFunction<void()> Pick, TFunction<bool()> IsPicked) {
            return Action(Name, Pick, TAttribute<FSlateColor>::CreateLambda([IsPicked] { return FSlateColor(IsPicked() ? ButtonGreen : ButtonDark); }));
        };
        const auto Provider = [this, Choice](const FText &Name, EKind Which) {
            return Choice(Name, [this, Which] {
                if (KindOf(Draft) == Which)
                    return;
                const FVibeSettings &Saved = FVibeSettings::Get();
                Draft.Provider = Which == EKind::Claude ? EVibeProvider::Anthropic : EVibeProvider::Other;
                if (Which != EKind::Claude)
                {
                    const bool bBack = Saved.Provider == EVibeProvider::Other && KindOf(Saved) == Which;
                    Draft.OtherUrl = bBack ? Saved.OtherUrl : Which == EKind::Ollama ? VibeFree::OllamaUrl : Which == EKind::Router ? VibeFree::RouterUrl : TEXT("");
                    Draft.OtherModel = bBack ? Saved.OtherModel : FString();
                    Draft.CapTokens = bBack ? Saved.CapTokens : Which == EKind::Ollama ? 1000000000 : FVibeSettings().CapTokens; // on this computer there is nothing to cap
                }
                Cap.Reset();
                Trouble = FText();
                Page->SetContent(MakeSettings());
                FocusFirst();
            }, [this, Which] { return KindOf(Draft) == Which; });
        };

        Lines->AddSlot().AutoHeight()[Words(
            Kind == EKind::Ollama   ? LOCTEXT("ByokOllama", "Free, and nothing leaves your computer: the AI runs on it, in an app called Ollama. It shares the graphics card with the game, so both may get slower. A small AI is also wrong more often.")
            : Kind == EKind::Router ? LOCTEXT("ByokRouter", "Free with a free key from openrouter.ai: 50 requests a day, and one question often takes 2 to 5. Whoever runs a free model may keep what you send and train on it.")
            : bClaude               ? LOCTEXT("ByokClaude", "Bring your own key. The game talks to Claude directly, and Anthropic bills you for what you use. Haiku is the cheap one: a simple question is usually under a cent.")
                                    : LOCTEXT("Byok", "Bring your own key. The game talks to the AI directly, and its provider bills you for what you use."),
            FSlateColor(Bright))];
        Part(LOCTEXT("Who", "WHO TO TALK TO"), SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(10., 10.)) + SWrapBox::Slot()[Provider(LOCTEXT("Claude", "Claude"), EKind::Claude)] +
                                                   SWrapBox::Slot()[Provider(LOCTEXT("Ollama", "Free: on this computer"), EKind::Ollama)] + SWrapBox::Slot()[Provider(LOCTEXT("Router", "Free: OpenRouter"), EKind::Router)] +
                                                   SWrapBox::Slot()[Provider(LOCTEXT("Other", "Another AI"), EKind::Other)]);
        if (bClaude)
        {
            const auto Models = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(10., 10.));
            for (const FString &Each : FVibeSettings::Models())
                Models->AddSlot()[Choice(FText::FromString(Each), [this, Each] { Draft.Model = Each; }, [this, Each] { return Draft.Model == Each; })];
            Part(LOCTEXT("Model", "MODEL: the first is the smartest, the last the cheapest"), Models);
        }
        else if (Kind != EKind::Other)
        {
            Part(LOCTEXT("FreeModel", "MODEL"), SAssignNew(FreeBox, SBox));
            FindFree();
        }
        else
        {
            Lines->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[Words(LOCTEXT("OtherWhat", "Anything that speaks the OpenAI chat format, such as LM Studio or llama.cpp on this computer. It needs a context of 16,000 tokens or more."), FSlateColor(Muted), 12)];
            Part(LOCTEXT("Url", "ADDRESS, up to and without /chat/completions"), Field(Draft.OtherUrl, INVTEXT("http://localhost:11434/v1"), [this](const FString &Now) {
                Draft.OtherUrl = Now.TrimStartAndEnd();
                NoteKey();
            }));
            Part(LOCTEXT("OtherModel", "MODEL, one that can use tools"), Field(Draft.OtherModel, LOCTEXT("OtherModelHint", "its name, as its provider writes it"), [this](const FString &Now) { Draft.OtherModel = Now; }));
        }

        const auto KeyField = SAssignNew(KeyBox, SEditableTextBox)
                 .Style(&InputStyle())
                 .IsPassword(true)
                 .AllowContextMenu(false)
                 .ClearKeyboardFocusOnCommit(false)
                 .HintText_Lambda([this] {
                     if (bPhone) // no room for more; where to get one is under it
                         return bHasKey ? LOCTEXT("KeySavedPhone", "\u2022\u2022\u2022\u2022\u2022\u2022  saved") : LOCTEXT("KeyPhone", "Paste your key (Ctrl+V)");
                     return bHasKey ? LOCTEXT("KeySaved", "\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022  saved. Paste another to replace it")
                            : Draft.Provider == EVibeProvider::Anthropic ? LOCTEXT("KeyClaude", "Paste your key here (Ctrl+V). Make one at platform.claude.com, scoped to one workspace")
                                                                         : LOCTEXT("KeyOther", "Paste its key here (Ctrl+V). An AI on this computer may need none");
                 })
                 .OnTextChanged_Lambda([this](const FText &Now) {
                     if (!Now.IsEmpty()) // not when saving empties it, which may be what the trouble is about
                         Trouble = FText();
                 })
                 .OnTextCommitted(this, &SVibeWindow::OnFieldDone);
        const auto Forget = SNew(SBox).Visibility_Lambda([this] {
                // UseKey works on the settings in use, so only while the draft goes to the same place.
                return bHasKey && VibeKeys::OriginOf(Draft) == VibeKeys::OriginOf(FVibeSettings::Get()) ? EVisibility::Visible : EVisibility::Collapsed;
            })[Action(LOCTEXT("Forget", "Forget key"), [this] {
                FString Why;
                if (auto *Of = Agent(); Of && !Of->UseKey(FString(), Why))
                    Trouble = FText::FromString(Why);
                NoteKey();
            })];
        const bool bKeyless = Kind == EKind::Ollama;
        if (!bKeyless)
            Part(LOCTEXT("Key", "API KEY"), SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1)[KeyField] + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 0, 0)[Forget]);
        if (Kind == EKind::Router)
            Lines->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Words(LOCTEXT("KeyRouter", "Make one at openrouter.ai/keys. No card is needed."), FSlateColor(Muted), 11)];
        if (bPhone && bClaude)
            Lines->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Words(LOCTEXT("KeyWhere", "Make one at platform.claude.com, scoped to one workspace."), FSlateColor(Muted), 11)];
        if (!bKeyless)
            Lines->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Words(TAttribute<FText>::CreateLambda([this] { return KeyNote; }), FSlateColor(Muted), 11)];

        if (!bKeyless)
            Part(bClaude ? LOCTEXT("CapUsd", "STOP AND ASK ME AFTER SPENDING THIS MUCH, IN US DOLLARS (until the game closes; an estimate)") : LOCTEXT("CapTokens", "STOP AND ASK ME AFTER THIS MANY TOKENS (until the game closes)"),
             SNew(SBox).WidthOverride(240).HAlign(HAlign_Fill)[Field(bClaude ? FString::Printf(TEXT("%.2f"), Draft.CapUsd) : FString::Printf(TEXT("%lld"), Draft.CapTokens), FText(), [this](const FString &Now) { Cap = Now; })]);
        Lines->AddSlot().AutoHeight().Padding(0, 20, 0, 0)[Panel(Panel(Words(VibeWindowParts::Privacy()), FSlateColor(Glass), FMargin(16, 2)), FSlateColor(Edge), FMargin(6, 0, 0, 0))];
        Lines->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 16, 0, 0)[Action(bPhone ? LOCTEXT("AskAgainPhone", "Ask before every change again") : LOCTEXT("AskAgain", "Ask before every change again (forgets Always and YOLO mode)"), [this] {
            if (auto *Of = Agent())
                Of->SetYolo(false);
        })];

        return SNew(SVerticalBox) + SVerticalBox::Slot().FillHeight(1).Padding(Side() + 4, 16, 10, 0)[SNew(SScrollBox).ScrollBarStyle(&BarStyle()).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot().Padding(0, 0, Side() - 6, 12)[Lines]] +
               SVerticalBox::Slot().AutoHeight().Padding(Side() + 4, 12, Side() + 4, 18)
                   [SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Action(LOCTEXT("Save", "Save and vibe"), [this] { SaveSettings(); }, FSlateColor(ButtonGreen))] +
                    SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(16, 0, 0, 0)
                        [Words(TAttribute<FText>::CreateLambda([this] { return Trouble.IsEmpty() ? LOCTEXT("Unofficial", "Unofficial: not affiliated with Coffee Stain or Anthropic.") : Trouble; }),
                               TAttribute<FSlateColor>::CreateLambda([this] { return FSlateColor(Trouble.IsEmpty() ? Muted : Red); }), 12)]];
    }

    /** The choices of the page. Only Claude and the rest differ in how they are spoken to. */
    enum class EKind : uint8
    {
        Claude,
        Ollama,
        Router,
        Other
    };
    static EKind KindOf(const FVibeSettings &Settings)
    {
        return Settings.Provider == EVibeProvider::Anthropic ? EKind::Claude : Settings.OtherUrl.Equals(VibeFree::OllamaUrl) ? EKind::Ollama : Settings.OtherUrl.Equals(VibeFree::RouterUrl) ? EKind::Router : EKind::Other;
    }

    /** Fills FreeBox: asks what there is, then shows it to pick from. */
    void FindFree()
    {
        ShowFree(LOCTEXT("FreeLooking", "Looking..."), {});
        const FString Url = Draft.OtherUrl;
        VibeFree::List(Url, [Weak = TWeakPtr<SVibeWindow>(SharedThis(this)), Url](TArray<FString> Models, FString Error) {
            const TSharedPtr<SVibeWindow> Self = Weak.Pin();
            if (!Self || Self->bChat || !Self->Draft.OtherUrl.Equals(Url))
                return;
            const bool bOllama = KindOf(Self->Draft) == EKind::Ollama;
            // One is picked already, so a key is all that is left to do. Free models also come and go.
            if (Models.Num() && !Models.Contains(Self->Draft.OtherModel))
            {
                if (bOllama)
                    Self->Ready(Models[0]);
                else
                    Self->Draft.OtherModel = Models.Contains(VibeFree::RouterFirst) ? FString(VibeFree::RouterFirst) : Models[0];
            }
            Self->ShowFree(Models.Num()       ? FText()
                           : Error.IsEmpty()  ? (bOllama ? LOCTEXT("OllamaEmpty", "Ollama is running, but has no model yet. Download one here.") : LOCTEXT("RouterEmpty", "It has no free model that can use tools right now."))
                           : bOllama          ? LOCTEXT("OllamaNone", "Ollama isn't running on this computer. Get it from ollama.com, start it, then press Look again.")
                                              : LOCTEXT("RouterNone", "openrouter.ai can't be reached. Are you online?"),
                           Models, Error.IsEmpty());
        });
    }

    void ShowFree(const FText &Says, const TArray<FString> &Models, bool bThere = false)
    {
        using namespace VibeUi;
        const auto Picks = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(10., 10.));
        const bool bOllama = KindOf(Draft) == EKind::Ollama;
        for (int32 Index = 0; Index < FMath::Min(Models.Num(), 24); ++Index)
        {
            const FString Id = Models[Index];
            FString Label = Id;
            Label.RemoveFromEnd(bOllama ? VibeFree::Suffix : TEXT(":free"));
            Picks->AddSlot()[Action(FText::FromString(Label), [this, Id, Models] {
                Trouble = FText();
                if (KindOf(Draft) == EKind::Router)
                    Draft.OtherModel = Id;
                else
                    Ready(Id);
            }, TAttribute<FSlateColor>::CreateLambda([this, Id] { return FSlateColor(Draft.OtherModel.Equals(Id) || Draft.OtherModel.Equals(Id + VibeFree::Suffix) ? ButtonGreen : ButtonDark); }))];
        }
        if (bOllama && bThere && !Models.ContainsByPredicate([](const FString &Id) { return Id.StartsWith(VibeFree::Suggested); }))
            Picks->AddSlot()[Action(FText::Format(LOCTEXT("Download", "Download {0} (3.3 GB)"), FText::FromString(VibeFree::Suggested)), [this] {
                ShowFree(LOCTEXT("Downloading", "Downloading 3.3 GB. That takes a while: close this and play on, or wait here."), {});
                VibeFree::Download(VibeFree::Ollama, VibeFree::Suggested, [Weak = TWeakPtr<SVibeWindow>(SharedThis(this))](FString Error) {
                    const TSharedPtr<SVibeWindow> Self = Weak.Pin();
                    if (!Self || Self->bChat || KindOf(Self->Draft) != EKind::Ollama)
                        return;
                    Self->Trouble = FText::FromString(Error);
                    Self->FindFree();
                    if (Error.IsEmpty())
                        Self->Ready(VibeFree::Suggested);
                });
            }, FSlateColor(ButtonGreen))];
        Picks->AddSlot()[Action(LOCTEXT("LookAgain", "Look again"), [this] { FindFree(); }, FSlateColor(ButtonDark))];
        FreeBox->SetContent(SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, Says.IsEmpty() ? 0 : 10)[Words(Says, FSlateColor(Amber))] + SVerticalBox::Slot().AutoHeight()[Picks]);
    }

    /** Uses an Ollama model, after giving it room for our tools. */
    void Ready(const FString &Model)
    {
        VibeFree::Widen(VibeFree::Ollama, Model, [Weak = TWeakPtr<SVibeWindow>(SharedThis(this))](FString Made, FString Error) {
            const TSharedPtr<SVibeWindow> Self = Weak.Pin();
            if (!Self || KindOf(Self->Draft) != EKind::Ollama)
                return;
            Self->Trouble = FText::FromString(Error);
            if (Error.IsEmpty())
                Self->Draft.OtherModel = Made;
        });
    }

    void SaveSettings()
    {
        auto *Of = Agent();
        if (!Of)
            return;
        const bool bClaude = Draft.Provider == EVibeProvider::Anthropic;
        if (double Amount = 0.; Cap.IsSet())
        {
            if (!VibeText::Number(*Cap, !bClaude, bClaude ? .01 : 1000., bClaude ? 1000. : 1e9, Amount))
            {
                Trouble = bClaude ? LOCTEXT("BadUsd", "The limit has to be an amount from 0.01 to 1000 dollars.") : LOCTEXT("BadTokens", "The limit has to be a whole number, from 1,000 to 1,000,000,000 tokens.");
                return;
            }
            if (bClaude)
                Draft.CapUsd = Amount;
            else
                Draft.CapTokens = int64(Amount);
        }
        FString Origin, Why;
        if (!bClaude && !VibeKeys::Origin(Draft.OtherUrl, Origin, Why))
        {
            Trouble = FText::FromString(Why);
            return;
        }
        if (!bClaude && Draft.OtherModel.TrimStartAndEnd().IsEmpty())
        {
            Trouble = KindOf(Draft) == EKind::Other ? LOCTEXT("NoModel", "Which model? Type its name.") : LOCTEXT("NoFreeModel", "Pick a model first.");
            return;
        }
        Draft.bToldPrivacy = true; // it is on this page
        if (!Of->UseSettings(Draft))
        {
            Trouble = LOCTEXT("SaveBusy", "It is still busy. Go back and stop it first.");
            return;
        }
        // Only now, as the key is saved for the address in use.
        const FString Key = KeyBox->GetText().ToString().TrimStartAndEnd();
        const bool bKept = Key.IsEmpty() || Of->UseKey(Key, Why);
        KeyBox->SetText(FText::GetEmpty());
        NoteKey();
        if (!bKept)
            Trouble = FText::FromString(Why);
        else if (Of->NeedsKey())
            Trouble = LOCTEXT("NoKey", "It needs a key.");
        else
        {
            ShowPage(true);
            Refresh();
        }
    }

    TWeakObjectPtr<UVibeWindow> Window;
    bool bPhone = false;
    TSharedPtr<SBox> Page, Question, FreeBox;
    TSharedPtr<SWidget> Chat; // kept while the settings show, with what is typed in it
    TSharedPtr<SScrollBox> Scroll;
    TSharedPtr<SVerticalBox> List;
    TSharedPtr<SMultiLineEditableTextBox> Input;
    TArray<FRow> Rows; // one for each of the agent's entries
    bool bChat = true, bList = false; // neither: the settings
    FString ShownChat;                // whose Rows they are
    FString Listed;                   // the Stamp of the list on screen
    FString Doomed;                   // the chat whose Delete was clicked once
    bool bStick = true; // to the newest, until the player scrolls up
    bool bTyped = false;
    int32 Frames = 0;
    TOptional<double> BusySince;
    /** The question on screen. */
    TOptional<FVibeApproval> Asked;
    double AskedAt = 0.;
    FText Note;
    double NoteUntil = 0.;
    // Settings, until they are saved
    FVibeSettings Draft;
    TOptional<FString> Cap; // as typed
    TSharedPtr<SEditableTextBox> KeyBox;
    FText KeyNote, Trouble;
    bool bHasKey = false;
};

// --- The game's side of it --------------------------------------------------------------------------------------------------

UVibeWindow::UVibeWindow(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer)
{
    mSupportsCaching = false;
    mSupportsStacking = false;
    SetIsFocusable(true);
    mUseKeyboard = true;
    mUseMouse = true;
    mCaptureInput = true;
    mDisablePlayerActions = true;
    mDisableBuildGunActions = true;
    mDisablePlayerEquipmentManagement = true;
    mFlushMouseKeysOnOpen = true;
    mDesiredHorizontalAlignment = HAlign_Fill;
    mDesiredVerticalAlignment = VAlign_Fill;
    mDesiredAlignmentSize = FSlateChildSize(ESlateSizeRule::Fill);
}

TSharedRef<SWidget> UVibeWindow::RebuildWidget()
{
    using namespace VibeWindowParts;
    SAssignNew(Content, SVibeWindow, this);
    // Shrunk to fit a small screen or a large interface scale.
    const auto Fitted = SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
        [SNew(SBox).WidthOverride(bPhone ? PhoneWidth : WindowWidth).HeightOverride(bPhone ? PhoneHeight : WindowHeight)[Content.ToSharedRef()]];
    if (bPhone)
    {
        // Within the right two fifths, so what the player points at stays in sight on any screen. The panel can't be seen, but takes the clicks beside the phone.
        SAssignNew(ContentRoot, SBox)[SNew(SOverlay) + SOverlay::Slot()[VibeUi::Panel(SNullWidget::NullWidget, FSlateColor(FLinearColor::Transparent))] +
                                      SOverlay::Slot()[SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(3) +
                                                       SHorizontalBox::Slot().FillWidth(2).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(0, 24, 40, 24)[Fitted]]];
        return ContentRoot.ToSharedRef();
    }
    // Little shade behind it: a plan's holograms are out there.
    SAssignNew(ContentRoot, SBox)[SNew(SOverlay) + SOverlay::Slot()[VibeUi::Panel(SNullWidget::NullWidget, FSlateColor(FLinearColor(0.f, 0.f, 0.f, .3f)))] +
                                  SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(24)
                                      [Fitted]];
    return ContentRoot.ToSharedRef();
}

void UVibeWindow::NativeConstruct()
{
    Super::NativeConstruct();
    SetAllNavigationRules(EUINavigationRule::Wrap, NAME_None); // Tab stays in the window
    SetKeyboardFocus(); // SVibeWindow::Tick passes it on to the input
    if (auto *Agent = UVibeAgent::Get(this); Agent && !Changed.IsValid())
        Changed = Agent->OnChanged.AddWeakLambda(this, [this] {
            if (Content)
                Content->Refresh();
        });
    if (auto *Agent = UVibeAgent::Get(this))
        Agent->DropBlueprint();
    GetWorld()->GetTimerManager().SetTimer(Blueprints, FTimerDelegate::CreateWeakLambda(this, [this] {
                                               auto *Agent = UVibeAgent::Get(this);
                                               const FString Name = Agent && !bClosing ? Agent->TakeBlueprint() : FString();
                                               if (Name.IsEmpty())
                                                   return;
                                               auto *Player = Cast<AFGPlayerController>(GetOwningPlayer());
                                               Close();
                                               VibeBuild::HandOver(Player, Name);
                                           }),
                                           .25f, true);
}

void UVibeWindow::NativeDestruct()
{
    if (auto *Agent = UVibeAgent::Get(this))
        Agent->OnChanged.Remove(Changed);
    Changed.Reset();
    if (const UWorld *World = GetWorld())
        World->GetTimerManager().ClearTimer(Blueprints);
    Super::NativeDestruct();
}

// As our other mods close their windows: PopWidget is the teardown the game itself uses.
FReply UVibeWindow::Close()
{
    if (bClosing)
        return FReply::Handled();
    bClosing = true;
    if (auto *Player = GetOwningPlayer())
        if (auto *HUD = Cast<AFGHUD>(Player->GetHUD()))
            if (auto *GameUI = HUD->GetGameUI())
                GameUI->PopWidget(this);
    SetVisibility(ESlateVisibility::Collapsed);
    if (ContentRoot)
        ContentRoot->SetContent(SNullWidget::NullWidget);
    RemoveFromParent();
    return FReply::Handled();
}

FReply UVibeWindow::NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Key)
{
    // Preview runs before a text field can swallow Escape. The Use key doesn't close this window: here it is a letter.
    if (Key.GetKey() == EKeys::Escape)
        return Close();
    if (Content && !bClosing && Content->TakeKey(Key))
        return FReply::Handled();
    if (Key.GetKey() == EKeys::Tab) // the game leaves it out of its menus
        return FReply::Handled().SetNavigation(Key.IsShiftDown() ? EUINavigation::Previous : EUINavigation::Next, ENavigationGenesis::Keyboard);
    return Super::NativeOnPreviewKeyDown(Geometry, Key);
}

FReply UVibeWindow::NativeOnKeyDown(const FGeometry &Geometry, const FKeyEvent &Key)
{
    if (Key.GetKey() == EKeys::Escape)
        return Close();
    // Nothing that is left over may reach the game behind the window.
    return FReply::Handled();
}

void UVibeWindow::OnEscapePressed_Implementation() { Close(); }

void UVibeWindow::ReleaseSlateResources(bool ReleaseChildren)
{
    Super::ReleaseSlateResources(ReleaseChildren);
    ContentRoot.Reset();
    Content.Reset();
}

#undef LOCTEXT_NAMESPACE
