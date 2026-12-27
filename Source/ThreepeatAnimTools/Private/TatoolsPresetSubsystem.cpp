// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsPresetSubsystem.h"
#include "TatoolsSequencerUtils.h"
#include "ThreepeatAnimTools.h"

#include "ControlRig.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "JsonObjectConverter.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rigs/RigHierarchy.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "TatoolsPresetSubsystem"

namespace TatoolsPresets
{
	static const TCHAR* Extension = TEXT(".tatools.json");
	static const TCHAR* ConfigSection = TEXT("Tatools");

	/** Finds a property by the name shown in the editor. Struct assets store members as Name_12_GUID. */
	static const FProperty* FindByAuthoredName(const UStruct* Struct, const TCHAR* Name)
	{
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (Struct->GetAuthoredNameForField(*It) == Name)
			{
				return *It;
			}
		}
		return nullptr;
	}

	static FString ReadString(const UStruct* Struct, const void* Data, const TCHAR* Name)
	{
		const FStrProperty* Property = CastField<FStrProperty>(FindByAuthoredName(Struct, Name));
		return Property ? Property->GetPropertyValue_InContainer(Data) : FString();
	}

	/** Reads the selection sets out of a row of the classic picker's Struct_ThreepeatPickerProfile. */
	static bool ReadClassicSelectionSets(const UScriptStruct* RowStruct, const uint8* Row, TArray<FTatoolsSelectionSet>& OutSets)
	{
		const FArrayProperty* Sets = CastField<FArrayProperty>(FindByAuthoredName(RowStruct, TEXT("selectionSets")));
		const FStructProperty* SetType = Sets ? CastField<FStructProperty>(Sets->Inner) : nullptr;
		if (!SetType)
		{
			return false;
		}
		const FArrayProperty* Controls = CastField<FArrayProperty>(FindByAuthoredName(SetType->Struct, TEXT("selectedControls")));

		FScriptArrayHelper SetArray(Sets, Sets->ContainerPtrToValuePtr<void>(Row));
		for (int32 Index = 0; Index < SetArray.Num(); ++Index)
		{
			const uint8* SetData = SetArray.GetRawPtr(Index);
			FTatoolsSelectionSet Set;
			Set.Name = ReadString(SetType->Struct, SetData, TEXT("name"));
			if (Controls)
			{
				FScriptArrayHelper ControlArray(Controls, Controls->ContainerPtrToValuePtr<void>(SetData));
				for (int32 ControlIndex = 0; ControlIndex < ControlArray.Num(); ++ControlIndex)
				{
					if (const FNameProperty* AsName = CastField<FNameProperty>(Controls->Inner))
					{
						Set.Controls.Add(AsName->GetPropertyValue(ControlArray.GetRawPtr(ControlIndex)));
					}
					else if (const FStrProperty* AsString = CastField<FStrProperty>(Controls->Inner))
					{
						Set.Controls.Add(FName(*AsString->GetPropertyValue(ControlArray.GetRawPtr(ControlIndex))));
					}
				}
			}
			if (Set.Controls.Num() > 0)
			{
				OutSets.Add(MoveTemp(Set));
			}
		}
		return true;
	}
}

TSet<FName> FTatoolsPickerPreset::GetButtonControls() const
{
	TSet<FName> Result;
	for (const FTatoolsPickerButton& Button : Buttons)
	{
		Result.Append(Button.Controls);
	}
	return Result;
}

TArray<FString> FTatoolsPickerPreset::GetPages() const
{
	TArray<FString> Result;
	for (const FTatoolsPickerButton& Button : Buttons)
	{
		if (!Button.Page.IsEmpty())
		{
			Result.AddUnique(Button.Page);
		}
	}
	return Result;
}

void UTatoolsPresetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	GConfig->GetBool(TatoolsPresets::ConfigSection, TEXT("AutoSelectPreset"), bAutoSelect, GEditorPerProjectIni);
	GConfig->GetBool(TatoolsPresets::ConfigSection, TEXT("PresetLocked"), bLocked, GEditorPerProjectIni);
	GConfig->GetString(TatoolsPresets::ConfigSection, TEXT("ActivePreset"), ActiveName, GEditorPerProjectIni);

	TArray<FString> Choices;
	GConfig->GetArray(TatoolsPresets::ConfigSection, TEXT("PresetForRig"), Choices, GEditorPerProjectIni);
	for (const FString& Choice : Choices)
	{
		FString Rig, Preset;
		if (Choice.Split(TEXT("|"), &Rig, &Preset))
		{
			ChosenByRig.Add(Rig, Preset);
		}
	}

	ReloadPresets();
}

