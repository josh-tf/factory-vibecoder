// look: what the player sees, as a JPEG. It runs on the player's own machine.
#include "Async/Async.h"
#include "Buildables/FGBuildable.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "FGCharacterPlayer.h"
#include "FGPlayerController.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Modules/ModuleManager.h"
#include "UnrealClient.h"
#include "VibeTools.h"

namespace VibeToolsLook
{
constexpr int32 LongSide = 1280, Quality = 80;
constexpr float FrameSeconds = 5.f; // a minimised game draws nothing
constexpr int32 SettleFrames = 3; // without the hands: what was behind them is a smear in the first, as frames are blended with those before

/** Where the picture was taken, which way it looks, and what is in the middle. */
FString Where(const FVibeCaller &Caller)
{
    FVector Eye;
    FRotator Look;
    Caller.Player->GetPlayerViewPoint(Eye, Look);
    const TCHAR *const Winds[] = {TEXT("north"), TEXT("north-east"), TEXT("east"), TEXT("south-east"), TEXT("south"), TEXT("south-west"), TEXT("west"), TEXT("north-west")};
    const double Heading = FRotator::ClampAxis(Look.Yaw + 90.); // yaw 0 is +X, which is east on the map
    FString Out = FString::Printf(TEXT("What the player sees now. The camera is at x %.1f, y %.1f, z %.1f (metres; x is east, y is south, z is up), facing %s (%.0f degrees on the compass), %.0f degrees %s."),
                                  Eye.X / 100., Eye.Y / 100., Eye.Z / 100., Winds[FMath::RoundToInt32(Heading / 45.) % 8], Heading, FMath::Abs(FRotator::NormalizeAxis(Look.Pitch)),
                                  FRotator::NormalizeAxis(Look.Pitch) < 0. ? TEXT("down") : TEXT("up"));
    FHitResult Hit;
    FCollisionQueryParams Ignore;
    Ignore.AddIgnoredActor(Caller.Player->GetPawn());
    Ignore.AddIgnoredActor(Caller.Character());
    if (Caller.World->LineTraceSingleByChannel(Hit, Eye, Eye + Look.Vector() * 50000., ECC_Visibility, Ignore))
    {
        const auto *Building = Cast<AFGBuildable>(Hit.GetActor());
        Out += FString::Printf(TEXT(" In the middle of the picture, %.1f m away, is %s at x %.1f, y %.1f, z %.1f."), Hit.Distance / 100.,
                               Building ? *FString::Printf(TEXT("a building (%s)"), *Building->mDisplayName.ToString()) : TEXT("a point"), Hit.ImpactPoint.X / 100., Hit.ImpactPoint.Y / 100.,
                               Hit.ImpactPoint.Z / 100.);
    }
    return Out;
}

/** One call: the frame or the clock ends it, whichever is first. */
struct FShot
{
    FVibeCaller Caller;
    FVibeDone Done;
    FDelegateHandle Frame;
    FTSTicker::FDelegateHandle Clock;
    int32 Frames = 0;
    TArray<TWeakObjectPtr<AActor>> Hidden;

    /** In first person, the player's hands and all they hold and wear, from this player's camera only: the engine's own list for that, which the
     *  game's showing and hiding of equipment doesn't touch. */
    void HideHands()
    {
        AFGCharacterPlayer *Character = Caller.Character();
        if (!Character || !Character->IsFirstPerson())
            return;
        TArray<AActor *> Actors;
        Character->GetAttachedActors(Actors, true, true);
        Actors.Add(Character);
        for (AActor *Actor : Actors)
            if (!Caller.Player->HiddenActors.Contains(Actor))
            {
                Caller.Player->HiddenActors.Add(Actor);
                Hidden.Add(Actor);
            }
    }
    /** However it ended, they are back. */
    ~FShot()
    {
        if (AFGPlayerController *Player = Caller.Player.Get())
            for (const TWeakObjectPtr<AActor> &Actor : Hidden)
                Player->HiddenActors.Remove(Actor.Get());
    }
};

void Compress(TArray<FColor> &&Pixels, FIntPoint Size, FString &&Text, FVibeDone &&Done)
{
    auto &Wrapper = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper")); // on the game thread
    AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [&Wrapper, Pixels = MoveTemp(Pixels), Size, Text = MoveTemp(Text), Done = MoveTemp(Done)]() mutable {
        for (FColor &Pixel : Pixels)
            Pixel.A = 255;
        const FImageView Full(Pixels.GetData(), Size.X, Size.Y);
        const double Scale = FMath::Min(1., double(LongSide) / Size.GetMax());
        FImage Small;
        FImageCore::ResizeImageAllocDest(Full, Small, FMath::Max(1, FMath::RoundToInt32(Size.X * Scale)), FMath::Max(1, FMath::RoundToInt32(Size.Y * Scale)));
        TArray64<uint8> File;
        FVibeToolResult Result = FVibeToolResult::Error(TEXT("The picture could not be made into a JPEG."));
        if (Wrapper.CompressImage(File, EImageFormat::JPEG, Small, Quality) && File.Num() > 0)
        {
            Result = FVibeToolResult::Ok(MoveTemp(Text));
            Result.Jpeg.Append(File.GetData(), int32(File.Num()));
        }
        AsyncTask(ENamedThreads::GameThread, [Result = MoveTemp(Result), Done = MoveTemp(Done)]() mutable { Done(MoveTemp(Result)); });
    });
}

