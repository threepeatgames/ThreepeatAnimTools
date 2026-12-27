// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "STatoolsPickerPanel.h"
#include "STatoolsPolishWizard.h"
#include "TatoolsCompat.h"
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
#include "Engine/Texture2D.h"
#include "Factories/DataTableFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IContentBrowserSingleton.h"
#include "IDesktopPlatform.h"
#include "IStructureDetailsView.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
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
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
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

	static const void* GetParentWindow(const TSharedRef<SWidget>& Widget)
	{
		return FSlateApplication::Get().FindBestParentWindowHandleForDialogs(Widget);
	}

	static ERigControlType GetControlType(const URigHierarchy& Hierarchy, const FRigElementKey& Key)
	{
		const FRigControlElement* Element = Hierarchy.Find<FRigControlElement>(Key);
		return Element ? TATOOLS_CONTROL_SETTINGS(Hierarchy, Element).ControlType : ERigControlType::Transform;
	}

	/** Reads an on/off, whole number or number control. False for every other kind. */
	static bool GetNumber(const URigHierarchy& Hierarchy, const FRigElementKey& Key, float& OutValue)
	{
		switch (GetControlType(Hierarchy, Key))
		{
		case ERigControlType::Bool:
			OutValue = Hierarchy.GetControlValue(Key).Get<bool>() ? 1.f : 0.f;
			return true;
		case ERigControlType::Integer:
			OutValue = float(Hierarchy.GetControlValue(Key).Get<int32>());
			return true;
		case ERigControlType::Float:
		case ERigControlType::ScaleFloat:
			OutValue = Hierarchy.GetControlValue(Key).Get<float>();
			return true;
		default:
			return false;
		}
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
	FootData = MakeShared<FStructOnScope>(FTatoolsFootLockSettings::StaticStruct());
	BlockingData = MakeShared<FStructOnScope>(FTatoolsBlockingSettings::StaticStruct());
	BatchData = MakeShared<FStructOnScope>(FTatoolsBatchSettings::StaticStruct());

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
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 0.f, 8.f, 4.f)
		[
			SAssignNew(PageBox, SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f))
		]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SNew(SSplitter).Orientation(Orient_Vertical)
			+ SSplitter::Slot().Value(0.68f)
			[
				SAssignNew(Canvas, STatoolsPickerCanvas)
				.OnSelectControls(this, &STatoolsPickerPanel::SelectControls)
				.OnSetValue(this, &STatoolsPickerPanel::SetControlValues)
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
					MakePosePanel()
				]
				+ SScrollBox::Slot()
				[
					MakeBlockingPanel()
				]
				+ SScrollBox::Slot()
				[
					MakeLoopPanel()
				]
				+ SScrollBox::Slot()
				[
					MakeInsertPanel()
				]
				+ SScrollBox::Slot()
				[
					MakeCleanUpPanel()
				]
				+ SScrollBox::Slot()
				[
					MakeBatchPanel()
				]
			]
		]
	];

	if (Subsystem.IsValid())
	{
		Subsystem->OnChanged.AddSP(this, &STatoolsPickerPanel::ReloadFromSubsystem);
	}
	ReloadFromSubsystem();
	RebuildPoses();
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
	Menu.AddMenuEntry(LOCTEXT("PhotoPlace", "Photograph and place buttons"), LOCTEXT("PhotoPlaceTip", "Also replaces the buttons on the main page with one per control. Switches and sliders stay."), FSlateIcon(),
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
		{ LOCTEXT("Automatic", "Best view"), ESnapshotView::Automatic }, { LOCTEXT("Front", "Front"), ESnapshotView::Front }, { LOCTEXT("Back", "Back"), ESnapshotView::Back },
		{ LOCTEXT("Left", "Left side"), ESnapshotView::Left }, { LOCTEXT("Right", "Right side"), ESnapshotView::Right }, { LOCTEXT("Corner", "From a corner"), ESnapshotView::Corner } };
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
				MakeButton(LOCTEXT("AddPage", "New page"), LOCTEXT("AddPageTip", "Start an empty page, for example for the face. It is kept once it has a button. Rename it under Picked button, Page."), [this]()
				{
					const TArray<FString> Pages = Working->GetPages();
					int32 Number = Pages.Num() + 2;
					FString Name;
					do
					{
						Name = FText::Format(LOCTEXT("PageName", "Page {0}"), Number++).ToString();
					}
					while (Pages.Contains(Name));
					Canvas->SetPage(Name);
					RebuildPages();
				})
			]
			+ SWrapBox::Slot()
			[
				MakeButton(LOCTEXT("AddSet", "Add selection set"), LOCTEXT("AddSetTip", "New selection set for the controls selected on the rig. Rename it under Preset settings."), [this]()
				{
					if (CurrentSelection.Num() == 0)
					{
						Notify(LOCTEXT("MsgSelectSomeControlsOnTheRig", "Select some controls on the rig first.").ToString(), false);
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

TSharedRef<SWidget> STatoolsPickerPanel::MakePosePanel()
{
	/** One button that calls a pose function and shows what it reports. */
	auto Add = [this](const TSharedRef<SWrapBox>& Box, const FText& Label, const FText& ToolTip, TFunction<bool(FString&)> Action)
	{
		Box->AddSlot()
		[
			MakeButton(Label, ToolTip, [Action = MoveTemp(Action)]()
			{
				FString Message;
				const bool bOk = Action(Message);
				Notify(Message, bOk);
			})
		];
	};
	const TSharedRef<SWrapBox> Tools = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	Add(Tools, LOCTEXT("CopyPose", "Copy"), LOCTEXT("CopyPoseTip", "Copy the pose. With controls selected, only those are copied."),
		[this](FString& Message) { return UTatoolsPoseLibrary::CopyPose(CopiedPose, Message); });
	Add(Tools, LOCTEXT("PastePose", "Paste"), LOCTEXT("PastePoseTip", "Key the copied pose at the playhead. With controls selected, only those change."),
		[this](FString& Message) { return UTatoolsPoseLibrary::PastePose(CopiedPose, false, Message); });
	Add(Tools, LOCTEXT("PasteMirrored", "Paste mirrored"), LOCTEXT("PasteMirroredTip", "Key the copied pose with left and right swapped."),
		[this](FString& Message) { return UTatoolsPoseLibrary::PastePose(CopiedPose, true, Message); });
	Tools->AddSlot()[ MakeButton(LOCTEXT("MirrorPose", "Mirror pose"), LOCTEXT("MirrorPoseTip", "Swap left and right at the playhead."), [this]() { MirrorPose(); }) ];
	Add(Tools, LOCTEXT("KeySelected", "Key selected"), LOCTEXT("KeySelectedTip", "Key the selected controls at the playhead."),
		[](FString& Message) { return UTatoolsPoseLibrary::KeyControls(true, Message); });
	Add(Tools, LOCTEXT("KeyAll", "Key whole rig"), LOCTEXT("KeyAllTip", "Key every control at the playhead."),
		[](FString& Message) { return UTatoolsPoseLibrary::KeyControls(false, Message); });
	Add(Tools, LOCTEXT("SwitchIKFK", "Switch IK/FK"), LOCTEXT("SwitchIKFKTip", "Switch the selected arm or leg between IK and FK at the playhead without changing the pose."),
		[](FString& Message) { return UTatoolsPoseLibrary::SwitchIKFK(Message); });

	return SNew(SExpandableArea).InitiallyCollapsed(true)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("Poses", "Poses and keys")) ]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f)[ Tools ]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SEditableTextBox)
					.HintText(LOCTEXT("PoseNameHint", "Name for the pose"))
					.Text_Lambda([this]() { return FText::FromString(PoseName); })
					.OnTextChanged_Lambda([this](const FText& Text) { PoseName = Text.ToString(); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakeButton(LOCTEXT("SavePose", "Save pose"), LOCTEXT("SavePoseTip", "Save the pose to the project with a picture of the viewport. With controls selected, only those are saved."), [this]() { SavePose(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
			[
				SAssignNew(PoseBox, SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 6.f))
			]
		];
}

void STatoolsPickerPanel::RebuildPoses()
{
	PoseBox->ClearChildren();
	PoseTiles.Reset();
	for (FTatoolsPose& Pose : UTatoolsPoseLibrary::LoadPoses())
	{
		const TSharedRef<FPoseTile> Tile = MakeShared<FPoseTile>();
		Tile->Pose = MoveTemp(Pose);
		TArray<uint8> Bytes;
		UTexture2D* Texture = !Tile->Pose.ThumbnailPng.IsEmpty() && FBase64::Decode(Tile->Pose.ThumbnailPng, Bytes) ? FImageUtils::ImportBufferAsTexture2D(Bytes) : nullptr;
		if (Texture)
		{
			Tile->Texture.Reset(Texture);
			Tile->Brush.SetResourceObject(Texture);
			Tile->Brush.DrawAs = ESlateBrushDrawType::Image;
			Tile->Brush.ImageSize = FVector2D(96.0, 96.0 * Texture->GetSizeY() / FMath::Max(Texture->GetSizeX(), 1));
		}
		else
		{
			Tile->Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
			Tile->Brush.ImageSize = FVector2D(96.0, 24.0);
		}
		PoseTiles.Add(Tile);

		PoseBox->AddSlot()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("PoseTip", "Click to key this pose at the playhead. Shift+click keys it mirrored. With controls selected, only those change."))
				.OnClicked_Lambda([Tile]()
				{
					FString Message;
					const bool bOk = UTatoolsPoseLibrary::PastePose(Tile->Pose, FSlateApplication::Get().GetModifierKeys().IsShiftDown(), Message);
					Notify(Message, bOk);
					return FReply::Handled();
				})
				[
					SNew(SImage).Image(&Tile->Brush)
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(SBox).MaxDesiredWidth(84.f)[ SNew(STextBlock).Text(FText::FromString(Tile->Pose.Name)).ToolTipText(FText::FromString(Tile->Pose.Name)) ]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakeButton(LOCTEXT("DeletePose", "x"), LOCTEXT("DeletePoseTip", "Delete this pose from the project."), [this, Tile]()
					{
						const FText Question = FText::Format(LOCTEXT("ConfirmDeletePose", "Delete the pose {0} from this project? This cannot be undone."), FText::FromString(Tile->Pose.Name));
						if (FMessageDialog::Open(EAppMsgType::YesNo, Question) == EAppReturnType::Yes)
						{
							FString Message;
							const bool bOk = UTatoolsPoseLibrary::DeletePose(Tile->Pose.Name, Message);
							Notify(Message, bOk);
							RebuildPoses();
						}
					})
				]
			]
		];
	}
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeBlockingPanel()
{
	return SNew(SExpandableArea).InitiallyCollapsed(true)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("Blocking", "Blocking")) ]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ MakeDetails(BlockingData.ToSharedRef())->GetWidget().ToSharedRef() ]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f).HAlign(HAlign_Left)
			[
				MakeButton(LOCTEXT("BlockingToSpline", "Blocking to spline"),
					LOCTEXT("BlockingToSplineTip", "Turns stepped poses into smooth motion over the selection range (I and O in Sequencer) or the playback range. Poses stay on their frames, holds stay holds, and planted feet stay put. With controls selected, only those change."), [this]()
				{
					FString Message;
					const bool bOk = UTatoolsLoopLibrary::BlockingToSpline(*reinterpret_cast<const FTatoolsBlockingSettings*>(BlockingData->GetStructMemory()), Message);
					Notify(Message, bOk);
				})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f, 0.f, 6.f, 6.f).HAlign(HAlign_Left)
			[
				MakeButton(LOCTEXT("OpenPolish", "Anticipation, arcs and overlap..."),
					LOCTEXT("OpenPolishTip", "Opens a wizard that adds these to smooth keys, with a live preview. Works after Blocking to spline and on any other animation of the rig."), []() { FGlobalTabmanager::Get()->TryInvokeTab(STatoolsPolishWizard::TabName); })
			]
		];
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeCleanUpPanel()
{
	return SNew(SExpandableArea).InitiallyCollapsed(true)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("CleanUp", "Clean up")) ]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f).HAlign(HAlign_Left)
			[
				MakeButton(LOCTEXT("CleanUpTake", "Clean up take"),
					LOCTEXT("CleanUpTakeTip", "All of the tools below in one go, with their settings: smooth the keys, match the travel to the steps, lock planted feet, and reduce keys. Works on the whole rig, over the selection range (I and O in Sequencer) or the playback range. One undo takes it all back."), [this]()
				{
					FTatoolsCleanUpSettings Settings;
					Settings.SmoothCutoffHz = SmoothCutoffHz;
					Settings.Feet = *reinterpret_cast<const FTatoolsFootLockSettings*>(FootData->GetStructMemory());
					Settings.KeyTolerance = ReduceTolerance;
					FString Message;
					const bool bOk = UTatoolsLoopLibrary::CleanUpTake(Settings, Message);
					Notify(Message, bOk);
				})
			]
			+ SVerticalBox::Slot().AutoHeight()[ MakeDetails(FootData.ToSharedRef())->GetWidget().ToSharedRef() ]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f).HAlign(HAlign_Left)
			[
				MakeButton(LOCTEXT("LockFeet", "Lock planted feet"),
					LOCTEXT("LockFeetTip", "Finds when each IK foot is planted in the selection range (I and O in Sequencer), or the playback range, and holds it still. Do this before taking the travel out of a loop."), [this]()
				{
					FString Message;
					const bool bOk = UTatoolsLoopLibrary::LockFeet(*reinterpret_cast<const FTatoolsFootLockSettings*>(FootData->GetStructMemory()), Message);
					Notify(Message, bOk);
				})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f))
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(LOCTEXT("SmoothAbove", "Remove shaking faster than (Hz)"))
				]
				+ SWrapBox::Slot()
				[
					SNew(SSpinBox<float>)
					.MinValue(0.5f).MaxValue(30.f).MinDesiredWidth(60.f)
					.ToolTipText(LOCTEXT("SmoothAboveTip", "Lower removes more, and also softens fast moves such as hits and foot plants."))
					.Value_Lambda([this]() { return SmoothCutoffHz; })
					.OnValueChanged_Lambda([this](float Value) { SmoothCutoffHz = Value; })
				]
				+ SWrapBox::Slot()
				[
					MakeButton(LOCTEXT("SmoothKeys", "Smooth keys in Sequencer"), LOCTEXT("SmoothKeysTip", "Over the selection range or the playback range. With controls selected, only those change."), [this]()
					{
						FString Message;
						const bool bOk = UTatoolsLoopLibrary::SmoothSequencerKeys(SmoothCutoffHz, Message);
						Notify(Message, bOk);
					})
				]
				+ SWrapBox::Slot()
				[
					MakeButton(LOCTEXT("SmoothClip", "Make smooth copy of clip"), LOCTEXT("SmoothClipTip", "Copies the Anim Sequence picked under Insert animation and smooths the copy."), [this]()
					{
						FString Message;
						UAnimSequence* Result = UTatoolsLoopLibrary::MakeSmoothAnimSequence(Cast<UAnimSequence>(ClipPath.TryLoad()), SmoothCutoffHz, Message);
						if (Result)
						{
							ClipPath = FSoftObjectPath(Result); // Ready to insert.
						}
						Notify(Message, Result != nullptr);
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f))
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(LOCTEXT("ReduceWithin", "Remove spare keys, staying within"))
				]
				+ SWrapBox::Slot()
				[
					SNew(SSpinBox<float>)
					.MinValue(0.001f).MaxValue(10.f).MinSliderValue(0.01f).MaxSliderValue(2.f).SliderExponent(2.f).MinDesiredWidth(60.f)
					.ToolTipText(LOCTEXT("ReduceWithinTip", "How far a curve may move from where it is now: centimeters for locations, degrees for rotations, and a hundredth of it for scales and sliders. Higher removes more keys."))
					.Value_Lambda([this]() { return ReduceTolerance; })
					.OnValueChanged_Lambda([this](float Value) { ReduceTolerance = Value; })
				]
				+ SWrapBox::Slot()
				[
					MakeButton(LOCTEXT("ReduceKeys", "Reduce keys"), LOCTEXT("ReduceKeysTip", "Over the selection range (I and O in Sequencer) or the playback range. With controls selected, only those change."), [this]()
					{
						FString Message;
						const bool bOk = UTatoolsLoopLibrary::ReduceSequencerKeys(ReduceTolerance, Message);
						Notify(Message, bOk);
					})
				]
			]
		];
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeBatchPanel()
{
	return SNew(SExpandableArea).InitiallyCollapsed(true)
		.HeaderContent()[ SNew(STextBlock).Text(LOCTEXT("Batch", "Process many clips")) ]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ MakeDetails(BatchData.ToSharedRef())->GetWidget().ToSharedRef() ]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f).HAlign(HAlign_Left)
			[
				MakeButton(LOCTEXT("ProcessClips", "Process selected clips"),
					LOCTEXT("ProcessClipsTip", "Works on the Anim Sequences selected in the Content Browser. Makes new clips and leaves the originals alone."), [this]() { ProcessClips(); })
			]
		];
}

