// Copyright Threepeat LLC, 2024. All Rights Reserved.

// The helper buttons of the classic picker, as part of the preset picker: selection sets that are filled and
// renamed with a click, the character list, pose and key buttons, curve filters, and level and sequence buttons.

#include "STatoolsPickerPanel.h"
#include "ThreepeatAnimToolsBPLibrary.h"

#include "ControlRig.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Rigs/RigHierarchy.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TatoolsPickerHelpers"

namespace TatoolsHelpers
{
	static constexpr int32 MinFavorites = 2;
	static const TCHAR* ConfigSection = TEXT("Tatools");

	static const TCHAR* GetConfigKey(bool bLevels)
	{
		return bLevels ? TEXT("FavoriteLevel") : TEXT("FavoriteSequence");
	}
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeHelpers()
{
	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	auto AddRow = [&Rows](const FText& Label) -> TSharedRef<SWrapBox>
	{
		const TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
		Rows->AddSlot().AutoHeight().Padding(6.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 4.f, 6.f, 0.f)
			[
				SNew(SBox).WidthOverride(52.f)[ SNew(STextBlock).Text(Label) ]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)[ Row ]
		];
		return Row;
	};
	auto Add = [this](const TSharedRef<SWrapBox>& Row, const FText& Label, const FText& ToolTip, TFunction<void()> Action)
	{
		Row->AddSlot()[ MakeButton(Label, ToolTip, MoveTemp(Action)) ];
	};
	/** A button for a pose function. Shows what the function reports. */
	auto AddPose = [&Add](const TSharedRef<SWrapBox>& Row, const FText& Label, const FText& ToolTip, TFunction<bool(FString&)> Action)
	{
		Add(Row, Label, ToolTip, [Action = MoveTemp(Action)]()
		{
			FString Message;
			const bool bOk = Action(Message);
			Notify(Message, bOk);
		});
	};

	const TSharedRef<SWrapBox> Select = AddRow(LOCTEXT("SelectRow", "Select"));
	Add(Select, LOCTEXT("SelectAll", "All"), LOCTEXT("SelectAllTip", "Select every control of the rig."), [this]() { SelectWholeRig(true); });
	Add(Select, LOCTEXT("SelectBody", "Body"), LOCTEXT("SelectBodyTip", "Select every control except root, global and body offset."), [this]() { SelectWholeRig(false); });
	Add(Select, LOCTEXT("Mirror", "Mirror"), LOCTEXT("MirrorTip", "Select the same controls on the other side."), [this]() { MirrorSelection(); });
	Add(Select, LOCTEXT("SelectRig", "Select rig"), LOCTEXT("SelectRigTip", "Select this character in the level, and its Control Rig track in Sequencer."), [this]() { SelectRigActor(); });

	const TSharedRef<SWrapBox> Pose = AddRow(LOCTEXT("PoseRow", "Pose"));
	AddPose(Pose, LOCTEXT("CopyPose", "Copy"), LOCTEXT("CopyPoseTip", "Copy the pose. With controls selected, only those are copied."),
		[this](FString& Message) { return UTatoolsPoseLibrary::CopyPose(CopiedPose, Message); });
	AddPose(Pose, LOCTEXT("PastePose", "Paste"), LOCTEXT("PastePoseTip", "Key the copied pose at the playhead. With controls selected, only those change."),
		[this](FString& Message) { return UTatoolsPoseLibrary::PastePose(CopiedPose, false, Message); });
	AddPose(Pose, LOCTEXT("PasteMirrored", "Paste mirrored"), LOCTEXT("PasteMirroredTip", "Key the copied pose with left and right swapped."),
		[this](FString& Message) { return UTatoolsPoseLibrary::PastePose(CopiedPose, true, Message); });
	Add(Pose, LOCTEXT("MirrorPose", "Mirror pose"), LOCTEXT("MirrorPoseTip", "Swap left and right at the playhead."), [this]() { MirrorPose(); });

