// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "STatoolsPickerPanel.h"
#include "TatoolsLoopLibrary.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetToolsModule.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContentBrowserModule.h"
#include "ControlRig.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Engine/DataTable.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/DataTableFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IContentBrowserSingleton.h"
#include "IDesktopPlatform.h"
#include "IStructureDetailsView.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorModule.h"
#include "Rigs/RigHierarchy.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TatoolsPickerPanel"

namespace TatoolsPanel
{
	static constexpr int32 MaxUndo = 30;
	static const TCHAR* FileTypes = TEXT("Tatools preset (*.tatools.json)|*.tatools.json|JSON (*.json)|*.json");

	static const void* GetParentWindow(const TSharedRef<const SWidget>& Widget)
	{
		return FSlateApplication::Get().FindBestParentWindowHandleForDialogs(Widget);
	}

	/** "hand_l_ik_ctrl" to "hand_r_ik_ctrl" and back. Returns the same name when it has no side. */
	static FName MirrorName(const FName& Name)
	{
		static const TCHAR* const Pairs[][2] = { { TEXT("_l_"), TEXT("_r_") }, { TEXT("Left"), TEXT("Right") }, { TEXT("left"), TEXT("right") } };
		const FString Text = Name.ToString();
		for (const TCHAR* const (&Pair)[2] : Pairs)
		{
			if (Text.Contains(Pair[0], ESearchCase::CaseSensitive))
			{
				return FName(*Text.Replace(Pair[0], Pair[1], ESearchCase::CaseSensitive));
			}
			if (Text.Contains(Pair[1], ESearchCase::CaseSensitive))
			{
				return FName(*Text.Replace(Pair[1], Pair[0], ESearchCase::CaseSensitive));
			}
		}
		if (Text.EndsWith(TEXT("_l")) || Text.EndsWith(TEXT("_r")))
		{
			const TCHAR Side = Text[Text.Len() - 1];
			return FName(*(Text.LeftChop(1) + (Side == TEXT('l') ? TEXT("r") : Side == TEXT('L') ? TEXT("R") : Side == TEXT('r') ? TEXT("l") : TEXT("L"))));
		}
		return Name;
	}
}

void STatoolsPickerPanel::Construct(const FArguments& InArgs)
{
	Subsystem = GEditor ? GEditor->GetEditorSubsystem<UTatoolsPresetSubsystem>() : nullptr;
	Working = MakeShared<FTatoolsPickerPreset>();
	ButtonData = MakeShared<FStructOnScope>(FTatoolsPickerButton::StaticStruct());
	PresetData = MakeShared<FStructOnScope>(FTatoolsPickerPreset::StaticStruct());
	LoopData = MakeShared<FStructOnScope>(FTatoolsLoopSettings::StaticStruct());
	InsertData = MakeShared<FStructOnScope>(FTatoolsInsertSettings::StaticStruct());

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 0.f, 8.f, 4.f)
		[
			SNew(STextBlock).AutoWrapText(true).Text(this, &STatoolsPickerPanel::GetStatusText)
		]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SNew(SSplitter).Orientation(Orient_Vertical)
			+ SSplitter::Slot().Value(0.68f)
			[
				SAssignNew(Canvas, STatoolsPickerCanvas)
				.OnSelectControls(this, &STatoolsPickerPanel::SelectControls)
				.OnEditStarted(this, &STatoolsPickerPanel::PushUndo)
				.OnEdited(this, &STatoolsPickerPanel::SaveWorking)
				.OnUndo(this, &STatoolsPickerPanel::Undo)
				.OnPickedButtonsChanged(this, &STatoolsPickerPanel::OnPickedButtonsChanged)
			]
			+ SSplitter::Slot().Value(0.32f)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot().Padding(6.f)
				[
					SAssignNew(SelectionSetBox, SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f))
				]
				+ SScrollBox::Slot()
				[
					MakeEditPanel()
				]
				+ SScrollBox::Slot()
				[
					MakeLoopPanel()
				]
				+ SScrollBox::Slot()
				[
					MakeInsertPanel()
				]
			]
		]
	];

	if (Subsystem.IsValid())
	{
		Subsystem->OnChanged.AddSP(this, &STatoolsPickerPanel::ReloadFromSubsystem);
	}
	ReloadFromSubsystem();
	RegisterActiveTimer(0.2f, FWidgetActiveTimerDelegate::CreateSP(this, &STatoolsPickerPanel::UpdateRig));
}

STatoolsPickerPanel::~STatoolsPickerPanel()
{
	if (Subsystem.IsValid())
	{
		Subsystem->OnChanged.RemoveAll(this);
	}
}

// ------------------------------------------------------------------------------------------ Layout

