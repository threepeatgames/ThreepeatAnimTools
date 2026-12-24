// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "STatoolsPickerCanvas.h"
#include "TatoolsPickerPreset.h"
#include "TatoolsPresetSubsystem.h"
#include "TatoolsRigSnapshot.h"
#include "TatoolsSequencerUtils.h"
#include "UObject/StructOnScope.h"
#include "Widgets/SCompoundWidget.h"

class IStructureDetailsView;
class SWrapBox;
struct FPropertyChangedEvent;

/** The Tatools Preset Picker window. */
class STatoolsPickerPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STatoolsPickerPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STatoolsPickerPanel() override;

private:
	// Layout
	TSharedRef<SWidget> MakeToolbar();
	TSharedRef<SWidget> MakePresetMenu();
	TSharedRef<SWidget> MakeFileMenu();
	TSharedRef<SWidget> MakeBackgroundMenu();
	TSharedRef<SWidget> MakeEditPanel();
	TSharedRef<SWidget> MakeLoopPanel();
	TSharedRef<SWidget> MakeInsertPanel();
	TSharedRef<SWidget> MakeButton(const FText& Label, const FText& ToolTip, TFunction<void()> Action);
	TSharedRef<IStructureDetailsView> MakeDetails(const TSharedRef<FStructOnScope>& Data);
	void RebuildSelectionSets();

	// Rig
	EActiveTimerReturnType UpdateRig(double, float);
	void SelectControls(const TArray<FName>& Controls, ETatoolsSelectMode Mode);
	void MirrorSelection();
	FText GetStatusText() const;

	// Preset
	void ReloadFromSubsystem();
	void PushUndo();
	void Undo();
	void SaveWorking();
	void EditPreset(TFunctionRef<bool(FTatoolsPickerPreset&, FString&)> Edit);
	void NewPreset();
	void DuplicatePreset();
	void DeletePreset();
	void ImportFile();
	void ExportFile();
	void ImportTable();
	void ExportTable();
	void TakeSnapshot(bool bPlaceButtons);
	void AddButton();
	void OnPickedButtonsChanged();
	void OnButtonDetailsChanged(const FPropertyChangedEvent& Event);
	void OnPresetDetailsChanged(const FPropertyChangedEvent& Event);

	static void Notify(const FString& Message, bool bSuccess);

	TWeakObjectPtr<UTatoolsPresetSubsystem> Subsystem;
	TSharedPtr<FTatoolsPickerPreset> Working;
	TArray<FTatoolsPickerPreset> UndoStack;
	bool bEditMode = false;
	bool bSaving = false;

	TatoolsPrivate::FRigInfo CurrentRig;
	bool bHadRig = false;
	TArray<FName> CurrentSelection;
	TatoolsPrivate::FSnapshotOptions SnapshotOptions;

	TSharedPtr<STatoolsPickerCanvas> Canvas;
	TSharedPtr<SWrapBox> SelectionSetBox;
	TSharedPtr<IStructureDetailsView> ButtonDetails;
	TSharedPtr<IStructureDetailsView> PresetDetails;
	TSharedPtr<FStructOnScope> ButtonData;
	TSharedPtr<FStructOnScope> PresetData;
	TSharedPtr<FStructOnScope> LoopData;
	TSharedPtr<FStructOnScope> InsertData;
	FSoftObjectPath ClipPath;
};