	const TSharedRef<SWrapBox> Keys = AddRow(LOCTEXT("KeyRow", "Key"));
	AddPose(Keys, LOCTEXT("KeySelected", "Key selected"), LOCTEXT("KeySelectedTip", "Key the selected controls at the playhead."),
		[](FString& Message) { return UTatoolsPoseLibrary::KeyControls(true, Message); });
	AddPose(Keys, LOCTEXT("KeyAll", "Key whole rig"), LOCTEXT("KeyAllTip", "Key every control at the playhead."),
		[](FString& Message) { return UTatoolsPoseLibrary::KeyControls(false, Message); });
	AddPose(Keys, LOCTEXT("SwitchIKFK", "Switch IK/FK"), LOCTEXT("SwitchIKFKTip", "Switch the selected arm or leg between IK and FK at the playhead without changing the pose."),
		[](FString& Message) { return UTatoolsPoseLibrary::SwitchIKFK(Message); });

	const TSharedRef<SWrapBox> Filters = AddRow(LOCTEXT("FilterRow", "Filter"));
	Add(Filters, LOCTEXT("AlignFirst", "Align to first"), LOCTEXT("AlignFirstTip", "Moves each curve so that the keys selected in the Curve Editor line up with the first one."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteAlignToKeyFilter(true); });
	Add(Filters, LOCTEXT("AlignLast", "Align to last"), LOCTEXT("AlignLastTip", "Moves each curve so that the keys selected in the Curve Editor line up with the last one."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteAlignToKeyFilter(false); });
	Add(Filters, LOCTEXT("ShiftFirst", "Shift first to now"), LOCTEXT("ShiftFirstTip", "Moves the keys selected in the Curve Editor in time, so that the first one is at the playhead."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteShiftKeysFilter(true); });
	Add(Filters, LOCTEXT("ShiftLast", "Shift last to now"), LOCTEXT("ShiftLastTip", "Moves the keys selected in the Curve Editor in time, so that the last one is at the playhead."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteShiftKeysFilter(false); });
	Add(Filters, LOCTEXT("Euler", "Euler"), LOCTEXT("EulerTip", "Takes the flips out of the rotation keys selected in the Curve Editor."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteEulerFilter(); });

	SequenceBox = AddRow(LOCTEXT("SequenceRow", "Shots"));
	LevelBox = AddRow(LOCTEXT("LevelRow", "Levels"));
	RebuildFavorites(false);
	RebuildFavorites(true);

	return SNew(SExpandableArea)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("Helpers", "Helpers")) ]
		.BodyContent()[ Rows ];
}

// ------------------------------------------------------------------------------------ Characters

TSharedRef<SWidget> STatoolsPickerPanel::MakeRigMenu()
{
	FMenuBuilder Menu(true, nullptr);
	const TArray<TatoolsPrivate::FRigInfo> Rigs = TatoolsPrivate::GetRigs();
	for (const TatoolsPrivate::FRigInfo& Info : Rigs)
	{
		Menu.AddMenuEntry(FText::FromString(Info.GetLabel()), FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction::CreateSPLambda(this, [this, Info]() { ChooseRig(Info); }),
				FCanExecuteAction(),
				FIsActionChecked::CreateSPLambda(this, [this, Info]() { return CurrentRig.Rig == Info.Rig; })),
			NAME_None, EUserInterfaceActionType::RadioButton);
	}
	if (Rigs.Num() == 0)
	{
		Menu.AddMenuEntry(LOCTEXT("NoRigs", "No Control Rig in the open Level Sequence"), FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
	}
	return Menu.MakeWidget();
}

void STatoolsPickerPanel::ChooseRig(const TatoolsPrivate::FRigInfo& Info)
{
	// Selected controls decide which rig is in use, so those of the other characters have to go.
	for (const TatoolsPrivate::FRigInfo& Other : TatoolsPrivate::GetRigs())
	{
		if (Other.Rig.IsValid() && Other.Rig != Info.Rig && Other.Rig->CurrentControlSelection().Num() > 0)
		{
			Other.Rig->ClearControlSelection();
		}
	}
	ChosenRig = Info;
	if (AActor* Actor = Info.GetActor())
	{
		GEditor->SelectNone(false, true);
		GEditor->SelectActor(Actor, true, true);
	}
}