TSharedRef<SWidget> STatoolsPickerPanel::MakeButton(const FText& Label, const FText& ToolTip, TFunction<void()> Action)
{
	return SNew(SButton)
		.Text(Label)
		.ToolTipText(ToolTip)
		.OnClicked_Lambda([Action = MoveTemp(Action)]()
		{
			Action();
			return FReply::Handled();
		});
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeToolbar()
{
	auto MakeToggle = [](const FText& Label, const FText& ToolTip, TFunction<bool()> Get, TFunction<void(bool)> Set) -> TSharedRef<SWidget>
	{
		return SNew(SCheckBox)
			.ToolTipText(ToolTip)
			.IsChecked_Lambda([Get = MoveTemp(Get)]() { return Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Set = MoveTemp(Set)](ECheckBoxState State) { Set(State == ECheckBoxState::Checked); })
			[
				SNew(STextBlock).Text(Label)
			];
	};

	return SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 4.f))
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(SComboButton)
			.ToolTipText(LOCTEXT("PresetTip", "The preset in use. Picking one here is remembered for the current rig."))
			.OnGetMenuContent(this, &STatoolsPickerPanel::MakePresetMenu)
			.ButtonContent()
			[
				SNew(STextBlock).Text_Lambda([this]() { return Working->Name.IsEmpty() ? LOCTEXT("NoPreset", "No preset") : FText::FromString(Working->Name); })
			]
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			MakeToggle(LOCTEXT("Lock", "Lock"), LOCTEXT("LockTip", "Keep this preset whatever you select in the editor."),
				[this]() { return Subsystem.IsValid() && Subsystem->IsPresetLocked(); },
				[this](bool bOn)
				{
					if (Subsystem.IsValid())
					{
						Subsystem->SetPresetLocked(bOn);
						bHadRig = false; // Match again on the next update.
					}
				})
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			MakeToggle(LOCTEXT("Auto", "Auto select"), LOCTEXT("AutoTip", "Switch to the matching preset when you select another character. When several fit equally well, you choose."),
				[this]() { return Subsystem.IsValid() && Subsystem->IsAutoSelectEnabled(); },
				[this](bool bOn)
				{
					if (Subsystem.IsValid())
					{
						Subsystem->SetAutoSelectEnabled(bOn);
						bHadRig = false;
					}
				})
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			MakeToggle(LOCTEXT("Edit", "Edit layout"), LOCTEXT("EditTip", "Move, add and change buttons. Drag to move, Shift to pick several, Delete to remove, arrow keys to nudge, Ctrl+Z to undo."),
				[this]() { return bEditMode; },
				[this](bool bOn)
				{
					bEditMode = bOn;
					Canvas->SetEditMode(bOn);
				})
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(SComboButton).OnGetMenuContent(this, &STatoolsPickerPanel::MakeFileMenu).ButtonContent()[ SNew(STextBlock).Text(LOCTEXT("File", "Preset")) ]
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(SComboButton).OnGetMenuContent(this, &STatoolsPickerPanel::MakeBackgroundMenu).ButtonContent()[ SNew(STextBlock).Text(LOCTEXT("Background", "Background")) ]
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			MakeButton(LOCTEXT("SelectAll", "All"), LOCTEXT("SelectAllTip", "Select every control that has a button."), [this]() { SelectControls(Working->GetButtonControls().Array(), ETatoolsSelectMode::Replace); })
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			MakeButton(LOCTEXT("Mirror", "Mirror"), LOCTEXT("MirrorTip", "Select the same controls on the other side."), [this]() { MirrorSelection(); })
		];
}

