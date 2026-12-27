// Copyright Epic Games, Inc. All Rights Reserved.

#include "ThreepeatAnimTools.h"
#include "STatoolsPickerPanel.h"

#include "Editor.h"
#include "EditorUtilitySubsystem.h"
#include "EditorUtilityWidgetBlueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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

	static void CopySavedTable(const FString& From, const FString& To)
	{
		if (IFileManager::Get().Copy(*To, *From) != COPY_OK)
		{
			UE_LOG(LogTatools, Warning, TEXT("Could not copy the classic picker's saved buttons from %s to %s."), *From, *To);
		}
	}

	/**
	 * The classic picker saves its selection sets and shots in a Data Table inside the plugin, where an update would
	 * replace them. So the plugin ships only a template, which an update cannot put over the user's table, and the
	 * project keeps a copy for updates that replace the whole plugin folder.
	 */
	static void KeepClassicPickerData()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ThreepeatAnimTools"));
		if (!Plugin.IsValid())
		{
			return;
		}
		const FString Table = Plugin->GetContentDir() / TEXT("Picker/DataAssets/DT_ThreepeatPicker2.uasset");
		const FString Template = Plugin->GetBaseDir() / TEXT("Resources/ClassicPicker/DT_ThreepeatPicker2.default");
		const FString Backup = FPaths::ProjectConfigDir() / TEXT("Tatools/ClassicPicker/DT_ThreepeatPicker2.uasset");

		TArray<uint8> Saved, Default, Kept;
		const bool bSaved = FPaths::FileExists(Table) && FFileHelper::LoadFileToArray(Saved, *Table);
		const bool bDefault = FFileHelper::LoadFileToArray(Default, *Template);
		const bool bKept = FPaths::FileExists(Backup) && FFileHelper::LoadFileToArray(Kept, *Backup);
		if (!bSaved || (bDefault && Saved == Default))
		{
			// New, or replaced by an update.
			if (bKept)
			{
				CopySavedTable(Backup, Table);
			}
			else if (!bSaved && bDefault)
			{
				CopySavedTable(Template, Table);
			}
		}
		else if (!bKept || Saved != Kept)
		{
			CopySavedTable(Table, Backup);
		}
	}

	static TSharedRef<SDockTab> SpawnPresetPicker(const FSpawnTabArgs& Args)
	{
		return SNew(SDockTab).TabRole(ETabRole::NomadTab)
		[
			SNew(STatoolsPickerPanel)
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
	Section.AddMenuEntry(TEXT("TatoolsClassicPicker"), LOCTEXT("ClassicPicker", "Tatools Classic Picker"),
		LOCTEXT("ClassicPickerTip", "The original picker for MetaHuman and Mannequin rigs."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateStatic(&TatoolsModule::OpenClassicPicker)));
}

void FThreepeatAnimToolsModule::StartupModule()
{
	TatoolsModule::KeepClassicPickerData(); // Before anything can load the table.
	if (IsRunningCommandlet())
	{
		return;
	}
	FTabManager::RegisterDefaultTabWindowSize(TatoolsModule::PresetPickerTab, FVector2D(700.0, 1000.0)); // Tall enough to show the helpers.
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TatoolsModule::PresetPickerTab, FOnSpawnTab::CreateStatic(&TatoolsModule::SpawnPresetPicker))
		.SetDisplayName(LOCTEXT("PresetPickerTab", "Tatools Preset Picker"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden); // Listed under Tools > Tatools instead.
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FThreepeatAnimToolsModule::RegisterMenus));
}

void FThreepeatAnimToolsModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	TatoolsModule::KeepClassicPickerData(); // What was saved in this session.
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TatoolsModule::PresetPickerTab);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FThreepeatAnimToolsModule, ThreepeatAnimTools)
