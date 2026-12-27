// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "STatoolsPickerCanvas.h"
#include "ScopedTransaction.h"
#include "TatoolsPickerPreset.h"
#include "TatoolsPoseLibrary.h"
#include "TatoolsPresetSubsystem.h"
#include "TatoolsRigSnapshot.h"
#include "TatoolsSequencerUtils.h"
#include "UObject/StructOnScope.h"
#include "Widgets/SCompoundWidget.h"

class IStructureDetailsView;
class SBox;
class SCanvas;
class SSplitter;
class SVerticalBox;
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
	/** The character with the helper buttons around it, where the classic picker has them. */
	TSharedRef<SWidget> MakePicker();
	void AddHelpers(SCanvas& Frame);
	TSharedRef<SWidget> MakeHelperButton(const FText& Label, const FText& ToolTip, TFunction<void()> Action);
	TSharedRef<SWidget> MakePageMenu();
	FText GetPageLabel(const FString& Page) const;
	void SetEditMode(bool bOn);
	/** Gives the helpers columns of their own when buttons of the preset are in their places. */
	void UpdateHelperLayout();
	TSharedRef<SWidget> MakeRigMenu();
	TSharedRef<SWidget> MakeLoopPanel();
	TSharedRef<SWidget> MakeInsertPanel();
	TSharedRef<SWidget> MakePosePanel();
	TSharedRef<SWidget> MakeBlockingPanel();
	TSharedRef<SWidget> MakeCleanUpPanel();
	TSharedRef<SWidget> MakeBatchPanel();
	TSharedRef<SWidget> MakeButton(const FText& Label, const FText& ToolTip, TFunction<void()> Action);
	TSharedRef<IStructureDetailsView> MakeDetails(const TSharedRef<FStructOnScope>& Data);
	void RebuildSelectionSets();
	void RebuildPoses();

	// Rig
	EActiveTimerReturnType UpdateRig(double, float);
	void SelectControls(const TArray<FName>& Controls, ETatoolsSelectMode Mode);
	void MirrorSelection();
	void SetControlValues(const TArray<FName>& Controls, float Value, bool bFinished);
	void MirrorPose();
	void SavePose();
	void ProcessClips();
	FText GetStatusText() const;

	// Helpers of the classic picker, in STatoolsPickerHelpers.cpp
	void ChooseRig(const TatoolsPrivate::FRigInfo& Info);
	void SelectRigActor();
	void SelectWholeRig(bool bWithRoot);
	TArray<FName> GetSelectedControls() const;
	void OnSelectionSetClicked(int32 Index);
	void RenameSelectionSet(int32 Index, const FString& Name);
	void AddSelectionSet();
	/** Shots and levels kept on buttons, saved for this user and project. */
	static TArray<FString> LoadFavorites(bool bLevels);
	void RebuildFavorites(bool bLevels);
	void OnFavoriteClicked(bool bLevels, int32 Index);
	void OpenFavorite(bool bLevels, const FString& Path);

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
	/** The rig last picked from the list of characters. */
	TatoolsPrivate::FRigInfo ChosenRig;
	TArray<FName> CurrentSelection;
	TatoolsPrivate::FSnapshotOptions SnapshotOptions;

	TSharedPtr<STatoolsPickerCanvas> Canvas;
	TSharedPtr<SSplitter> Splitter;
	TSharedPtr<SVerticalBox> SelectionSetBox;
	/** Sets with names too long for half a row, under All, Body and Mirror. */
	TSharedPtr<SVerticalBox> LongSetBox;
	TSharedPtr<SVerticalBox> SequenceBox;
	TSharedPtr<SVerticalBox> LevelBox;
	/** False: the preset leaves room around the character, as the classic picker does. */
	bool bHelperColumns = false;
	/** The selection set whose name is being typed. */
	int32 RenamingSet = INDEX_NONE;
	/** The set buttons are made again once the mouse button is up. */
	bool bSetsWaitForMouse = false;
	TSharedPtr<IStructureDetailsView> ButtonDetails;
	TSharedPtr<IStructureDetailsView> PresetDetails;
	TSharedPtr<FStructOnScope> ButtonData;
	TSharedPtr<FStructOnScope> PresetData;
	TSharedPtr<FStructOnScope> LoopData;
	TSharedPtr<FStructOnScope> InsertData;
	FSoftObjectPath ClipPath;

	/** A saved pose with the picture for its tile. The brush needs a fixed address while Slate draws it. */
	struct FPoseTile
	{
		FTatoolsPose Pose;
		TStrongObjectPtr<UTexture2D> Texture;
		FSlateBrush Brush;
	};
	TArray<TSharedRef<FPoseTile>> PoseTiles;
	TSharedPtr<SWrapBox> PoseBox;
	FTatoolsPose CopiedPose;
	FString PoseName;
	TSharedPtr<FStructOnScope> BlockingData;
	TSharedPtr<FStructOnScope> FootData;
	TSharedPtr<FStructOnScope> BatchData;
	float SmoothCutoffHz = 8.f;
	float ReduceTolerance = 0.1f;
	/** Open while a slider is dragged, so one drag is one undo step. */
	TUniquePtr<FScopedTransaction> SliderTransaction;
};