TSharedRef<SWidget> STatoolsPickerPanel::MakePresetMenu()
{
	FMenuBuilder Menu(true, nullptr);
	if (Subsystem.IsValid())
	{
		const TArray<FString> Conflicts = Subsystem->GetConflicts();
		auto Add = [&](const FString& Name)
		{
			Menu.AddMenuEntry(FText::FromString(Name), FText::GetEmpty(), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSPLambda(this, [this, Name]() { Subsystem->SetActivePreset(Name); }),
					FCanExecuteAction(),
					FIsActionChecked::CreateSPLambda(this, [this, Name]() { return Subsystem->GetActivePresetName() == Name; })),
				NAME_None, EUserInterfaceActionType::RadioButton);
		};
		if (Conflicts.Num() > 0)
		{
			Menu.BeginSection(NAME_None, LOCTEXT("Fits", "Fits this rig"));
			for (const FString& Name : Conflicts)
			{
				Add(Name);
			}
			Menu.EndSection();
		}
		Menu.BeginSection(NAME_None, LOCTEXT("AllPresets", "All presets"));
		for (const FString& Name : Subsystem->GetPresetNames())
		{
			if (!Conflicts.Contains(Name))
			{
				Add(Name);
			}
		}
		Menu.EndSection();
	}
	return Menu.MakeWidget();
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeFileMenu()
{
	FMenuBuilder Menu(true, nullptr);
	auto Add = [&](const FText& Label, const FText& ToolTip, void (STatoolsPickerPanel::*Action)())
	{
		Menu.AddMenuEntry(Label, ToolTip, FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, Action)));
	};
	Add(LOCTEXT("New", "New from this rig"), LOCTEXT("NewTip", "Photograph the character and place a button for each of its controls."), &STatoolsPickerPanel::NewPreset);
	Add(LOCTEXT("Duplicate", "Duplicate"), LOCTEXT("DuplicateTip", "Make a copy to change."), &STatoolsPickerPanel::DuplicatePreset);
	Add(LOCTEXT("Delete", "Delete"), LOCTEXT("DeleteTip", "Delete this preset from the project."), &STatoolsPickerPanel::DeletePreset);
	Menu.AddMenuSeparator();
	Add(LOCTEXT("Import", "Import file..."), LOCTEXT("ImportTip", "Add a preset someone shared with you."), &STatoolsPickerPanel::ImportFile);
	Add(LOCTEXT("Export", "Export file..."), LOCTEXT("ExportTip", "Save this preset as one file, background included."), &STatoolsPickerPanel::ExportFile);
	Menu.AddMenuSeparator();
	Add(LOCTEXT("ImportTable", "Load from Data Table..."), LOCTEXT("ImportTableTip", "Add every row of a Data Table as a preset. Tables from the classic picker work too."), &STatoolsPickerPanel::ImportTable);
	Add(LOCTEXT("ExportTable", "Save to Data Table..."), LOCTEXT("ExportTableTip", "Write this preset as a row in a new or existing Data Table."), &STatoolsPickerPanel::ExportTable);
	return Menu.MakeWidget();
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeBackgroundMenu()
{
	using namespace TatoolsPrivate;
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("Photo", "Photograph character"), LOCTEXT("PhotoTip", "Picture of the selected character in its reference pose. Your buttons stay where they are."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this]() { TakeSnapshot(false); })));
	Menu.AddMenuEntry(LOCTEXT("PhotoPlace", "Photograph and place buttons"), LOCTEXT("PhotoPlaceTip", "Also replaces all buttons with one per control."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this]() { TakeSnapshot(true); })));
	Menu.AddMenuEntry(LOCTEXT("Viewport", "Use viewport picture"), LOCTEXT("ViewportTip", "Use what the level viewport shows now."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this]() { EditPreset(&TakeViewportSnapshot); })));
	Menu.AddMenuEntry(LOCTEXT("Picture", "Load picture..."), LOCTEXT("PictureTip", "Use a PNG or JPG file."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this]()
		{
			TArray<FString> Files;
			IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
			if (Desktop && Desktop->OpenFileDialog(TatoolsPanel::GetParentWindow(AsShared()), TEXT("Load background"), FPaths::ProjectDir(), TEXT(""),
				TEXT("Pictures (*.png;*.jpg;*.jpeg)|*.png;*.jpg;*.jpeg"), EFileDialogFlags::None, Files) && Files.Num() > 0)
			{
				EditPreset([&Files](FTatoolsPickerPreset& Preset, FString& Error) { return LoadBackgroundFile(Files[0], Preset, Error); });
			}
		})));

	Menu.BeginSection(NAME_None, LOCTEXT("PhotoOptions", "Photo options"));
	Menu.AddMenuEntry(LOCTEXT("DrawSkeleton", "Draw skeleton"), FText::GetEmpty(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this]() { SnapshotOptions.bDrawSkeleton = !SnapshotOptions.bDrawSkeleton; }), FCanExecuteAction(),
			FIsActionChecked::CreateSPLambda(this, [this]() { return SnapshotOptions.bDrawSkeleton; })),
		NAME_None, EUserInterfaceActionType::ToggleButton);
	const TPair<FText, ESnapshotView> Views[] = {
		{ LOCTEXT("Front", "Front"), ESnapshotView::Front }, { LOCTEXT("Back", "Back"), ESnapshotView::Back },
		{ LOCTEXT("Left", "Left side"), ESnapshotView::Left }, { LOCTEXT("Right", "Right side"), ESnapshotView::Right } };
	for (const TPair<FText, ESnapshotView>& View : Views)
	{
		const ESnapshotView Value = View.Value;
		Menu.AddMenuEntry(View.Key, FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction::CreateSPLambda(this, [this, Value]() { SnapshotOptions.View = Value; }), FCanExecuteAction(),
				FIsActionChecked::CreateSPLambda(this, [this, Value]() { return SnapshotOptions.View == Value; })),
			NAME_None, EUserInterfaceActionType::RadioButton);
	}
	Menu.EndSection();
	return Menu.MakeWidget();
}