void UTatoolsPresetSubsystem::SaveSettings() const
{
	GConfig->SetBool(TatoolsPresets::ConfigSection, TEXT("AutoSelectPreset"), bAutoSelect, GEditorPerProjectIni);
	GConfig->SetBool(TatoolsPresets::ConfigSection, TEXT("PresetLocked"), bLocked, GEditorPerProjectIni);
	GConfig->SetString(TatoolsPresets::ConfigSection, TEXT("ActivePreset"), *ActiveName, GEditorPerProjectIni);

	TArray<FString> Choices;
	for (const TPair<FString, FString>& Pair : ChosenByRig)
	{
		Choices.Add(Pair.Key + TEXT("|") + Pair.Value);
	}
	GConfig->SetArray(TatoolsPresets::ConfigSection, TEXT("PresetForRig"), Choices, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
}

FString UTatoolsPresetSubsystem::GetProjectPresetFolder()
{
	return FPaths::ProjectConfigDir() / TEXT("Tatools") / TEXT("Presets");
}

FString UTatoolsPresetSubsystem::GetProjectFile(const FString& Name) const
{
	return GetProjectPresetFolder() / (FPaths::MakeValidFileName(Name, TEXT('_')) + TatoolsPresets::Extension);
}

void UTatoolsPresetSubsystem::ReloadPresets()
{
	Presets.Reset();
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ThreepeatAnimTools")))
	{
		LoadFolder(Plugin->GetBaseDir() / TEXT("Resources") / TEXT("Presets"), true);
	}
	LoadFolder(GetProjectPresetFolder(), false); // Second, so project presets replace built-in ones.

	if (!Presets.Contains(ActiveName))
	{
		const TArray<FString> Names = GetPresetNames();
		ActiveName = Names.Num() > 0 ? Names[0] : FString();
	}
	OnChanged.Broadcast();
}

void UTatoolsPresetSubsystem::LoadFolder(const FString& Folder, bool bBuiltIn)
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*") + TatoolsPresets::Extension), true, false);
	for (const FString& File : Files)
	{
		FString Json, Error;
		FEntry Entry;
		Entry.bBuiltIn = bBuiltIn;
		Entry.File = Folder / File;
		if (!FFileHelper::LoadFileToString(Json, *Entry.File) || !PresetFromJson(Json, Entry.Preset, Error))
		{
			UE_LOG(LogTatools, Warning, TEXT("Skipped preset %s: %s"), *Entry.File, *Error);
			continue;
		}
		const FString Name = Entry.Preset.Name;
		Presets.Add(Name, MoveTemp(Entry));
	}
}

TArray<FString> UTatoolsPresetSubsystem::GetPresetNames() const
{
	TArray<FString> Names;
	Presets.GetKeys(Names);
	Names.Sort();
	return Names;
}

const FTatoolsPickerPreset* UTatoolsPresetSubsystem::FindPreset(const FString& Name) const
{
	const FEntry* Entry = Presets.Find(Name);
	return Entry ? &Entry->Preset : nullptr;
}

bool UTatoolsPresetSubsystem::IsBuiltIn(const FString& Name) const
{
	const FEntry* Entry = Presets.Find(Name);
	return Entry && Entry->bBuiltIn;
}

FString UTatoolsPresetSubsystem::MakeUniqueName(const FString& Base) const
{
	const FString Start = Base.TrimStartAndEnd().IsEmpty() ? FString(TEXT("New preset")) : Base.TrimStartAndEnd();
	FString Name = Start;
	// Two names can map to one file ("a/b" and "a_b"), so check the file too.
	for (int32 Number = 2; Presets.Contains(Name) || FPaths::FileExists(GetProjectFile(Name)); ++Number)
	{
		Name = FString::Printf(TEXT("%s %d"), *Start, Number);
	}
	return Name;
}

void UTatoolsPresetSubsystem::SetActiveInternal(const FString& Name)
{
	if (ActiveName != Name)
	{
		ActiveName = Name;
		SaveSettings();
		OnChanged.Broadcast();
	}
}