void Run(const FVibeCaller &Caller, const TSharedRef<FJsonObject> &, FVibeDone Done)
{
    const UGameViewportClient *Client = GEngine ? GEngine->GameViewport.Get() : nullptr;
    if (IsRunningDedicatedServer() || !Client || !Client->Viewport || !Caller.World.IsValid() || !Caller.Player.IsValid())
        return Done(FVibeToolResult::Error(TEXT("There is no screen to look at here.")));
    const TSharedRef<FShot> Shot = MakeShared<FShot>();
    Shot->Caller = Caller;
    Shot->Done = MoveTemp(Done);
    Shot->HideHands();
    Shot->Clock = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Shot](float) {
        const TSharedRef<FShot> Held = Shot;
        UGameViewportClient::OnViewportRendered().Remove(Held->Frame);
        Held->Done(FVibeToolResult::Error(TEXT("The game drew no picture in time. Its window may be minimised.")));
        return false;
    }), FrameSeconds);
    // Right after the game drew the world and before Slate draws the windows and the HUD over it: no UI, and nobody else's screenshot is disturbed.
    Shot->Frame = UGameViewportClient::OnViewportRendered().AddLambda([Shot](FViewport *Viewport) {
        const TSharedRef<FShot> Held = Shot; // removing the delegate frees what this lambda holds
        if (!Viewport || !GEngine || !GEngine->GameViewport || Viewport != GEngine->GameViewport->Viewport)
            return;
        if (++Held->Frames < SettleFrames && !Held->Hidden.IsEmpty())
            return;
        UGameViewportClient::OnViewportRendered().Remove(Held->Frame);
        FTSTicker::GetCoreTicker().RemoveTicker(Held->Clock);
        if (!Held->Caller.World.IsValid() || !Held->Caller.Player.IsValid())
            return Held->Done(FVibeToolResult::Error(TEXT("The player has left the world.")));
        const FIntPoint Size = Viewport->GetRenderTargetTextureSizeXY();
        TArray<FColor> Pixels;
        // ponytail: with HDR output on, the numbers read here are still encoded for the display, so the picture looks flat. Decode them if anyone minds.
        if (Size.GetMin() <= 0 || !GetViewportScreenShot(Viewport, Pixels, FIntRect(FIntPoint::ZeroValue, Size)) || Pixels.Num() != Size.X * Size.Y)
            return Held->Done(FVibeToolResult::Error(TEXT("The picture could not be read from the graphics card.")));
        Compress(MoveTemp(Pixels), Size, Where(Held->Caller), MoveTemp(Held->Done));
    });
}

FVibeTool Tool()
{
    FVibeTool Out;
    Out.Name = TEXT("look");
    Out.Description = TEXT("Takes a picture of what the player sees right now, without windows, HUD or their own hands, and says where the camera is, which way it faces and what is in the middle. ")
                      TEXT("Use it when the player says \"this\", \"here\" or \"look\", or asks about looks, layout or terrain. For numbers, names and ids use machines or nearby instead: ")
                      TEXT("they are exact, and pictures cost more. It can't turn the camera; ask the player to look somewhere else.");
    Out.InputSchema = TEXT(R"({"type":"object","additionalProperties":false,"properties":{}})");
    Out.bLocal = true;
    Out.Run = Run;
    return Out;
}
} // namespace VibeToolsLook