TSharedRef<IStructureDetailsView> STatoolsPickerPanel::MakeDetails(const TSharedRef<FStructOnScope>& Data)
{
	FDetailsViewArgs ViewArgs;
	ViewArgs.bAllowSearch = false;
	ViewArgs.bHideSelectionTip = true;
	ViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	FStructureDetailsViewArgs StructArgs;
	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	return PropertyEditor.CreateStructureDetailView(ViewArgs, StructArgs, Data);
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeEditPanel()
{
	ButtonDetails = MakeDetails(ButtonData.ToSharedRef());
	ButtonDetails->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &STatoolsPickerPanel::OnButtonDetailsChanged);
	PresetDetails = MakeDetails(PresetData.ToSharedRef());
	PresetDetails->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &STatoolsPickerPanel::OnPresetDetailsChanged);

	return SNew(SVerticalBox)
		.Visibility_Lambda([this]() { return bEditMode ? EVisibility::Visible : EVisibility::Collapsed; })
		+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f))
			+ SWrapBox::Slot()
			[
				MakeButton(LOCTEXT("AddButton", "Add button"), LOCTEXT("AddButtonTip", "New button for the controls selected on the rig."), [this]() { AddButton(); })
			]
			+ SWrapBox::Slot()
			[
				MakeButton(LOCTEXT("DeleteButton", "Delete button"), LOCTEXT("DeleteButtonTip", "Remove the picked buttons."), [this]() { Canvas->DeletePickedButtons(); })
			]
			+ SWrapBox::Slot()
			[
				MakeButton(LOCTEXT("AddSet", "Add selection set"), LOCTEXT("AddSetTip", "New selection set for the controls selected on the rig. Rename it under Preset settings."), [this]()
				{
					if (CurrentSelection.Num() == 0)
					{
						Notify(TEXT("Select some controls on the rig first."), false);
						return;
					}
					PushUndo();
					FTatoolsSelectionSet& Set = Working->SelectionSets.AddDefaulted_GetRef();
					Set.Name = FString::Printf(TEXT("Set %d"), Working->SelectionSets.Num());
					Set.Controls = CurrentSelection;
					Set.Color = FLinearColor::MakeFromHSV8(uint8(Working->SelectionSets.Num() * 47), 150, 130);
					SaveWorking();
				})
			]
			+ SWrapBox::Slot()
			[
				MakeButton(LOCTEXT("Undo", "Undo"), LOCTEXT("UndoTip", "Undo the last change to this preset."), [this]() { Undo(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SExpandableArea).HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("PickedButton", "Picked button")) ]
			.BodyContent()
			[
				SNew(SBox)
				.IsEnabled_Lambda([this]() { return Canvas.IsValid() && Canvas->GetPickedButtons().Num() == 1; })
				[
					ButtonDetails->GetWidget().ToSharedRef()
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SExpandableArea).InitiallyCollapsed(true).HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("PresetSettings", "Preset settings")) ]
			.BodyContent()
			[
				PresetDetails->GetWidget().ToSharedRef()
			]
		];
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeLoopPanel()
{
	return SNew(SExpandableArea).InitiallyCollapsed(true)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("Loop", "Seamless loop")) ]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ MakeDetails(LoopData.ToSharedRef())->GetWidget().ToSharedRef() ]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f))
				+ SWrapBox::Slot()
				[
					MakeButton(LOCTEXT("LoopSequencer", "Loop keys in Sequencer"),
						LOCTEXT("LoopSequencerTip", "Makes the rig's keys loop over the selection range (I and O in Sequencer), or the playback range. With controls selected, only those change."), [this]()
					{
						FString Message;
						const bool bOk = UTatoolsLoopLibrary::MakeSequencerLoop(*reinterpret_cast<const FTatoolsLoopSettings*>(LoopData->GetStructMemory()), Message);
						Notify(Message, bOk);
					})
				]
				+ SWrapBox::Slot()
				[
					MakeButton(LOCTEXT("LoopClip", "Make looping copy of clip"),
						LOCTEXT("LoopClipTip", "Makes a looping copy of the Anim Sequence picked under Insert animation. The original is not changed."), [this]()
					{
						FString Message;
						UAnimSequence* Result = UTatoolsLoopLibrary::MakeLoopingAnimSequence(Cast<UAnimSequence>(ClipPath.TryLoad()), *reinterpret_cast<const FTatoolsLoopSettings*>(LoopData->GetStructMemory()), Message);
						if (Result)
						{
							ClipPath = FSoftObjectPath(Result); // Ready to insert.
						}
						Notify(Message, Result != nullptr);
					})
				]
			]
		];
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeInsertPanel()
{
	return SNew(SExpandableArea).InitiallyCollapsed(true)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("Insert", "Insert animation (mocap)")) ]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UAnimSequence::StaticClass())
				.AllowClear(true)
				.DisplayThumbnail(true)
				.ObjectPath_Lambda([this]() { return ClipPath.ToString(); })
				.OnObjectChanged_Lambda([this](const FAssetData& Asset) { ClipPath = Asset.GetSoftObjectPath(); })
			]
			+ SVerticalBox::Slot().AutoHeight()[ MakeDetails(InsertData.ToSharedRef())->GetWidget().ToSharedRef() ]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f).HAlign(HAlign_Left)
			[
				MakeButton(LOCTEXT("InsertClip", "Insert at playhead"),
					LOCTEXT("InsertClipTip", "Bakes the clip onto the current rig from the playhead on, and blends it with the keys around it. Works with takes exported from the MetaHuman markerless mocap plugin."), [this]()
				{
					FString Message;
					const bool bOk = UTatoolsLoopLibrary::InsertAnimation(Cast<UAnimSequence>(ClipPath.TryLoad()), *reinterpret_cast<const FTatoolsInsertSettings*>(InsertData->GetStructMemory()), Message);
					Notify(Message, bOk);
				})
			]
		];
}