bool UTatoolsPresetSubsystem::SetActivePreset(const FString& Name)
{
	if (!Presets.Contains(Name))
	{
		return false;
	}
	if (!CurrentRigClass.IsEmpty())
	{
		ChosenByRig.Add(CurrentRigClass, Name);
		MatchState = ETatoolsMatch::Matched;
		Conflicts.Reset();
	}
	ActiveName = Name;
	SaveSettings();
	OnChanged.Broadcast();
	return true;
}

bool UTatoolsPresetSubsystem::PresetToJson(const FTatoolsPickerPreset& Preset, FString& OutJson)
{
	FTatoolsPresetFile File;
	File.TatoolsPresetVersion = FTatoolsPresetFile::CurrentVersion;
	File.Preset = Preset;
	return FJsonObjectConverter::UStructToJsonObjectString(File, OutJson);
}

bool UTatoolsPresetSubsystem::PresetFromJson(const FString& Json, FTatoolsPickerPreset& OutPreset, FString& OutError)
{
	FTatoolsPresetFile File;
	if (!FJsonObjectConverter::JsonObjectStringToUStruct(Json, &File) || File.TatoolsPresetVersion < 1)
	{
		OutError = LOCTEXT("MsgThisIsNotATatoolsPreset", "This is not a Tatools preset file.").ToString();
		return false;
	}
	if (File.TatoolsPresetVersion > FTatoolsPresetFile::CurrentVersion)
	{
		OutError = LOCTEXT("MsgThisPresetWasMadeWithA", "This preset was made with a newer version of Tatools. Update the plugin to use it.").ToString();
		return false;
	}
	File.Preset.Name.TrimStartAndEndInline();
	if (File.Preset.Name.IsEmpty() || File.Preset.CanvasSize.X < 1.0 || File.Preset.CanvasSize.Y < 1.0)
	{
		OutError = LOCTEXT("MsgThePresetHasNoNameOr", "The preset has no name or no canvas size.").ToString();
		return false;
	}
	OutPreset = MoveTemp(File.Preset);
	return true;
}

bool UTatoolsPresetSubsystem::SavePreset(const FTatoolsPickerPreset& Preset, FString& OutError)
{
	FTatoolsPickerPreset Clean = Preset;
	Clean.Name.TrimStartAndEndInline();
	if (Clean.Name.IsEmpty())
	{
		OutError = LOCTEXT("MsgGiveThePresetAName", "Give the preset a name.").ToString();
		return false;
	}
	FString Json;
	const FEntry* Existing = Presets.Find(Clean.Name);
	const FString File = Existing && !Existing->bBuiltIn ? Existing->File : GetProjectFile(Clean.Name);
	if (!PresetToJson(Clean, Json) || !FFileHelper::SaveStringToFile(Json, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FText::Format(LOCTEXT("MsgCouldNotWriteIfItIs", "Could not write {0}. If it is under source control, check it out first."), FText::FromString(File)).ToString();
		return false;
	}
	FEntry Entry;
	Entry.File = File;
	Entry.Preset = MoveTemp(Clean);
	const FString Name = Entry.Preset.Name;
	Presets.Add(Name, MoveTemp(Entry));
	OnChanged.Broadcast();
	return true;
}

bool UTatoolsPresetSubsystem::DeletePreset(const FString& Name, FString& OutError)
{
	if (!Presets.Contains(Name) || IsBuiltIn(Name))
	{
		OutError = LOCTEXT("MsgOnlyPresetsSavedInThisProject", "Only presets saved in this project can be deleted.").ToString();
		return false;
	}
	const FString File = Presets[Name].File;
	if (FPaths::FileExists(File) && !IFileManager::Get().Delete(*File))
	{
		OutError = FText::Format(LOCTEXT("MsgCouldNotDelete", "Could not delete {0}."), FText::FromString(File)).ToString();
		return false;
	}
	ReloadPresets();
	Rematch();
	return true;
}

bool UTatoolsPresetSubsystem::RenamePreset(const FString& OldName, const FString& NewName, FString& OutError)
{
	const FTatoolsPickerPreset* Existing = FindPreset(OldName);
	const FString CleanName = NewName.TrimStartAndEnd();
	if (!Existing || CleanName.IsEmpty() || CleanName == OldName)
	{
		return Existing != nullptr;
	}
	if (MakeUniqueName(CleanName) != CleanName)
	{
		OutError = LOCTEXT("MsgThereIsAlreadyAPresetWith", "There is already a preset with that name.").ToString();
		return false;
	}
	FTatoolsPickerPreset Renamed = *Existing;
	Renamed.Name = CleanName;
	if (!SavePreset(Renamed, OutError))
	{
		return false;
	}
	for (TPair<FString, FString>& Pair : ChosenByRig)
	{
		if (Pair.Value == OldName)
		{
			Pair.Value = CleanName;
		}
	}
	const bool bWasActive = ActiveName == OldName;
	if (!IsBuiltIn(OldName) && !DeletePreset(OldName, OutError))
	{
		return false;
	}
	if (bWasActive)
	{
		SetActiveInternal(CleanName);
	}
	return true;
}

bool UTatoolsPresetSubsystem::ImportPreset(const FString& FilePath, FString& OutName, FString& OutError)
{
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FilePath))
	{
		OutError = FText::Format(LOCTEXT("MsgCouldNotRead", "Could not read {0}."), FText::FromString(FilePath)).ToString();
		return false;
	}
	FTatoolsPickerPreset Preset;
	if (!PresetFromJson(Json, Preset, OutError))
	{
		return false;
	}
	Preset.Name = MakeUniqueName(Preset.Name);
	OutName = Preset.Name;
	return SavePreset(Preset, OutError);
}

