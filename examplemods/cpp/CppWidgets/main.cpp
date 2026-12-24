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
// It also tells us when the cached player character is deleted.
struct FWidgetDeleteListener : public FUObjectDeleteListener
{
    bool bRegistered{};

    void NotifyUObjectDeleted(const UObjectBase* Object, [[maybe_unused]] int32_t Index) override;

    void OnUObjectArrayShutdown() override
    {
        UObjectArray::RemoveUObjectDeleteListener(this);
        bRegistered = false;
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

    // Restarting mods destroys this object while the game keeps running.
    // The widget can't be removed here because this doesn't run on the game thread.
    // If the mod is restarted, the old widget is removed before a new one is created.
    ~CppWidgetsMod() override
    {
        if (TickCallbackId != Hook::ERROR_ID)
        {
            Hook::UnregisterCallback(TickCallbackId);
        }
        if (WidgetDeleteListener.bRegistered)
        {
            UObjectArray::RemoveUObjectDeleteListener(&WidgetDeleteListener);
        }
        GCppWidgetsMod = nullptr;
    }

    auto on_unreal_init() -> void override
    {
        UObjectArray::AddUObjectDeleteListener(&WidgetDeleteListener);
        WidgetDeleteListener.bRegistered = true;
        TickCallbackId = Hook::RegisterEngineTickPreCallback([this](Hook::TCallbackIterationData<void>&, UEngine* Context, float Delta, bool) -> void {
            if (bPendingWidgetCreation.exchange(false))
            {
                // Retry failed attempts once per second.
                RetryCooldown -= Delta;
                if (RetryCooldown > 0.0f)
                {
                    bPendingWidgetCreation.store(true);
                    return;
                }
                if (!IsReadyForWidgetConstruction(this) || !CreateTextWidgetMiddleScreen(this))
                {
                    RetryCooldown = 1.0f;
                    bPendingWidgetCreation.store(true);
                    return;
                }
                Output::send(STR("Example text widget created!\n"));
            }
            if (!Text)
            {
                return;
            }
            const auto Character = FindPlayerCharacter(Delta);
            if (!Character)
            {
                LogTick(STR("Player controlled character not found\n"));
                return;
            }
            LogTick(STR("Character: '{}'\n"), Character->GetFullName());
            const auto CharacterMovementComponent = Character->GetPropValue_CharacterMovement();
            if (!CharacterMovementComponent)
            {
                LogTick(STR("Player controlled character has no movement component\n"));
                return;
            }
            LogTick(STR("Getting Velocity\n"));
            const auto Velocity = CharacterMovementComponent->GetPropValue_Velocity();
            LogTick(STR("Setting Text\n"));
            Text->SetText(FText(fmt::format(STR("{:07.2f}\n{:07.2f}\n{:07.2f}"), Velocity.X(), Velocity.Y(), Velocity.Z())));
        }, { false, false, STR("CppWidgets"), STR("WidgetCreationHook") });
        bPendingWidgetCreation.store(true);
    }
    auto on_update() -> void override
    {
    }

    // FindAllOf is expensive, so reuse the last player character and search at most twice per second.
    ACharacter* FindPlayerCharacter(float Delta)
    {
        if (PlayerCharacter && PlayerCharacter->IsPlayerControlled())
        {
            return PlayerCharacter;
        }
        PlayerCharacter = nullptr;

        CharacterSearchCooldown -= Delta;
        if (CharacterSearchCooldown > 0.0f)
        {
            return nullptr;
        }
        CharacterSearchCooldown = 0.5f;

        std::vector<UObject*> Characters{};
        LogTick(STR("Finding Character!\n"));
        UObjectGlobals::FindAllOf(STR("Character"), Characters);
        for (const auto& PotentialCharacter : Characters)
        {
            LogTick(STR("Querying {}...\n"), (void*)PotentialCharacter);
            if (PotentialCharacter && static_cast<ACharacter*>(PotentialCharacter)->IsPlayerControlled())
            {
                PlayerCharacter = static_cast<ACharacter*>(PotentialCharacter);
                return PlayerCharacter;
            }
        }
        return nullptr;
    }

public:
    std::atomic_bool bPendingWidgetCreation{};
    Hook::GlobalCallbackId TickCallbackId{Hook::ERROR_ID};
    float RetryCooldown{};
    float CharacterSearchCooldown{};
    UClass* UserWidgetClass{};
    UClass* WidgetTreeClass{};
    UClass* CanvasPanelClass{};
    UClass* BorderClass{};
    UClass* TextBlockClass{};
    UClass* CanvasPanelSlotClass{};
    UTextBlock* Text{};
    UUserWidget* HUD{};
    ACharacter* PlayerCharacter{};
    FWidgetDeleteListener WidgetDeleteListener{};
};

bool IsReadyForWidgetConstruction(CppWidgetsMod* mod)
{
    // Note: Executes once per second until it succeeds, and then it executes after the widget has been destructed, and it's signaled to be constructed again.

    LogTick(STR("Finding classes\n"));
    mod->UserWidgetClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.UserWidget"));
    mod->WidgetTreeClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.WidgetTree"));
    mod->CanvasPanelClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.CanvasPanel"));
    mod->BorderClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.Border"));
    mod->TextBlockClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.TextBlock"));
    mod->CanvasPanelSlotClass = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/UMG.CanvasPanelSlot"));
    LogTick(STR("Checking class results\n"));

    if (!mod->UserWidgetClass ||
        !mod->WidgetTreeClass ||
        !mod->CanvasPanelClass ||
        !mod->BorderClass ||
        !mod->TextBlockClass ||
        !mod->CanvasPanelSlotClass)
    {
        LogTick(STR("Classes not found\n"));
        return false;
    }
    else
    {
        LogTick(STR("Classes found\n"));
        return true;
    }
}

bool CreateTextWidgetMiddleScreen(CppWidgetsMod* mod)
{
    LogTick(STR("Finding GameInstance\n"));
    const auto GameInstance = UObjectGlobals::FindFirstOf(STR("GameInstance"));
    if (!GameInstance)
    {
        LogTick(STR("GameInstance not found\n"));
        return false;
    }

    // Hierarchy: UserWidget -> WidgetTree -> CanvasPanel -> Border -> TextBlock

    // The old HUD is still on screen if the mod was restarted.
    if (const auto OldHUD = UObjectGlobals::StaticFindObject<UUserWidget*>(mod->UserWidgetClass, GameInstance, STR("TestHUD")))
    {
        OldHUD->RemoveFromParent();
    }

    FStaticConstructObjectParameters HUDParams{mod->UserWidgetClass, GameInstance};
    HUDParams.Name = FName(STR("TestHUD"));
    LogTick(STR("Constructing TestHUD\n"));
    const auto HUD = static_cast<UUserWidget*>(UObjectGlobals::StaticConstructObject(HUDParams));
    if (!HUD)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct HUD\n"));
        return false;
    }

