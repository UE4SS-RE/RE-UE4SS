//       It's currently been tested and works in:
//       5.8 : Noro
//       5.5 : Cronos The New Dawn
//       5.1 : Palworld
//       4.27: Deep Rock Galactic
//       4.27: Lightyear Frontier
//       4.13: test game
//
//       It's currently been tested and does NOT work in:
//       None so far
//
//       Untested games are not listed here.

#include <cstdio>
#include <concepts>
#include <atomic>

#include <Mod/CppUserModBase.hpp>
#include <UE4SSProgram.hpp>
#include <Unreal/Hooks.hpp>
#include <Unreal/CanvasPanel.hpp>
#include <Unreal/UMG/Components/Widget.hpp>
#include <Unreal/UMG/Blueprint/WidgetTree.hpp>
#include <Unreal/UMG/Blueprint/UserWidget.hpp>
#include <Unreal/UMG/Components/PanelSlot.hpp>
#include <Unreal/UMG/Components/CanvasPanelSlot.hpp>
#include <Unreal/UMG/Components/PanelWidget.hpp>
#include <Unreal/UMG/Components/ContentWidget.hpp>
#include <Unreal/UMG/Components/Border.hpp>
#include <Unreal/UMG/Components/TextWidgetTypes.hpp>
#include <Unreal/UMG/Components/TextBlock.hpp>
#include <Unreal/Slate/Widgets/Layout/Anchors.hpp>
#include <Unreal/SlateCore/Layout/Margin.hpp>
#include <Unreal/SlateCore/Styling/SlateColor.hpp>
#include <Unreal/Core/Math/Color.hpp>
#include <Unreal/BPMacros.hpp>
#include <Unreal/Engine/CharacterMovementComponent.hpp>
#include <Unreal/Engine/Pawn.hpp>
#include <Unreal/Engine/Character.hpp>

using namespace RC;
using namespace RC::Unreal;

// Helper function to ease toggling logging in tick based functions.
template <LogLevel::LogLevel LL = LogLevel::Default>
static void LogTick(auto&& ...params)
{
    static constexpr bool EnableLogging = false;
    if constexpr (EnableLogging)
    {
        Output::send<LL>(params...);
    }
}

bool IsReadyForWidgetConstruction(class CppWidgetsMod*);
bool CreateTextWidgetMiddleScreen(class CppWidgetsMod* mod);

CppWidgetsMod* GCppWidgetsMod{};

// This example is meant to always have a text widget on screen.
// We use this listener to determine when the text is deleted so that we can recreate it.
struct FWidgetDeleteListener : public FUObjectDeleteListener
{
    void NotifyUObjectDeleted(const UObjectBase* Object, [[maybe_unused]] int32_t Index) override;

    void OnUObjectArrayShutdown() override
    {
        UObjectArray::RemoveUObjectDeleteListener(this);
    }
};

class CppWidgetsMod : public RC::CppUserModBase
{
public:
    CppWidgetsMod() : CppUserModBase()
    {
        ModName = STR("CppWidgetsMod");
        ModVersion = STR("1.0");
        ModDescription = STR("This is an example mod that keeps a text widget on screen at all times");
        ModAuthors = STR("UE4SS Team");
        // Do not change this unless you want to target a UE4SS version
        // other than the one you're currently building with somehow.
        // ModIntendedSDKVersion = STR("2.6");

        Output::send(STR("CppWidgetsMod started!\n"));
        GCppWidgetsMod = this;
    }