void STatoolsPickerPanel::SelectRigActor()
{
	if (AActor* Actor = CurrentRig.GetActor())
	{
		const TSharedPtr<ISequencer> Sequencer = TatoolsPrivate::GetActiveSequencer();
		if (Sequencer.IsValid())
		{
			// Before the actor, because emptying Sequencer's selection deselects the actor too.
			Sequencer->EmptySelection();
		}
		GEditor->SelectNone(false, true);
		GEditor->SelectActor(Actor, true, true);
		if (Sequencer.IsValid() && CurrentRig.Track.IsValid())
		{
			// After the actor, because Sequencer follows what is selected in the level.
			Sequencer->SelectTrack(CurrentRig.Track.Get());
		}
	}
	else
	{
		Notify(LOCTEXT("NoCharacter", "Open a Level Sequence with a Control Rig character first.").ToString(), false);
	}
}

void STatoolsPickerPanel::SelectWholeRig(bool bWithRoot)
{
	const UControlRig* Rig = CurrentRig.Rig.Get();
	const URigHierarchy* Hierarchy = Rig ? Rig->GetHierarchy() : nullptr;
	if (!Hierarchy)
	{
		return;
	}
	static const TSet<FName> RootControls = { TEXT("root_ctrl"), TEXT("global_ctrl"), TEXT("body_offset_ctrl") };
	TArray<FName> Controls;
	for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Control))
	{
		// With channels, as in the classic picker. Body has to keep the IK/FK switches, which are channels of body offset.
		if (bWithRoot || !RootControls.Contains(TatoolsPrivate::WithoutModule(Key.Name)))
		{
			Controls.Add(Key.Name);
		}
	}
	SelectControls(Controls, ETatoolsSelectMode::Replace);
}

// -------------------------------------------------------------------------------- Selection sets

TArray<FName> STatoolsPickerPanel::GetSelectedControls() const
{
	// Asks the rig: CurrentSelection is refreshed by a timer, so it can be old right after a click.
	const UControlRig* Rig = CurrentRig.Rig.Get();
	return Rig ? Rig->CurrentControlSelection() : TArray<FName>();
}

void STatoolsPickerPanel::RebuildSelectionSets()
{
	if (bSetsWaitForMouse)
	{
		return;
	}
	auto IsMouseDown = []() { return FSlateApplication::Get().GetPressedMouseButtons().Num() > 0; };
	if (IsMouseDown())
	{
		// Clicking a set ends the typing of a name. New buttons now would take away the one being clicked.
		bSetsWaitForMouse = true;
		RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this, IsMouseDown](double, float)
		{
			if (IsMouseDown())
			{
				return EActiveTimerReturnType::Continue;
			}
			bSetsWaitForMouse = false;
			RebuildSelectionSets();
			return EActiveTimerReturnType::Stop;
		}));
		return;
	}
	SelectionSetBox->ClearChildren();
	for (int32 Index = 0; Index < Working->SelectionSets.Num(); ++Index)
	{
		const FTatoolsSelectionSet& Set = Working->SelectionSets[Index];
		if (Index == RenamingSet)
		{
			TSharedPtr<SEditableTextBox> TextBox;
			SelectionSetBox->AddSlot()
			[
				SNew(SBox).MinDesiredWidth(90.f)
				[
					SAssignNew(TextBox, SEditableTextBox)
					.Text(FText::FromString(Set.Name))
					.SelectAllTextWhenFocused(true)
					.OnTextCommitted_Lambda([this, Index](const FText& Text, ETextCommit::Type Type)
					{
						// Rebuilding removes this box, which commits it a second time.
						if (RenamingSet == Index)
						{
							RenamingSet = INDEX_NONE;
							RenameSelectionSet(Index, Type == ETextCommit::OnCleared ? FString() : Text.ToString());
						}
					})
				]
			];
			// The box can take the keyboard once it has been drawn.
			RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateLambda([Weak = TWeakPtr<SEditableTextBox>(TextBox)](double, float)
			{
				if (const TSharedPtr<SEditableTextBox> Box = Weak.Pin())
				{
					FSlateApplication::Get().SetKeyboardFocus(Box, EFocusCause::SetDirectly);
				}
				return EActiveTimerReturnType::Stop;
			}));
			continue;
		}
		SelectionSetBox->AddSlot()
		[
			SNew(SButton)
			.Text(FText::FromString(Set.Name))
			.ButtonColorAndOpacity(Set.Color)
			.ToolTipText(FText::Format(LOCTEXT("SetTip", "{0}: {1} controls\n\nClick to select.\nShift+click adds them to the selection, Ctrl+Shift+click takes them out.\nCtrl+click fills this set with the controls selected now.\nAlt+click renames it."),
				FText::FromString(Set.Name), FText::AsNumber(Set.Controls.Num())))
			.OnClicked_Lambda([this, Index]()
			{
				OnSelectionSetClicked(Index);
				return FReply::Handled();
			})
		];
	}
	SelectionSetBox->AddSlot()
	[
		MakeButton(LOCTEXT("NewSet", "+"), LOCTEXT("NewSetTip", "New selection set with the controls selected now."), [this]() { AddSelectionSet(); })
	];
}