bool UTatoolsPresetSubsystem::ExportPreset(const FString& Name, const FString& FilePath, FString& OutError) const
{
	const FTatoolsPickerPreset* Preset = FindPreset(Name);
	FString Json;
	if (!Preset || !PresetToJson(*Preset, Json) || !FFileHelper::SaveStringToFile(Json, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FText::Format(LOCTEXT("MsgCouldNotWrite", "Could not write {0}."), FText::FromString(FilePath)).ToString();
		return false;
	}
	return true;
}

bool UTatoolsPresetSubsystem::ImportFromDataTable(const UDataTable* Table, TArray<FString>& OutNames, FString& OutError)
{
	const UScriptStruct* RowStruct = Table ? Table->GetRowStruct() : nullptr;
	if (!RowStruct)
	{
		OutError = LOCTEXT("MsgPickADataTableFirst", "Pick a Data Table first.").ToString();
		return false;
	}

	const bool bNative = RowStruct->IsChildOf(FTatoolsPickerPreset::StaticStruct());
	const FTatoolsPickerPreset Base = GetActivePreset() ? *GetActivePreset() : FTatoolsPickerPreset();

	for (const TPair<FName, uint8*>& Row : Table->GetRowMap())
	{
		FTatoolsPickerPreset Preset;
		if (bNative)
		{
			Preset = *reinterpret_cast<const FTatoolsPickerPreset*>(Row.Value);
		}
		else
		{
			Preset = Base;
			Preset.SelectionSets.Reset();
			if (!TatoolsPresets::ReadClassicSelectionSets(RowStruct, Row.Value, Preset.SelectionSets))
			{
				OutError = FText::Format(LOCTEXT("MsgHasTheRowTypeUseA", "{0} has the row type {1}. Use a table with the TatoolsPickerPreset row type, or one from the classic picker."), FText::FromString(Table->GetName()), FText::FromString(RowStruct->GetName())).ToString();
				return false;
			}
			Preset.Name = TatoolsPresets::ReadString(RowStruct, Row.Value, TEXT("profileName"));
		}
		if (Preset.Name.TrimStartAndEnd().IsEmpty())
		{
			Preset.Name = Row.Key.ToString();
		}
		Preset.Name = MakeUniqueName(Preset.Name);
		if (!SavePreset(Preset, OutError))
		{
			return false;
		}
		OutNames.Add(Preset.Name);
	}
	if (OutNames.Num() == 0)
	{
		OutError = LOCTEXT("MsgTheDataTableHasNoRows", "The Data Table has no rows.").ToString();
		return false;
	}
	return true;
}

bool UTatoolsPresetSubsystem::ExportToDataTable(const FString& Name, UDataTable* Table, FString& OutError) const
{
	const FTatoolsPickerPreset* Preset = FindPreset(Name);
	if (!Preset || !Table || Table->GetRowStruct() != FTatoolsPickerPreset::StaticStruct())
	{
		OutError = LOCTEXT("MsgPickADataTableThatUses", "Pick a Data Table that uses the TatoolsPickerPreset row type.").ToString();
		return false;
	}
	Table->Modify();
	Table->AddRow(FName(*Name), *Preset); // Replaces a row with the same name.
	Table->MarkPackageDirty();
	return true;
}

void UTatoolsPresetSubsystem::SetAutoSelectEnabled(bool bEnabled)
{
	bAutoSelect = bEnabled;
	SaveSettings();
	OnChanged.Broadcast();
}

void UTatoolsPresetSubsystem::SetPresetLocked(bool bInLocked)
{
	bLocked = bInLocked;
	SaveSettings();
	Rematch();
}

void UTatoolsPresetSubsystem::Rematch()
{
	NotifyRigChanged(CurrentRig.Get(), CurrentSkeleton);
}

int32 UTatoolsPresetSubsystem::ScorePreset(const FTatoolsPickerPreset& Preset, const FString& RigClass, const FSoftObjectPath& Skeleton, const TSet<FName>& RigControls)
{
	// A rig converted from a Blueprint to a rig asset only loses the _C, so presets keep working.
	auto WithoutSuffix = [](FString Path)
	{
		Path.RemoveFromEnd(TEXT("_C"));
		return Path;
	};
	for (const FSoftClassPath& Path : Preset.ControlRigs)
	{
		if (!RigClass.IsEmpty() && WithoutSuffix(Path.ToString()) == WithoutSuffix(RigClass))
		{
			return 3000;
		}
	}
	if (!Skeleton.IsNull() && Preset.Skeletons.Contains(Skeleton))
	{
		return 2000;
	}
	if (Preset.bMatchByControls && RigControls.Num() > 0)
	{
		// Extra pages and switches are often for parts that only some rigs have, such as toes.
		TSet<FName> Wanted;
		for (const FTatoolsPickerButton& Button : Preset.Buttons)
		{
			if (Button.Page.IsEmpty() && Button.Kind == ETatoolsButtonKind::Select)
			{
				Wanted.Append(Button.Controls);
			}
		}
		if (Wanted.Num() == 0)
		{
			Wanted = Preset.GetButtonControls();
		}
		const int32 Found = Wanted.Intersect(RigControls).Num();
		// Five controls keeps a nearly empty preset from fitting everything.
		if (Found >= 5 && Found >= FMath::CeilToInt32(Wanted.Num() * 0.9f))
		{
			return 1000 + Found;
		}
	}
	return 0;
}

void UTatoolsPresetSubsystem::NotifyRigChanged(UControlRig* Rig, const FSoftObjectPath& Skeleton)
{
	CurrentRig = Rig;
	CurrentSkeleton = Skeleton;
	CurrentRigClass = Rig ? TatoolsPrivate::GetRigPath(*Rig) : FString();
	MatchState = ETatoolsMatch::None;
	Conflicts.Reset();
	if (!Rig || !bAutoSelect || bLocked)
	{
		OnChanged.Broadcast();
		return;
	}

	TSet<FName> RigControls;
	if (const URigHierarchy* Hierarchy = Rig->GetHierarchy())
	{
		for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Control))
		{
			RigControls.Add(Key.Name);
		}
	}

	int32 BestScore = 0;
	TArray<FString> Best;
	for (const TPair<FString, FEntry>& Pair : Presets)
	{
		const int32 Score = ScorePreset(Pair.Value.Preset, CurrentRigClass, Skeleton, RigControls);
		if (Score > BestScore)
		{
			BestScore = Score;
			Best.Reset();
		}
		if (Score > 0 && Score == BestScore)
		{
			Best.Add(Pair.Key);
		}
	}

	// What the user picked for this rig earlier always wins.
	if (const FString* Chosen = ChosenByRig.Find(CurrentRigClass))
	{
		if (Presets.Contains(*Chosen))
		{
			Best = { *Chosen };
		}
	}

	if (Best.Num() == 1)
	{
		MatchState = ETatoolsMatch::Matched;
		ActiveName = Best[0];
		SaveSettings();
	}
	else if (Best.Num() > 1)
	{
		Best.Sort();
		// Already on one of them: nothing to decide.
		MatchState = Best.Contains(ActiveName) ? ETatoolsMatch::Matched : ETatoolsMatch::Conflict;
		Conflicts = MatchState == ETatoolsMatch::Conflict ? Best : TArray<FString>();
	}
	else
	{
		MatchState = ETatoolsMatch::NoPreset;
	}
	OnChanged.Broadcast();
}

#undef LOCTEXT_NAMESPACE