    auto on_unreal_init() -> void override
    {
        UObjectArray::AddUObjectDeleteListener(&WidgetDeleteListener);
        Hook::RegisterEngineTickPreCallback([this](Hook::TCallbackIterationData<void>&, UEngine* Context, float Delta, bool) -> void {
            if (bPendingWidgetCreation.exchange(false))
            {
                Output::send(STR("Creating widgets!\n"));
                if (!IsReadyForWidgetConstruction(this) || !CreateTextWidgetMiddleScreen(this))
                {
                    // Signal we want to try again next frame.
                    bPendingWidgetCreation.store(true);
                    return;
                }
                Output::send(STR("Example text widget created!\n"));
            }
            if (Text)
            {
                std::vector<UObject*> Characters{};
                LogTick(STR("Finding Character!\n"));
                UObjectGlobals::FindAllOf(STR("Character"), Characters);
                ACharacter* Character{};
                for (const auto& PotentialCharacter : Characters)
                {
                    LogTick(STR("Querying {}...\n"), (void*)PotentialCharacter);
                    if (PotentialCharacter && static_cast<ACharacter*>(PotentialCharacter)->IsPlayerControlled())
                    {
                        Character = static_cast<ACharacter*>(PotentialCharacter);
                        break;
                    }
                }
                if (!Character)
                {
                    LogTick(STR("Player controlled character not found\n"));
                    return;
                }
                LogTick(STR("Character: '{}'\n"), Character->GetFullName());
                const auto CharacterMovementComponent = Character->RC_INTERNAL_BP_GetCharacterMovement();
                if (!CharacterMovementComponent)
                {
                    Output::send(STR("Player controlled character has no movement component\n"));
                    return;
                }
                LogTick(STR("Getting LastUpdateVelocity\n"));
                const auto LastUpdateVelocity = CharacterMovementComponent->RC_INTERNAL_BP_GetLastUpdateVelocity();
                LogTick(STR("Setting Text\n"));
                Text->SetText(FText(fmt::format(STR("{:07.2f}\n{:07.2f}\n{:07.2f}"), LastUpdateVelocity.X(), LastUpdateVelocity.Y(), LastUpdateVelocity.Z())));
            }
        }, { false, false, STR("CppWidgets"), STR("WidgetCreationHook") });
        bPendingWidgetCreation.store(true);
    }
    auto on_update() -> void override
    {
    }

public:
    std::atomic_bool bPendingWidgetCreation{};
    UClass* UserWidgetClass{};
    UClass* WidgetTreeClass{};
    UClass* CanvasPanelClass{};
    UClass* BorderClass{};
    UClass* TextBlockClass{};
    UClass* CanvasPanelSlotClass{};
    UTextBlock* Text{};
    UUserWidget* HUD{};
    FWidgetDeleteListener WidgetDeleteListener{};
};

bool IsReadyForWidgetConstruction(CppWidgetsMod* mod)
{
    // Note: Executes every frame until it succeeds, and then it executes after the widget has been destructed, and it's signaled to be constructed again.

    Output::send(STR("Finding classes\n"));
    mod->UserWidgetClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.UserWidget"));
    mod->WidgetTreeClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.WidgetTree"));
    mod->CanvasPanelClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.CanvasPanel"));
    mod->BorderClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.Border"));
    mod->TextBlockClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.TextBlock"));
    mod->CanvasPanelSlotClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.CanvasPanelSlot"));
    Output::send(STR("Checking class results\n"));

    if (!mod->UserWidgetClass ||
        !mod->WidgetTreeClass ||
        !mod->CanvasPanelClass ||
        !mod->BorderClass ||
        !mod->TextBlockClass ||
        !mod->CanvasPanelSlotClass)
    {
        Output::send(STR("Classes not found\n"));
        return false;
    }
    else
    {
        Output::send(STR("Classes found\n"));
        return true;
    }
}

