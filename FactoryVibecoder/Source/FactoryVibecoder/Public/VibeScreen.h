#pragma once
// The terminal's CRT in the world. Window part (Private/VibeScreen.cpp).
#include "Components/WidgetComponent.h"
#include "CoreMinimal.h"
#include "VibeScreen.generated.h"

/** Shows the end of the local player's own chat, or an idle screen; dark without power. Slate drawn to a texture, only on change and only while the
 *  local player is near and in front of it (Hypermonitors' display works the same way).
 *  Made at runtime on clients, never in a constructor, or holograms would copy it. */
UCLASS()
class FACTORYVIBECODER_API UVibeScreen : public UWidgetComponent
{
    GENERATED_BODY()
  public:
    UVibeScreen(const FObjectInitializer &ObjectInitializer);
    /** Null on a dedicated server. Relative to Owner's root: At is the middle of the glass, and the face looks along Look's forward (+X). */
    static UVibeScreen *Make(AActor *Owner, const FVector &At, const FRotator &Look, const FVector2D &SizeCm);
    /** The terminal calls this when its power comes or goes, and once after Make. */
    void SetOn(bool bNow);
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

  protected:
    virtual void DrawWidgetToRenderTarget(float DeltaTime) override;
    virtual void UpdateRenderTarget(FIntPoint DesiredRenderTargetSize) override;

  private:
    /** Each 0.5 s: near or far. */
    void Check();
    void Redraw();
    bool bOn = false, bNear = false, bDirty = false;
    FTimerHandle Timer;
    FDelegateHandle Changed; // UVibeAgent::OnChanged
    /** Stays the same widget while its content changes, or the engine would draw it off screen too. */
    TSharedPtr<class SBox> Content;
};
