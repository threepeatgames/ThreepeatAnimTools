// Copyright Epic Games, Inc. All Rights Reserved.

#include "ThreepeatAnimTools.h"
#include "STatoolsPickerPanel.h"
#include "STatoolsPolishWizard.h"

#include "Editor.h"
#include "EditorUtilitySubsystem.h"
#include "EditorUtilityWidgetBlueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

DEFINE_LOG_CATEGORY(LogTatools);

#define LOCTEXT_NAMESPACE "FThreepeatAnimToolsModule"

namespace TatoolsModule
{
	static const FName PresetPickerTab(TEXT("TatoolsPresetPicker"));
	static const TCHAR* ClassicPicker = TEXT("/ThreepeatAnimTools/Picker/ThreepeatAnimTools_CR_Picker.ThreepeatAnimTools_CR_Picker");

	static TSharedRef<SDockTab> SpawnPresetPicker(const FSpawnTabArgs& Args)
	{
		return SNew(SDockTab).TabRole(ETabRole::NomadTab)
		[
			SNew(STatoolsPickerPanel)
		];
	}

	static TSharedRef<SDockTab> SpawnPolishWizard(const FSpawnTabArgs& Args)
	{
		return SNew(SDockTab).TabRole(ETabRole::NomadTab)
		[
			SNew(STatoolsPolishWizard)
		];
	}

	/** Opens the original Editor Utility Widget, so nobody has to dig for it in the plugin's content folder. */
	static void OpenClassicPicker()
	{
		UEditorUtilityWidgetBlueprint* Picker = LoadObject<UEditorUtilityWidgetBlueprint>(nullptr, ClassicPicker);
		UEditorUtilitySubsystem* Utilities = GEditor ? GEditor->GetEditorSubsystem<UEditorUtilitySubsystem>() : nullptr;
		if (Picker && Utilities)
		{
			Utilities->SpawnAndRegisterTab(Picker);
		}
		else
		{
			UE_LOG(LogTatools, Error, TEXT("Could not load the classic picker at %s."), ClassicPicker);
		}
	}
}

void FThreepeatAnimToolsModule::RegisterMenus()
{
	FToolMenuOwnerScoped Owner(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
	FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("Tatools"), LOCTEXT("Tatools", "Tatools"));
	Section.AddMenuEntry(TEXT("TatoolsPresetPicker"), LOCTEXT("PresetPicker", "Tatools Preset Picker"),
		LOCTEXT("PresetPickerTip", "Control picker with a preset per character, seamless loops and mocap clean-up."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(TatoolsModule::PresetPickerTab); })));
	Section.AddMenuEntry(TEXT("TatoolsPolishWizard"), LOCTEXT("PolishWizard", "Anticipation, Arcs and Overlap"),
		LOCTEXT("PolishWizardTip", "Add wind-ups, arcs and trailing parts to smooth keys, step by step, and see them on the character while you tune."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(STatoolsPolishWizard::TabName); })));
	Section.AddMenuEntry(TEXT("TatoolsClassicPicker"), LOCTEXT("ClassicPicker", "Tatools Classic Picker"),
		LOCTEXT("ClassicPickerTip", "The original picker for MetaHuman and Mannequin rigs."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateStatic(&TatoolsModule::OpenClassicPicker)));
}

void FThreepeatAnimToolsModule::StartupModule()
{
	if (IsRunningCommandlet())
	{
		return;
	}
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TatoolsModule::PresetPickerTab, FOnSpawnTab::CreateStatic(&TatoolsModule::SpawnPresetPicker))
		.SetDisplayName(LOCTEXT("PresetPickerTab", "Tatools Preset Picker"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden); // Listed under Tools > Tatools instead.
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(STatoolsPolishWizard::TabName, FOnSpawnTab::CreateStatic(&TatoolsModule::SpawnPolishWizard))
		.SetDisplayName(LOCTEXT("PolishWizardTab", "Anticipation, Arcs and Overlap"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden);
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FThreepeatAnimToolsModule::RegisterMenus));
}

void FThreepeatAnimToolsModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TatoolsModule::PresetPickerTab);
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(STatoolsPolishWizard::TabName);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FThreepeatAnimToolsModule, ThreepeatAnimTools)
