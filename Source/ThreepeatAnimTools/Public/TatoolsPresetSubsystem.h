// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TatoolsPickerPreset.h"

#include "TatoolsPresetSubsystem.generated.h"

class UControlRig;
class UDataTable;

/** Why the active preset is what it is. Shown in the picker. */
UENUM(BlueprintType)
enum class ETatoolsMatch : uint8
{
	/** Nothing to match yet, or auto select is off. */
	None,
	/** One preset fits the rig. */
	Matched,
	/** Several presets fit equally well, so the choice is left to the user. */
	Conflict,
	/** No preset fits the rig. */
	NoPreset,
	/** The preset is locked. */
	Locked
};

/**
 * Loads, saves and picks presets.
 *
 * Project presets live in <Project>/Config/Tatools/Presets, one .tatools.json per preset, so they can go
 * in source control. Presets that ship with the plugin are read from its Resources/Presets folder and are
 * copied into the project the first time they are changed.
 */
UCLASS()
class THREEPEATANIMTOOLS_API UTatoolsPresetSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/** Reads all presets from disk again. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	void ReloadPresets();

	UFUNCTION(BlueprintPure, Category = "Tatools|Presets")
	TArray<FString> GetPresetNames() const;

	UFUNCTION(BlueprintPure, Category = "Tatools|Presets")
	FString GetActivePresetName() const { return ActiveName; }

	const FTatoolsPickerPreset* FindPreset(const FString& Name) const;
	const FTatoolsPickerPreset* GetActivePreset() const { return FindPreset(ActiveName); }

	/** Makes a preset active. The choice is remembered for the current rig and settles later conflicts. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool SetActivePreset(const FString& Name);

	/** Adds or replaces a preset and saves it to the project. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool SavePreset(const FTatoolsPickerPreset& Preset, FString& OutError);

	/** Deletes a project preset. A plugin preset it replaced becomes visible again. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool DeletePreset(const FString& Name, FString& OutError);

	/** Saves a preset under a new name and removes the old one. */
	bool RenamePreset(const FString& OldName, const FString& NewName, FString& OutError);

	/** True when the preset only exists in the plugin folder and so cannot be deleted. */
	bool IsBuiltIn(const FString& Name) const;

	/** Returns Base, or Base with a number after it when that name is taken. */
	FString MakeUniqueName(const FString& Base) const;

	/** Reads a .tatools.json file and adds it. A preset with the same name is kept: the new one gets a number. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool ImportPreset(const FString& FilePath, FString& OutName, FString& OutError);

	/** Writes one self-contained .tatools.json file, background picture included. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool ExportPreset(const FString& Name, const FString& FilePath, FString& OutError) const;

	/**
	 * Adds every row of a Data Table as a preset. Takes tables with the TatoolsPickerPreset row type, and
	 * tables made for the classic picker (their selection sets are added to a copy of the active preset).
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool ImportFromDataTable(const UDataTable* Table, TArray<FString>& OutNames, FString& OutError);

	/** Writes a preset as a row of a Data Table with the TatoolsPickerPreset row type. The asset is left unsaved. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	bool ExportToDataTable(const FString& Name, UDataTable* Table, FString& OutError) const;

	UFUNCTION(BlueprintPure, Category = "Tatools|Presets")
	bool IsAutoSelectEnabled() const { return bAutoSelect; }

	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	void SetAutoSelectEnabled(bool bEnabled);

	/** While locked, the active preset stays whatever is selected in the editor. */
	UFUNCTION(BlueprintPure, Category = "Tatools|Presets")
	bool IsPresetLocked() const { return bLocked; }

	UFUNCTION(BlueprintCallable, Category = "Tatools|Presets")
	void SetPresetLocked(bool bInLocked);

	/** Tells the subsystem which rig is in use. Switches preset if auto select is on, unlocked, and one preset fits best. */
	void NotifyRigChanged(UControlRig* Rig, const FSoftObjectPath& Skeleton);

	ETatoolsMatch GetMatchState() const { return bLocked ? ETatoolsMatch::Locked : MatchState; }

	/** The presets that tie when GetMatchState() is Conflict. */
	const TArray<FString>& GetConflicts() const { return Conflicts; }

	/** Fires when presets are added, changed or removed, and when the active one changes. */
	FSimpleMulticastDelegate OnChanged;

	static FString GetProjectPresetFolder();
	static bool PresetToJson(const FTatoolsPickerPreset& Preset, FString& OutJson);
	static bool PresetFromJson(const FString& Json, FTatoolsPickerPreset& OutPreset, FString& OutError);

private:
	struct FEntry
	{
		FTatoolsPickerPreset Preset;
		/** Where it was read from or saved to. The file name need not match the preset name. */
		FString File;
		bool bBuiltIn = false;
	};

	void LoadFolder(const FString& Folder, bool bBuiltIn);
	FString GetProjectFile(const FString& Name) const;
	void SetActiveInternal(const FString& Name);
	void SaveSettings() const;

	/** 0 means no match. */
	static int32 ScorePreset(const FTatoolsPickerPreset& Preset, const FString& RigClass, const FSoftObjectPath& Skeleton, const TSet<FName>& RigControls);

	TMap<FString, FEntry> Presets;
	FString ActiveName;
	bool bAutoSelect = true;
	bool bLocked = false;
	ETatoolsMatch MatchState = ETatoolsMatch::None;
	TArray<FString> Conflicts;

	/** Rig class path of the rig last passed to NotifyRigChanged. */
	FString CurrentRigClass;
	TWeakObjectPtr<UControlRig> CurrentRig;
	FSoftObjectPath CurrentSkeleton;

	/** Picks the preset for the current character again, after something other than the character changed. */
	void Rematch();
	/** Rig class path to the preset the user picked for it. */
	TMap<FString, FString> ChosenByRig;
};