bool CreateTextWidgetMiddleScreen(CppWidgetsMod* mod)
{
    Output::send(STR("Finding GameInstance\n"));
    const auto GameInstance = UObjectGlobals::FindFirstOf(STR("GameInstance"));

    // Hierarchy: UserWidget -> WidgetTree -> CanvasPanel -> Border -> TextBlock

    FStaticConstructObjectParameters HUDParams{mod->UserWidgetClass, GameInstance};
    Output::send(STR("Constructing TestHUD name\n"));
    HUDParams.Name = FName(STR("TestHUD"));
    Output::send(STR("Constructing TestHUD\n"));
    const auto HUD = static_cast<UUserWidget*>(UObjectGlobals::StaticConstructObject(HUDParams));
    if (!HUD)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct HUD\n"));
        return false;
    }
    Output::send(STR("TestHUD constructed\n"));

    FStaticConstructObjectParameters TreeParams{mod->WidgetTreeClass, HUD};
    TreeParams.Name = FName(STR("TestTree"));
    const auto Tree = UObjectGlobals::StaticConstructObject(TreeParams);
    if (!Tree)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct Tree\n"));
        return false;
    }
    if (const auto value_ptr = HUD->GetValuePtrByPropertyNameInChain<UObject*>(STR("WidgetTree")); value_ptr)
    {
        *value_ptr = Tree;
    }

    FStaticConstructObjectParameters CanvasParams{mod->CanvasPanelClass, Tree};
    CanvasParams.Name = FName(STR("TestCanvas"));
    const auto Canvas = static_cast<UCanvasPanel*>(UObjectGlobals::StaticConstructObject(CanvasParams));
    if (!Canvas)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct Canvas\n"));
        return false;
    }
    if (const auto value_ptr = Tree->GetValuePtrByPropertyNameInChain<UObject*>(STR("RootWidget")); value_ptr)
    {
        *value_ptr = Canvas;
    }

    FStaticConstructObjectParameters BorderParams{mod->BorderClass, Tree};
    BorderParams.Name = FName(STR("TestBorder"));
    const auto Border = static_cast<UBorder*>(UObjectGlobals::StaticConstructObject(BorderParams));
    if (!Border)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct Border\n"));
        return false;
    }
    Output::send(STR("Setting BrushColor and Padding\n"));
    Border->SetBrushColor({0.f, 0.f, 0.f, 0.5f});
    Border->SetPadding({12.f, 6.f, 12.f, 6.f});
    Output::send(STR("BrushColor and Padding set\n"));

    FStaticConstructObjectParameters TextParams{mod->TextBlockClass, Tree};
    TextParams.Name = FName(STR("TestText"));
    const auto Text = static_cast<UTextBlock*>(UObjectGlobals::StaticConstructObject(TextParams));
    if (!Text)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct TextBlock\n"));
        return false;
    }
    Text->SetText(FText(STR("Test")));
    Text->SetColorAndOpacity({{1.f, 1.0f, 0.0f, 1.0f}});
    Border->SetContent(Text);

    const auto Slot = Canvas->AddChildToCanvas(Border);
    if (!Slot)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to add '{}' to canvas: '{}'\n"), Border->GetFullName(), Canvas->GetFullName());
        return false;
    }

    Slot->SetAutoSize(true);
    Slot->SetAnchors({0.5f, 0.5f, 0.5f, 0.5f});
    Slot->SetAlignment({1.f, 0.f});
    Slot->SetPosition({-10.f, 10.f});

    Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    Border->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    Text->SetVisibility(ESlateVisibility::SelfHitTestInvisible);

    HUD->AddToViewport(99);
    mod->Text = Text;
    mod->HUD = HUD;

    return true;
}

void FWidgetDeleteListener::NotifyUObjectDeleted(const UObjectBase* Object, int32_t Index)
{
    if (Object == GCppWidgetsMod->HUD)
    {
        Output::send(STR("Widget deleted !!!\n"));
        GCppWidgetsMod->Text = nullptr;
        GCppWidgetsMod->bPendingWidgetCreation.store(true);
    }
}

#define MY_AWESOME_MOD_API __declspec(dllexport)
extern "C"
{
    MY_AWESOME_MOD_API RC::CppUserModBase* start_mod()
    {
        return new CppWidgetsMod();
    }

    MY_AWESOME_MOD_API void uninstall_mod(RC::CppUserModBase* mod)
    {
        delete mod;
    }
}
