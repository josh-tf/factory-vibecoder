// The phone's checks: the item, its recipe and unlock, and that it goes in the hand. What it looks like and its window are for a look in the game.
#include "Components/StaticMeshComponent.h"
#include "FGInventoryComponentEquipment.h"
#include "VibePhone.h"

void SelfTestPhone(const TSharedRef<FVibeSelfTest> &Test, TFunction<void()> Next)
{
    UWorld *World = Test->World;
    AFGCharacterPlayer *Character = Test->Character;
    const TSubclassOf<UFGRecipe> Recipe = UVibePhoneRecipe::StaticClass();
    const TSubclassOf<UFGItemDescriptor> Item = UVibePhoneDescriptor::StaticClass();

    // The recipe
    auto *Recipes = AFGRecipeManager::Get(World);
    Test->Check(Recipes->IsRecipeAvailable(Recipe), TEXT("the phone is unlocked"));
    Recipes->RemoveAvailableRecipes({Recipe});
    const bool bGone = !Recipes->IsRecipeAvailable(Recipe);
    UVibeSchematic::AddMissing(World);
    Test->Check(bGone && Recipes->IsRecipeAvailable(Recipe), TEXT("and in a save that had the schematic without it"));
    const TArray<FItemAmount> Cost = UFGRecipe::GetIngredients(World, Recipe);
    bool bKept = Cost.Num() == 2;
    for (const FItemAmount &Each : Cost)
        bKept &= Each.ItemClass && Each.ItemClass->IsRooted() && Each.Amount > 0;
    Test->Check(bKept, TEXT("its cost is there and stays loaded"));
    UClass *Workshop = LoadClass<UObject>(nullptr, TEXT("/Game/FactoryGame/Buildable/-Shared/WorkBench/BP_WorkshopComponent.BP_WorkshopComponent_C"));
    Test->Check(Workshop && UFGRecipe::GetProducedIn(Recipe).Contains(Workshop), TEXT("it is made at the Equipment Workshop"));

    // The item
    Test->Check(UFGEquipmentDescriptor::GetEquipmentClass(Item) == AVibePhone::StaticClass() && UFGItemDescriptor::GetStackSize(Item) == 1 && UFGItemDescriptor::GetForm(Item) == EResourceForm::RF_SOLID,
                FString::Printf(TEXT("its item is the phone, %d in a stack (want 1)"), UFGItemDescriptor::GetStackSize(Item)));
    const UClass *Category = UFGItemDescriptor::GetCategory(Item);
    Test->Check(Category && Category->IsRooted(), TEXT("it has a category, which stays loaded"));
    Test->Check(UFGItemDescriptor::GetSmallIcon(Item) && UFGItemDescriptor::GetItemMesh(Item), TEXT("it has an icon and a model as an item"));

    // Held as the Object Scanner
    UClass *Scanner = LoadClass<AFGEquipment>(nullptr, TEXT("/Game/FactoryGame/Equipment/ObjectScanner/Equip_ObjectScanner.Equip_ObjectScanner_C"));
    FActorSpawnParameters Mine;
    Mine.Owner = Mine.Instigator = Character;
    Mine.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *Phone = World->SpawnActor<AVibePhone>(AVibePhone::StaticClass(), Character->GetActorTransform(), Mine);
    if (!Test->Check(Phone && Scanner && Scanner->IsRooted(), TEXT("a phone, and the Object Scanner it is held as")))
        return Next();
    for (const TCHAR *Name : VibePhoneParts::HeldAs)
    {
        const FProperty *Property = AFGEquipment::StaticClass()->FindPropertyByName(Name);
        Test->Check(Property && Property->Identical_InContainer(Phone, Scanner->GetDefaultObject()), FString::Printf(TEXT("its %s is the Object Scanner's"), Name));
    }
    const auto *Model = Phone->FindComponentByClass<UStaticMeshComponent>();
    Test->Check(Model && Model->GetStaticMesh(), TEXT("it has its model"));
    Phone->Equip(Character);
    Test->Check(Phone->IsEquipped() && Phone->GetInstigatorCharacter() == Character, TEXT("it can be equipped"));
    Test->Check(Phone->GetAttachParentActor() == Character, FString::Printf(TEXT("it is in the hand (%s)"), *Phone->GetAttachParentSocketName().ToString()));
    Phone->UnEquip();
    Test->Check(!Phone->IsEquipped(), TEXT("and put away"));
    Phone->Destroy();

    // As a player does it: the item into the hand slot
    auto *Hand = Character->GetEquipmentSlot(EEquipmentSlot::ES_ARMS);
    if (!Test->Check(Hand && Hand->AddStack(FInventoryStack(1, Item), false) == 1, TEXT("it goes in the hand slot")))
        return Next();
    Test->Later(1.f, [Test, Hand, Character, Next] {
        const AFGEquipment *Held = Character->GetEquipmentInSlot(EEquipmentSlot::ES_ARMS);
        Test->Check(Held && Held->IsA<AVibePhone>() && Held->IsEquipped(), FString::Printf(TEXT("then the player holds it (%s)"), *GetNameSafe(Held)));
        Hand->Empty();
        Test->Later(1.f, [Test, Character, Next] {
            Test->Check(!Character->GetEquipmentInSlot(EEquipmentSlot::ES_ARMS), TEXT("and not without the item"));
            Next();
        });
    });
}