void STatoolsPickerPanel::RebuildSelectionSets()
{
	SelectionSetBox->ClearChildren();
	for (const FTatoolsSelectionSet& Set : Working->SelectionSets)
	{
		SelectionSetBox->AddSlot()
		[
			SNew(SButton)
			.Text(FText::FromString(Set.Name))
			.ButtonColorAndOpacity(Set.Color)
			.ToolTipText(LOCTEXT("SetTip", "Click to select. Shift adds, Ctrl removes."))
			.OnClicked_Lambda([this, Controls = Set.Controls]()
			{
				const FModifierKeysState Keys = FSlateApplication::Get().GetModifierKeys();
				SelectControls(Controls, Keys.IsShiftDown() ? ETatoolsSelectMode::Add : Keys.IsControlDown() ? ETatoolsSelectMode::Remove : ETatoolsSelectMode::Replace);
				return FReply::Handled();
			})
		];
	}
}

// --------------------------------------------------------------------------------------------- Rig

EActiveTimerReturnType STatoolsPickerPanel::UpdateRig(double, float)
{
	using namespace TatoolsPrivate;
	const TArray<FRigInfo> Rigs = GetRigs();

	FRigInfo NewRig;
	if (!GetSelectedRig(Rigs, NewRig))
	{
		// Selecting a light or nothing at all should not throw away the rig in use.
		const bool bStillThere = Rigs.ContainsByPredicate([this](const FRigInfo& Info) { return Info.Rig == CurrentRig.Rig; });
		if (bStillThere && CurrentRig.IsValid())
		{
			NewRig = CurrentRig;
		}
		else if (Rigs.Num() == 1)
		{
			NewRig = Rigs[0];
		}
	}

	// Do not swap the preset away under someone who is editing it.
	if (!bEditMode && (NewRig.Rig != CurrentRig.Rig || bHadRig != NewRig.IsValid()))
	{
		CurrentRig = NewRig;
		bHadRig = NewRig.IsValid();
		const USkeletalMesh* Mesh = NewRig.Mesh.IsValid() ? NewRig.Mesh->GetSkeletalMeshAsset() : nullptr;
		if (Subsystem.IsValid())
		{
			Subsystem->NotifyRigChanged(NewRig.Rig.Get(), Mesh ? FSoftObjectPath(Mesh->GetSkeleton()) : FSoftObjectPath());
		}
	}

	TSet<FName> Available;
	CurrentSelection.Reset();
	if (UControlRig* Rig = CurrentRig.Rig.Get())
	{
		if (const URigHierarchy* Hierarchy = Rig->GetHierarchy())
		{
			for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Control))
			{
				Available.Add(Key.Name);
			}
		}
		CurrentSelection = Rig->CurrentControlSelection();
	}
	Canvas->SetRigState(Available, TSet<FName>(CurrentSelection));
	return EActiveTimerReturnType::Continue;
}