void STatoolsPickerPanel::RebuildPages()
{
	PageBox->ClearChildren();
	TArray<FString> Pages = Working->GetPages();
	if (!Canvas->GetPage().IsEmpty())
	{
		Pages.AddUnique(Canvas->GetPage());
	}
	if (Pages.Num() == 0)
	{
		return;
	}
	Pages.Insert(FString(), 0);
	for (const FString& Page : Pages)
	{
		PageBox->AddSlot()
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([this, Page]() { return Canvas->GetPage() == Page ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Page](ECheckBoxState) { Canvas->SetPage(Page); })
			[
				SNew(STextBlock).Margin(FMargin(6.f, 2.f)).Text(Page.IsEmpty() ? LOCTEXT("MainPage", "Main") : FText::FromString(Page))
			]
		];
	}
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
	TMap<FName, float> Values;
	CurrentSelection.Reset();
	if (UControlRig* Rig = CurrentRig.Rig.Get())
	{
		if (const URigHierarchy* Hierarchy = Rig->GetHierarchy())
		{
			for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Control))
			{
				Available.Add(Key.Name);
				float Value = 0.f;
				if (TatoolsPanel::GetNumber(*Hierarchy, Key, Value))
				{
					Values.Add(Key.Name, Value);
				}
			}
		}
		CurrentSelection = Rig->CurrentControlSelection();
	}
	Canvas->SetRigState(Available, TSet<FName>(CurrentSelection), Values);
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
	const UControlRig* Rig = CurrentRig.Rig.Get();
	const URigHierarchy* Hierarchy = Rig ? Rig->GetHierarchy() : nullptr;
	TArray<FName> Mirrored;
	// Asks the rig: CurrentSelection is refreshed by a timer, so it can be old right after a click.
	for (const FName& Control : Rig ? Rig->CurrentControlSelection() : TArray<FName>())
	{
		// Unreal selects a control's channels along with it, so they follow by themselves.
		const FRigControlElement* Element = Hierarchy ? Hierarchy->Find<FRigControlElement>(FRigElementKey(Control, ERigElementType::Control)) : nullptr;
		if (!Element || !Element->IsAnimationChannel())
		{
			Mirrored.Add(Hierarchy ? TatoolsPrivate::FindMirror(*Hierarchy, Control) : TatoolsPrivate::MirrorName(Control));
		}
	}
	SelectControls(Mirrored, ETatoolsSelectMode::Replace);
}