    FStaticConstructObjectParameters TreeParams{mod->WidgetTreeClass, HUD};
    TreeParams.Name = FName(STR("TestTree"));
    const auto Tree = static_cast<UWidgetTree*>(UObjectGlobals::StaticConstructObject(TreeParams));
    if (!Tree)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct Tree\n"));
        return false;
    }
    HUD->SetPropValue_WidgetTree(Tree);

    FStaticConstructObjectParameters CanvasParams{mod->CanvasPanelClass, Tree};
    CanvasParams.Name = FName(STR("TestCanvas"));
    const auto Canvas = static_cast<UCanvasPanel*>(UObjectGlobals::StaticConstructObject(CanvasParams));
    if (!Canvas)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct Canvas\n"));
        return false;
    }
    Tree->SetPropValue_RootWidget(Canvas);

    FStaticConstructObjectParameters BorderParams{mod->BorderClass, Tree};
    BorderParams.Name = FName(STR("TestBorder"));
    const auto Border = static_cast<UBorder*>(UObjectGlobals::StaticConstructObject(BorderParams));
    if (!Border)
    {
        Output::send<LogLevel::Error>(STR("[CppWidgets] Unable to construct Border\n"));
        return false;
    }
    Border->SetBrushColor({0.f, 0.f, 0.f, 0.5f});
    Border->SetPadding({12.f, 6.f, 12.f, 6.f});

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
    if (Object == GCppWidgetsMod->PlayerCharacter)
    {
        GCppWidgetsMod->PlayerCharacter = nullptr;
    }
    // The text block can be freed before the HUD that owns it.
    if (Object == GCppWidgetsMod->HUD || Object == GCppWidgetsMod->Text)
    {
        Output::send(STR("Widget deleted !!!\n"));
        GCppWidgetsMod->Text = nullptr;
        GCppWidgetsMod->HUD = nullptr;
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