void STatoolsPickerPanel::SelectControls(const TArray<FName>& Controls, ETatoolsSelectMode Mode)
{
	UControlRig* Rig = CurrentRig.Rig.Get();
	const URigHierarchy* Hierarchy = Rig ? Rig->GetHierarchy() : nullptr;
	if (!Hierarchy)
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("SelectControls", "Select Controls"));
	Rig->Modify();
	if (Mode == ETatoolsSelectMode::Replace)
	{
		Rig->ClearControlSelection();
	}
	for (const FName& Control : Controls)
	{
		if (Hierarchy->Contains(FRigElementKey(Control, ERigElementType::Control)))
		{
			Rig->SelectControl(Control, Mode != ETatoolsSelectMode::Remove);
		}
	}
}

void STatoolsPickerPanel::MirrorSelection()
{
	TArray<FName> Mirrored;
	for (const FName& Control : CurrentSelection)
	{
		Mirrored.Add(TatoolsPanel::MirrorName(Control));
	}
	SelectControls(Mirrored, ETatoolsSelectMode::Replace);
}

FText STatoolsPickerPanel::GetStatusText() const
{
	if (!CurrentRig.IsValid())
	{
		return LOCTEXT("NoRig", "Open a Level Sequence and select a character with a Control Rig.");
	}
	const FText Rig = FText::FromString(CurrentRig.GetLabel());
	switch (Subsystem.IsValid() ? Subsystem->GetMatchState() : ETatoolsMatch::None)
	{
	case ETatoolsMatch::Conflict:
		return FText::Format(LOCTEXT("Conflict", "{0}: {1} presets fit this rig. Pick one from the list and Tatools will remember it."), Rig, FText::AsNumber(Subsystem->GetConflicts().Num()));
	case ETatoolsMatch::NoPreset:
		return FText::Format(LOCTEXT("NoMatch", "{0}: no preset fits this rig yet. Use Preset > New from this rig."), Rig);
	case ETatoolsMatch::Locked:
		return FText::Format(LOCTEXT("LockedState", "{0}: preset locked."), Rig);
	default:
		return Rig;
	}
}

// ------------------------------------------------------------------------------------------ Preset

void STatoolsPickerPanel::ReloadFromSubsystem()
{
	if (bSaving || !Subsystem.IsValid())
	{
		return;
	}
	const FTatoolsPickerPreset* Active = Subsystem->GetActivePreset();
	if (!Active || Active->Name != Working->Name)
	{
		UndoStack.Reset();
	}
	*Working = Active ? *Active : FTatoolsPickerPreset();
	*reinterpret_cast<FTatoolsPickerPreset*>(PresetData->GetStructMemory()) = *Working;
	PresetDetails->SetStructureData(PresetData);
	Canvas->SetPreset(Working);
	OnPickedButtonsChanged();
	RebuildSelectionSets();
}

void STatoolsPickerPanel::PushUndo()
{
	UndoStack.Add(*Working);
	if (UndoStack.Num() > TatoolsPanel::MaxUndo)
	{
		UndoStack.RemoveAt(0);
	}
}

void STatoolsPickerPanel::Undo()
{
	if (UndoStack.Num() > 0)
	{
		*Working = UndoStack.Pop();
		SaveWorking();
	}
}

void STatoolsPickerPanel::SaveWorking()
{
	FString Error;
	bool bSaved = false;
	if (Subsystem.IsValid())
	{
		TGuardValue<bool> Guard(bSaving, true);
		if (Working->Name.IsEmpty())
		{
			Working->Name = Subsystem->MakeUniqueName(TEXT("New preset"));
		}
		bSaved = Subsystem->SavePreset(*Working, Error);
		if (bSaved && Subsystem->GetActivePresetName() != Working->Name)
		{
			Subsystem->SetActivePreset(Working->Name);
		}
	}
	if (!bSaved)
	{
		Notify(Error, false);
		return; // Keep what is on screen, so the change is not lost and can be saved again.
	}
	ReloadFromSubsystem();
}

void STatoolsPickerPanel::EditPreset(TFunctionRef<bool(FTatoolsPickerPreset&, FString&)> Edit)
{
	FTatoolsPickerPreset Changed = *Working;
	FString Error;
	if (!Edit(Changed, Error))
	{
		Notify(Error, false);
		return;
	}
	PushUndo();
	*Working = MoveTemp(Changed);
	SaveWorking();
}

void STatoolsPickerPanel::TakeSnapshot(bool bPlaceButtons)
{
	TatoolsPrivate::FSnapshotOptions Options = SnapshotOptions;
	Options.bPlaceButtons = bPlaceButtons;
	EditPreset([&](FTatoolsPickerPreset& Preset, FString& Error) { return TatoolsPrivate::TakeRigSnapshot(CurrentRig, Options, Preset, Error); });
}