void STatoolsPickerPanel::SetControlValues(const TArray<FName>& Controls, float Value, bool bFinished)
{
	UControlRig* Rig = CurrentRig.Rig.Get();
	const URigHierarchy* Hierarchy = Rig ? Rig->GetHierarchy() : nullptr;
	if (Hierarchy)
	{
		if (!SliderTransaction.IsValid())
		{
			SliderTransaction = MakeUnique<FScopedTransaction>(LOCTEXT("SetValue", "Set Control Value"));
			Rig->Modify();
		}
		// The rig tells Sequencer about the change, so Auto Key works as it does for any other control.
		for (const FName& Control : Controls)
		{
			switch (TatoolsPanel::GetControlType(*Hierarchy, FRigElementKey(Control, ERigElementType::Control)))
			{
			case ERigControlType::Bool:
				Rig->SetControlValue<bool>(Control, Value > 0.5f);
				break;
			case ERigControlType::Integer:
				Rig->SetControlValue<int32>(Control, FMath::RoundToInt32(Value));
				break;
			case ERigControlType::Float:
			case ERigControlType::ScaleFloat:
				Rig->SetControlValue<float>(Control, Value);
				break;
			default:
				break;
			}
		}
	}
	if (bFinished)
	{
		SliderTransaction.Reset();
	}
}

