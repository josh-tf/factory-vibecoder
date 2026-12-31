// The CRT: the end of the player's own chat, or something to look at while there is none. Hypermonitors' display, with one face.
#include "VibeScreen.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "FGInputLibrary.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "TimerManager.h"
#include "VibeAgent.h"
#include "VibeStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"

/** Dark lines across, as on an old tube. */
class SVibeScanlines : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(SVibeScanlines) {}
    SLATE_END_ARGS()
    void Construct(const FArguments &) {}
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
    virtual int32 OnPaint(const FPaintArgs &, const FGeometry &Geometry, const FSlateRect &, FSlateWindowElementList &Out, int32 Layer, const FWidgetStyle &, bool) const override
    {
        const FVector2f Size = Geometry.GetLocalSize();
        const FSlateBrush *Brush = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
        for (float Y = 5.f; Y < Size.Y; Y += 8.f)
            FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(Size.X, 3.f), FSlateLayoutTransform(FVector2f(0.f, Y))), Brush, ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, .3f));
        return Layer;
    }
};

UVibeScreen::UVibeScreen(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer)
{
    // No tick but the one that draws a requested change.
    bManuallyRedraw = true;
    TickMode = ETickMode::Disabled;
    BlendMode = EWidgetBlendMode::Opaque;
    CastShadow = false;
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
}

UVibeScreen *UVibeScreen::Make(AActor *Owner, const FVector &At, const FRotator &Look, const FVector2D &SizeCm)
{
    UWorld *World = Owner ? Owner->GetWorld() : nullptr;
    if (!World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer || !Owner->GetRootComponent())
        return nullptr;
    auto *Screen = NewObject<UVibeScreen>(Owner, NAME_None, RF_Transient);
    Screen->SetupAttachment(Owner->GetRootComponent());
    Screen->SetRelativeLocationAndRotation(At, Look); // a widget component's front is +X
    Screen->SetRelativeScale3D(FVector(1. / VibeCrt::PixelsPerCm));
    Screen->SetDrawSize(SizeCm * VibeCrt::PixelsPerCm);
    // Registered once it is on and the player is near.
    World->GetTimerManager().SetTimer(Screen->Timer, Screen, &UVibeScreen::Check, VibeCrt::CheckSeconds, true, FMath::FRandRange(.01f, VibeCrt::CheckSeconds));
    return Screen;
}

void UVibeScreen::SetOn(bool bNow)
{
    bOn = bNow;
    Check();
}

void UVibeScreen::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    if (UWorld *World = GetWorld())
        World->GetTimerManager().ClearTimer(Timer);
    if (Changed.IsValid())
        if (auto *Agent = UVibeAgent::Get(this))
            Agent->OnChanged.Remove(Changed);
    Changed.Reset();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
    Content.Reset();
}

void UVibeScreen::Check()
{
    const AActor *On = GetOwner();
    const UWorld *World = On ? On->GetWorld() : nullptr;
    if (!World || !On->HasActorBegunPlay()) // not begun, or being removed
        return;
    const APlayerController *Player = GEngine->GetFirstLocalPlayerController(World);
    if (!Player)
        return;
    FVector Eye;
    FRotator Facing;
    Player->GetPlayerViewPoint(Eye, Facing);
    // From the owner: an unregistered component has no world transform of its own.
    const FTransform &Root = On->GetActorTransform();
    const FVector To = Eye - Root.TransformPosition(GetRelativeLocation());
    const double InFront = To | Root.TransformVectorNoScale(GetRelativeRotation().Vector());
    // A little slack once shown, so standing on the edge doesn't switch it on and off.
    const bool bNow = bOn && !On->IsHidden() && To.SizeSquared() < FMath::Square(VibeCrt::Range * (bNear ? 1.1 : 1.)) && InFront > (bNear ? -20. : 0.);
    if (bNow == bNear)
    {
        // At most every half second, however fast the words come.
        if (bNear && (bDirty || To.SizeSquared() < FMath::Square(VibeCrt::LivelyRange)))
            Redraw();
        return;
    }
    bNear = bNow;
    auto *Agent = UVibeAgent::Get(this);
    if (bNear)
    {
        if (Agent)
            Changed = Agent->OnChanged.AddWeakLambda(this, [this] { bDirty = true; });
        if (!Content)
            Content = SNew(SBox);
        RegisterComponent();
        SetSlateWidget(Content);
        Redraw();
        return;
    }
    // Off, the glass of the model is what shows.
    if (Agent)
        Agent->OnChanged.Remove(Changed);
    Changed.Reset();
    UnregisterComponent();
    ReleaseResources();
    if (RenderTarget)
        RenderTarget->ReleaseResource(); // now, not at some later garbage collection
    RenderTarget = nullptr;
    MaterialInstance = nullptr;
    Content->SetContent(SNullWidget::NullWidget);
}

void UVibeScreen::Redraw()
{
    bDirty = true;
    RequestRenderUpdate();
}

void UVibeScreen::DrawWidgetToRenderTarget(float DeltaTime)
{
    if (bDirty && Content)
    {
        bDirty = false;
        const auto *Agent = UVibeAgent::Get(this);
        const double Now = FPlatformTime::Seconds();
        TArray<VibeCrt::FRow> Shown;
        if (Agent && (Agent->GetEntries().Num() || Agent->GetState() != EVibeState::Idle))
            Shown = VibeCrt::Chat(Agent->GetEntries(), Agent->GetState(), Now);
        else
        {
            APlayerController *Player = GEngine->GetFirstLocalPlayerController(GetWorld());
            const FText Key = Player ? UFGInputLibrary::GetInputActionNameAsText(Player, FName(TEXT("PlayerActions_Use"))) : FText();
            Shown = VibeCrt::Idle(Key.IsEmpty() ? TEXT("E") : Key.ToString().Left(8), Agent && Agent->NeedsKey(), Now);
        }
        const auto Lines = SNew(SVerticalBox);
        for (const VibeCrt::FRow &Row : Shown)
            Lines->AddSlot().AutoHeight()[VibeUi::Words(FText::FromString(Row.Text.IsEmpty() ? TEXT(" ") : Row.Text), FSlateColor(Row.Color), VibeCrt::FontSize, false)];
        Content->SetContent(SNew(SOverlay) + SOverlay::Slot()[VibeUi::Panel(Lines, FSlateColor(VibeUi::Glass), FMargin(50, 56, 40, 40))] + SOverlay::Slot()[SNew(SVibeScanlines)]);
    }
    Super::DrawWidgetToRenderTarget(DeltaTime);
    if (RenderTarget)
        RenderTarget->UpdateResourceImmediate(false); // makes its mips
}

void UVibeScreen::UpdateRenderTarget(FIntPoint DesiredRenderTargetSize)
{
    // The engine's target has no mips, so small text shimmers from a few metres on. Ours, still without a size, gets it from Super.
    const bool bNew = !RenderTarget;
    if (bNew)
    {
        RenderTarget = NewObject<UTextureRenderTarget2D>(this);
        RenderTarget->bAutoGenerateMips = true;
        RenderTarget->Filter = TF_Trilinear;
        RenderTarget->ClearColor = FLinearColor::Transparent; // differs from the one it needs, so Super passes that on to the material
    }
    Super::UpdateRenderTarget(DesiredRenderTargetSize);
    if (bNew)
        UpdateMaterialInstanceParameters();
}