void STatoolsPickerPanel::NewPreset()
{
	const UControlRig* Rig = CurrentRig.Rig.Get();
	if (!Rig || !Subsystem.IsValid())
	{
		Notify(TEXT("Select a character with a Control Rig first."), false);
		return;
	}
	FTatoolsPickerPreset Preset;
	FString RigName = Rig->GetClass()->GetName();
	RigName.RemoveFromEnd(TEXT("_C"));
	Preset.Name = Subsystem->MakeUniqueName(RigName);
	Preset.ControlRigs.Add(FSoftClassPath(Rig->GetClass()));
	if (const USkeletalMesh* Mesh = CurrentRig.Mesh.IsValid() ? CurrentRig.Mesh->GetSkeletalMeshAsset() : nullptr)
	{
		Preset.Skeletons.Add(FSoftObjectPath(Mesh->GetSkeleton()));
	}
	TatoolsPrivate::FSnapshotOptions Options = SnapshotOptions;
	Options.bPlaceButtons = true;
	FString Error;
	if (!TatoolsPrivate::TakeRigSnapshot(CurrentRig, Options, Preset, Error) || !Subsystem->SavePreset(Preset, Error))
	{
		Notify(Error, false);
		return;
	}
	Subsystem->SetActivePreset(Preset.Name);
	Notify(FString::Printf(TEXT("Made %s with %d buttons. Turn on Edit layout to change it."), *Preset.Name, Preset.Buttons.Num()), true);
}

void STatoolsPickerPanel::DuplicatePreset()
{
	if (!Subsystem.IsValid())
	{
		return;
	}
	FTatoolsPickerPreset Copy = *Working;
	Copy.Name = Subsystem->MakeUniqueName(Copy.Name);
	FString Error;
	if (Subsystem->SavePreset(Copy, Error))
	{
		Subsystem->SetActivePreset(Copy.Name);
	}
	else
	{
		Notify(Error, false);
	}
}

void STatoolsPickerPanel::DeletePreset()
{
	const FText Question = FText::Format(LOCTEXT("ConfirmDelete", "Delete the preset {0} from this project? This cannot be undone."), FText::FromString(Working->Name));
	FString Error;
	if (Subsystem.IsValid() && FMessageDialog::Open(EAppMsgType::YesNo, Question) == EAppReturnType::Yes && !Subsystem->DeletePreset(FString(Working->Name), Error))
	{
		Notify(Error, false);
	}
}

void STatoolsPickerPanel::ImportFile()
{
	TArray<FString> Files;
	IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
	if (!Subsystem.IsValid() || !Desktop || !Desktop->OpenFileDialog(TatoolsPanel::GetParentWindow(AsShared()), TEXT("Import presets"), FPaths::ProjectDir(), TEXT(""), TatoolsPanel::FileTypes, EFileDialogFlags::Multiple, Files))
	{
		return;
	}
	for (const FString& File : Files)
	{
		FString Name, Error;
		if (Subsystem->ImportPreset(File, Name, Error))
		{
			Subsystem->SetActivePreset(Name);
			Notify(FString::Printf(TEXT("Imported %s."), *Name), true);
		}
		else
		{
			Notify(FString::Printf(TEXT("%s: %s"), *FPaths::GetCleanFilename(File), *Error), false);
		}
	}
}

void STatoolsPickerPanel::ExportFile()
{
	TArray<FString> Files;
	IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
	if (!Subsystem.IsValid() || !Desktop || !Desktop->SaveFileDialog(TatoolsPanel::GetParentWindow(AsShared()), TEXT("Export preset"), FPaths::ProjectDir(),
		FPaths::MakeValidFileName(Working->Name, TEXT('_')) + TEXT(".tatools.json"), TatoolsPanel::FileTypes, EFileDialogFlags::None, Files) || Files.Num() == 0)
	{
		return;
	}
	FString Error;
	const bool bOk = Subsystem->ExportPreset(Working->Name, Files[0], Error);
	Notify(bOk ? FString::Printf(TEXT("Exported to %s."), *Files[0]) : Error, bOk);
}

void STatoolsPickerPanel::ImportTable()
{
	FOpenAssetDialogConfig Config;
	Config.DialogTitleOverride = LOCTEXT("PickTable", "Load presets from a Data Table");
	Config.AssetClassNames.Add(UDataTable::StaticClass()->GetClassPathName());
	Config.bAllowMultipleSelection = false;
	FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	const TArray<FAssetData> Picked = ContentBrowser.Get().CreateModalOpenAssetDialog(Config);
	if (Picked.Num() == 0 || !Subsystem.IsValid())
	{
		return;
	}
	TArray<FString> Names;
	FString Error;
	const bool bOk = Subsystem->ImportFromDataTable(Cast<UDataTable>(Picked[0].GetAsset()), Names, Error);
	if (Names.Num() > 0)
	{
		Subsystem->SetActivePreset(Names[0]);
	}
	Notify(bOk ? FString::Printf(TEXT("Loaded %d presets: %s."), Names.Num(), *FString::Join(Names, TEXT(", "))) : Error, bOk);
}