void STatoolsPickerPanel::MirrorPose()
{
	FTatoolsPose Pose;
	FString Message;
	const bool bOk = UTatoolsPoseLibrary::CopyPose(Pose, Message) && UTatoolsPoseLibrary::PastePose(Pose, true, Message);
	Notify(Message, bOk);
}

void STatoolsPickerPanel::SavePose()
{
	FTatoolsPose Pose;
	FString Message;
	bool bOk = UTatoolsPoseLibrary::CopyPose(Pose, Message);
	if (bOk)
	{
		Pose.Name = PoseName.TrimStartAndEnd();
		FString NoPicture;
		TatoolsPrivate::TakeThumbnail(Pose.ThumbnailPng, NoPicture); // A pose without a picture still works.
		bOk = UTatoolsPoseLibrary::SavePose(MoveTemp(Pose), Message);
		PoseName.Reset();
		RebuildPoses();
	}
	Notify(Message, bOk);
}

void STatoolsPickerPanel::ProcessClips()
{
	TArray<FAssetData> Assets;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get().GetSelectedAssets(Assets);
	TArray<UAnimSequence*> Clips;
	for (const FAssetData& Asset : Assets)
	{
		if (UAnimSequence* Clip = Cast<UAnimSequence>(Asset.GetAsset()))
		{
			Clips.Add(Clip);
		}
	}
	if (Clips.Num() == 0)
	{
		Notify(LOCTEXT("MsgSelectAnimSequencesInTheContent", "Select Anim Sequences in the Content Browser first.").ToString(), false);
		return;
	}
	FString Message;
	const TArray<UAnimSequence*> Results = UTatoolsLoopLibrary::ProcessClips(Clips, CurrentRig.Mesh.IsValid() ? CurrentRig.Mesh->GetSkeletalMeshAsset() : nullptr,
		*reinterpret_cast<const FTatoolsBatchSettings*>(BatchData->GetStructMemory()), Message);
	Notify(Message, Results.Num() > 0);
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
		Canvas->SetPage(FString());
	}
	*Working = Active ? *Active : FTatoolsPickerPreset();
	*reinterpret_cast<FTatoolsPickerPreset*>(PresetData->GetStructMemory()) = *Working;
	PresetDetails->SetStructureData(PresetData);
	Canvas->SetPreset(Working);
	OnPickedButtonsChanged();
	RebuildSelectionSets();
	RebuildPages();
	SliderTransaction.Reset(); // A reload ends any drag.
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
		Notify(LOCTEXT("MsgSelectACharacterWithAControl", "Select a character with a Control Rig first.").ToString(), false);
		return;
	}
	FTatoolsPickerPreset Preset;
	Preset.Name = Subsystem->MakeUniqueName(TatoolsPrivate::GetRigName(*Rig));
	Preset.ControlRigs.Add(FSoftClassPath(TatoolsPrivate::GetRigPath(*Rig)));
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
	Notify(FText::Format(LOCTEXT("MsgMadeWithButtonsTurnOnEdit", "Made {0} with {1} buttons. Turn on Edit layout to change it."), FText::FromString(Preset.Name), FText::AsNumber(Preset.Buttons.Num())).ToString(), true);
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
			Notify(FText::Format(LOCTEXT("MsgImported", "Imported {0}."), FText::FromString(Name)).ToString(), true);
		}
		else
		{
			Notify(FText::Format(LOCTEXT("MsgText", "{0}: {1}"), FText::FromString(FPaths::GetCleanFilename(File)), FText::FromString(Error)).ToString(), false);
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
	Notify(bOk ? FText::Format(LOCTEXT("MsgExportedTo", "Exported to {0}."), FText::FromString(Files[0])).ToString() : Error, bOk);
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
	Notify(bOk ? FText::Format(LOCTEXT("MsgLoadedPresets", "Loaded {0} presets: {1}."), FText::AsNumber(Names.Num()), FText::FromString(FString::Join(Names, TEXT(", ")))).ToString() : Error, bOk);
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
	Notify(bOk ? FText::Format(LOCTEXT("MsgWroteToSaveTheAssetTo", "Wrote {0} to {1}. Save the asset to keep it."), FText::FromString(Working->Name), FText::FromString(Table->GetName())).ToString() : Error, bOk);
}

void STatoolsPickerPanel::AddButton()
{
	if (CurrentSelection.Num() == 0)
	{
		Notify(LOCTEXT("MsgSelectTheControlsForTheNew", "Select the controls for the new button on the rig first.").ToString(), false);
		return;
	}
	PushUndo();
	FTatoolsPickerButton& Button = Working->Buttons.AddDefaulted_GetRef();
	Button.Controls = CurrentSelection;
	Button.Page = Canvas->GetPage();
	// Switches and numbers are more useful to change than to select.
	const URigHierarchy* Hierarchy = CurrentRig.Rig.IsValid() ? CurrentRig.Rig->GetHierarchy() : nullptr;
	switch (Hierarchy ? TatoolsPanel::GetControlType(*Hierarchy, FRigElementKey(CurrentSelection[0], ERigElementType::Control)) : ERigControlType::Transform)
	{
	case ERigControlType::Bool:
		Button.Kind = ETatoolsButtonKind::Toggle;
		break;
	case ERigControlType::Float:
	case ERigControlType::ScaleFloat:
		Button.Kind = ETatoolsButtonKind::Slider;
		Button.Size = FVector2D(140.0, 26.0);
		break;
	default:
		break;
	}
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