void STatoolsPickerPanel::OnSelectionSetClicked(int32 Index)
{
	if (!Working->SelectionSets.IsValidIndex(Index))
	{
		return;
	}
	const FModifierKeysState Keys = FSlateApplication::Get().GetModifierKeys();
	if (Keys.IsAltDown())
	{
		RenamingSet = Index;
		RebuildSelectionSets();
	}
	else if (Keys.IsControlDown() && !Keys.IsShiftDown())
	{
		const TArray<FName> Controls = GetSelectedControls();
		if (Controls.Num() == 0)
		{
			Notify(LOCTEXT("SelectForSet", "Select some controls on the rig first.").ToString(), false);
			return;
		}
		PushUndo();
		Working->SelectionSets[Index].Controls = Controls;
		const FText Message = FText::Format(LOCTEXT("SetFilled", "{0} now has {1} controls."), FText::FromString(Working->SelectionSets[Index].Name), FText::AsNumber(Controls.Num()));
		SaveWorking();
		Notify(Message.ToString(), true);
	}
	else
	{
		// A copy: selecting can change the preset in use.
		const TArray<FName> Controls = Working->SelectionSets[Index].Controls;
		SelectControls(Controls, !Keys.IsShiftDown() ? ETatoolsSelectMode::Replace : Keys.IsControlDown() ? ETatoolsSelectMode::Remove : ETatoolsSelectMode::Add);
	}
}

void STatoolsPickerPanel::RenameSelectionSet(int32 Index, const FString& Name)
{
	const FString Clean = Name.TrimStartAndEnd();
	if (Working->SelectionSets.IsValidIndex(Index) && !Clean.IsEmpty() && Clean != Working->SelectionSets[Index].Name)
	{
		PushUndo();
		Working->SelectionSets[Index].Name = Clean;
		SaveWorking();
	}
	else
	{
		RebuildSelectionSets();
	}
}

void STatoolsPickerPanel::AddSelectionSet()
{
	const TArray<FName> Controls = GetSelectedControls();
	if (Controls.Num() == 0)
	{
		Notify(LOCTEXT("SelectForSet", "Select some controls on the rig first.").ToString(), false);
		return;
	}
	PushUndo();
	const int32 Number = Working->SelectionSets.Num() + 1;
	FTatoolsSelectionSet& Set = Working->SelectionSets.AddDefaulted_GetRef();
	Set.Name = FText::Format(LOCTEXT("SetName", "Set {0}"), Number).ToString();
	Set.Controls = Controls;
	Set.Color = FLinearColor::MakeFromHSV8(uint8(Number * 47), 150, 130);
	RenamingSet = Number - 1; // Ready to type a better name.
	SaveWorking();
}

// ---------------------------------------------------------------------------- Shots and levels

TArray<FString> STatoolsPickerPanel::LoadFavorites(bool bLevels)
{
	TArray<FString> Paths;
	GConfig->GetArray(TatoolsHelpers::ConfigSection, TatoolsHelpers::GetConfigKey(bLevels), Paths, GEditorPerProjectIni);
	Paths.RemoveAll([](const FString& Path) { return Path.IsEmpty(); });
	return Paths;
}