void STatoolsPickerPanel::ExportTable()
{
	FSaveAssetDialogConfig Config;
	Config.DialogTitleOverride = LOCTEXT("SaveTable", "Save the preset to a Data Table");
	Config.DefaultPath = TEXT("/Game");
	Config.DefaultAssetName = TEXT("DT_TatoolsPresets");
	Config.AssetClassNames.Add(UDataTable::StaticClass()->GetClassPathName());
	Config.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::AllowButWarn;
	FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	const FString ObjectPath = ContentBrowser.Get().CreateModalSaveAssetDialog(Config);
	if (ObjectPath.IsEmpty() || !Subsystem.IsValid())
	{
		return;
	}
	const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
	UDataTable* Table = nullptr;
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		Table = LoadObject<UDataTable>(nullptr, *ObjectPath);
	}
	else
	{
		UDataTableFactory* Factory = NewObject<UDataTableFactory>();
		Factory->Struct = FTatoolsPickerPreset::StaticStruct();
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		Table = Cast<UDataTable>(AssetTools.CreateAsset(FPackageName::GetShortName(PackageName), FPackageName::GetLongPackagePath(PackageName), UDataTable::StaticClass(), Factory));
	}
	FString Error;
	const bool bOk = Subsystem->ExportToDataTable(Working->Name, Table, Error);
	Notify(bOk ? FString::Printf(TEXT("Wrote %s to %s. Save the asset to keep it."), *Working->Name, *Table->GetName()) : Error, bOk);
}

void STatoolsPickerPanel::AddButton()
{
	if (CurrentSelection.Num() == 0)
	{
		Notify(TEXT("Select the controls for the new button on the rig first."), false);
		return;
	}
	PushUndo();
	FTatoolsPickerButton& Button = Working->Buttons.AddDefaulted_GetRef();
	Button.Controls = CurrentSelection;
	Button.Position = Working->CanvasSize * 0.5;
	const int32 Index = Working->Buttons.Num() - 1;
	SaveWorking();
	Canvas->SetPickedButtons({ Index });
}

void STatoolsPickerPanel::OnPickedButtonsChanged()
{
	if (!ButtonDetails.IsValid() || !Canvas.IsValid())
	{
		return;
	}
	const TSet<int32>& Picked = Canvas->GetPickedButtons();
	const int32 Index = Picked.Num() == 1 ? *Picked.CreateConstIterator() : INDEX_NONE;
	*reinterpret_cast<FTatoolsPickerButton*>(ButtonData->GetStructMemory()) = Working->Buttons.IsValidIndex(Index) ? Working->Buttons[Index] : FTatoolsPickerButton();
	ButtonDetails->SetStructureData(ButtonData);
}

void STatoolsPickerPanel::OnButtonDetailsChanged(const FPropertyChangedEvent& Event)
{
	const TSet<int32>& Picked = Canvas->GetPickedButtons();
	const int32 Index = Picked.Num() == 1 ? *Picked.CreateConstIterator() : INDEX_NONE;
	if (Working->Buttons.IsValidIndex(Index))
	{
		PushUndo();
		FTatoolsPickerButton& Button = Working->Buttons[Index];
		Button = *reinterpret_cast<const FTatoolsPickerButton*>(ButtonData->GetStructMemory());
		Button.Size = FVector2D::Max(Button.Size, FVector2D(8.0, 8.0));
		SaveWorking();
	}
}

void STatoolsPickerPanel::OnPresetDetailsChanged(const FPropertyChangedEvent& Event)
{
	FTatoolsPickerPreset Changed = *reinterpret_cast<const FTatoolsPickerPreset*>(PresetData->GetStructMemory());
	Changed.CanvasSize = FVector2D::Max(Changed.CanvasSize, FVector2D(100.0, 100.0));
	const FString OldName = Working->Name;
	const FString NewName = Changed.Name;
	if (NewName != OldName && Subsystem.IsValid() && Subsystem->FindPreset(OldName))
	{
		FString Error;
		if (!Subsystem->RenamePreset(OldName, NewName, Error))
		{
			Notify(Error, false);
			ReloadFromSubsystem();
		}
		return;
	}
	PushUndo();
	*Working = MoveTemp(Changed);
	SaveWorking();
}

void STatoolsPickerPanel::Notify(const FString& Message, bool bSuccess)
{
	FNotificationInfo Info(FText::FromString(Message));
	Info.ExpireDuration = bSuccess ? 4.f : 8.f;
	const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info);
	if (Item.IsValid())
	{
		Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
}

#undef LOCTEXT_NAMESPACE
