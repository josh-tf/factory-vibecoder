#pragma once
// The window that Use opens on a terminal. Window part (Private/VibeWidget*.cpp).
#include "CoreMinimal.h"
#include "UI/FGInteractWidget.h"
#include "VibeWidget.generated.h"

/** mInteractObject is the AVibeTerminal, or the AVibePhone (UVibePhoneWindow). Shows UVibeAgent, and keeps nothing itself: closing it changes nothing about the chat. */
UCLASS()
class FACTORYVIBECODER_API UVibeWindow : public UFGInteractWidget
{
    GENERATED_BODY()
  public:
    UVibeWindow(const FObjectInitializer &ObjectInitializer);
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry &Geometry, const FKeyEvent &Key) override;
    virtual FReply NativeOnKeyDown(const FGeometry &Geometry, const FKeyEvent &Key) override;
    virtual void OnEscapePressed_Implementation() override;
    virtual void ReleaseSlateResources(bool ReleaseChildren) override;
    /** Takes it off the screen, as the game itself does. */
    FReply Close();
    bool IsPhone() const { return bPhone; }

  protected:
    /** A phone at the right of the screen, with the view beside it left free, and no need of power. */
    bool bPhone = false;

  private:
    /** Stays while its content changes. */
    TSharedPtr<class SBox> ContentRoot;
    /** Everything in it, private to VibeWidget.cpp. */
    TSharedPtr<class SVibeWindow> Content;
    FDelegateHandle Changed; // UVibeAgent::OnChanged
    FTimerHandle Blueprints; // looks for one to hand over
    bool bClosing = false;
};

/** The same window as an app on the Vibe Phone. */
UCLASS()
class FACTORYVIBECODER_API UVibePhoneWindow : public UVibeWindow
{
    GENERATED_BODY()
  public:
    UVibePhoneWindow(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer) { bPhone = true; }
};