void STatoolsPickerPanel::RebuildFavorites(bool bLevels)
{
	const TSharedPtr<SWrapBox>& Box = bLevels ? LevelBox : SequenceBox;
	Box->ClearChildren();
	const TArray<FString> Paths = LoadFavorites(bLevels);
	// Always one free button, so there is no limit.
	const int32 Count = FMath::Max(TatoolsHelpers::MinFavorites, Paths.Num() + 1);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const bool bSet = Paths.IsValidIndex(Index);
		const FText Label = bSet ? FText::FromString(FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Paths[Index]))) : LOCTEXT("EmptyFavorite", "Ctrl+click to set");
		const FText ToolTip = bSet
			? FText::Format(LOCTEXT("FavoriteTip", "{0}\n\nClick to open.\nCtrl+click puts the open one here instead.\nAlt+click empties this button."), FText::FromString(Paths[Index]))
			: bLevels ? LOCTEXT("EmptyLevelTip", "Ctrl+click puts the open level here.") : LOCTEXT("EmptySequenceTip", "Ctrl+click puts the open Level Sequence here.");
		Box->AddSlot()[ MakeButton(Label, ToolTip, [this, bLevels, Index]() { OnFavoriteClicked(bLevels, Index); }) ];
	}
}

void STatoolsPickerPanel::OnFavoriteClicked(bool bLevels, int32 Index)
{
	TArray<FString> Paths = LoadFavorites(bLevels);
	const FModifierKeysState Keys = FSlateApplication::Get().GetModifierKeys();
	if (!Keys.IsControlDown() && !Keys.IsAltDown())
	{
		if (Paths.IsValidIndex(Index))
		{
			OpenFavorite(bLevels, Paths[Index]);
		}
		else
		{
			Notify((bLevels ? LOCTEXT("SetLevelFirst", "Open a level and Ctrl+click this button to keep it here.") : LOCTEXT("SetSequenceFirst", "Open a Level Sequence and Ctrl+click this button to keep it here.")).ToString(), false);
		}
		return;
	}

	if (Keys.IsAltDown())
	{
		if (!Paths.IsValidIndex(Index))
		{
			return;
		}
		Paths.RemoveAt(Index);
	}
	else
	{
		FString Path;
		if (bLevels)
		{
			const UWorld* World = GEditor->GetEditorWorldContext().World();
			Path = World ? World->GetPathName() : FString();
		}
		else
		{
			const ULevelSequence* Sequence = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence();
			Path = Sequence ? Sequence->GetPathName() : FString();
		}
		if (Path.IsEmpty() || !FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Path)))
		{
			Notify((bLevels ? LOCTEXT("SaveLevelFirst", "Save the level first.") : LOCTEXT("OpenSequenceFirst", "Open a saved Level Sequence first.")).ToString(), false);
			return;
		}
		if (Paths.IsValidIndex(Index))
		{
			Paths[Index] = Path;
		}
		else
		{
			Paths.Add(Path);
		}
	}
	GConfig->SetArray(TatoolsHelpers::ConfigSection, TatoolsHelpers::GetConfigKey(bLevels), Paths, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
	RebuildFavorites(bLevels);
}

void STatoolsPickerPanel::OpenFavorite(bool bLevels, const FString& Path)
{
	const FString Package = FPackageName::ObjectPathToPackageName(Path);
	FString File;
	if (!FPackageName::DoesPackageExist(Package) || !FPackageName::TryConvertLongPackageNameToFilename(Package, File, FPackageName::GetMapPackageExtension()))
	{
		Notify(FText::Format(LOCTEXT("FavoriteGone", "{0} was moved or deleted. Alt+click empties the button."), FText::FromString(Package)).ToString(), false);
		return;
	}
	if (!bLevels)
	{
		if (ULevelSequence* Sequence = LoadObject<ULevelSequence>(nullptr, *Path))
		{
			ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(Sequence);
		}
		return;
	}
	if (GEditor->PlayWorld)
	{
		Notify(LOCTEXT("StopPlaying", "Stop playing before you open another level.").ToString(), false);
		return;
	}
	// Loading a level throws away the open one, so ask about unsaved changes first. False means Cancel.
	if (FEditorFileUtils::SaveDirtyPackages(true, true, false))
	{
		FEditorFileUtils::LoadMap(File);
	}
}

#undef LOCTEXT_NAMESPACE
