// Copyright Threepeat LLC, 2024. All Rights Reserved.

// The helper buttons of the classic picker, as part of the preset picker: selection sets that are filled and
// renamed with a click, the character list, pose and key buttons, curve filters, and level and sequence buttons.
// They sit where the classic picker has them. Places and sizes below are in units of its 967 wide layout.

#include "STatoolsPickerPanel.h"
#include "ThreepeatAnimToolsBPLibrary.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "ControlRig.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Rendering/SlateRenderer.h"
#include "Rigs/RigHierarchy.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "UObject/Package.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SOverlay.h"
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

	static constexpr double ClassicWidth = 967.0;
	/** Wide enough for a column of helpers on both sides of the character. */
	static constexpr double ColumnsWidth = 1200.0;
	static constexpr double FrameHeight = 1200.0;
	/** Left and right edge of the character between the columns. */
	static constexpr double ColumnsLeft = 222.0;
	static constexpr double ColumnsRight = 918.0;

	/** Which edge a helper stays at when the helpers have columns of their own. */
	enum class EEdge : uint8
	{
		Left,
		Right
	};

	static FSlateFontInfo GetFont(const TCHAR* Style, int32 Size)
	{
		return FCoreStyle::GetDefaultFontStyle(Style, Size);
	}

	static const FButtonStyle& GetButtonStyle()
	{
		static const FButtonStyle Style = FButtonStyle()
			.SetNormal(FSlateColorBrush(FLinearColor::FromSRGBColor(FColor(34, 50, 63))))
			.SetHovered(FSlateColorBrush(FLinearColor::FromSRGBColor(FColor(52, 76, 96))))
			.SetPressed(FSlateColorBrush(FLinearColor::FromSRGBColor(FColor(24, 36, 46))))
			.SetDisabled(FSlateColorBrush(FLinearColor::FromSRGBColor(FColor(28, 32, 36))));
		return Style;
	}

	/** White and grey, for the color of a selection set to go over. */
	static const FButtonStyle& GetSetStyle()
	{
		static const FButtonStyle Style = FButtonStyle()
			.SetNormal(FSlateRoundedBoxBrush(FLinearColor(0.8f, 0.8f, 0.8f), 9.f))
			.SetHovered(FSlateRoundedBoxBrush(FLinearColor::White, 9.f))
			.SetPressed(FSlateRoundedBoxBrush(FLinearColor(0.5f, 0.5f, 0.5f), 9.f))
			.SetDisabled(FSlateRoundedBoxBrush(FLinearColor(0.3f, 0.3f, 0.3f), 9.f));
		return Style;
	}

	static TSharedRef<SWidget> MakeCaption(const FText& Text, const TCHAR* Style, int32 Size, const FLinearColor& Color)
	{
		return SNew(STextBlock).Text(Text).Font(GetFont(Style, Size)).ColorAndOpacity(Color).Justification(ETextJustify::Center)
			.Visibility(EVisibility::HitTestInvisible); // Clicks go through to the character.
	}
}

TSharedRef<SWidget> STatoolsPickerPanel::MakeHelperButton(const FText& Label, const FText& ToolTip, TFunction<void()> Action)
{
	return SNew(SButton)
		.ButtonStyle(&TatoolsHelpers::GetButtonStyle())
		.ContentPadding(FMargin(4.f, 0.f))
		.VAlign(VAlign_Center)
		.ToolTipText(ToolTip)
		.OnClicked_Lambda([Action = MoveTemp(Action)]()
		{
			Action();
			return FReply::Handled();
		})
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(TatoolsHelpers::GetFont(TEXT("Regular"), 13))
			.ColorAndOpacity(FLinearColor::FromSRGBColor(FColor(126, 174, 208)))
			.Justification(ETextJustify::Center)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		];
}

TSharedRef<SWidget> STatoolsPickerPanel::MakePicker()
{
	using namespace TatoolsHelpers;
	const TSharedRef<SCanvas> Frame = SNew(SCanvas).Visibility(EVisibility::SelfHitTestInvisible);

	// The part of the frame that the preset gets.
	auto GetArea = [this]() -> FBox2D
	{
		if (bHelperColumns)
		{
			return FBox2D(FVector2D(ColumnsLeft, 0.0), FVector2D(ColumnsRight, FrameHeight));
		}
		const FVector2D& Size = Working->CanvasSize;
		const FVector2D Fitted = Size * FMath::Min(ClassicWidth / FMath::Max(Size.X, 1.0), FrameHeight / FMath::Max(Size.Y, 1.0));
		const double Left = (ClassicWidth - Fitted.X) * 0.5;
		return FBox2D(FVector2D(Left, 0.0), FVector2D(Left + Fitted.X, Fitted.Y));
	};
	Frame->AddSlot()
		.Position(TAttribute<FVector2D>::CreateLambda([GetArea]() { return GetArea().Min; }))
		.Size(TAttribute<FVector2D>::CreateLambda([GetArea]() { return GetArea().GetSize(); }))
		[
			SAssignNew(Canvas, STatoolsPickerCanvas)
			.OnSelectControls(this, &STatoolsPickerPanel::SelectControls)
			.OnSetValue(this, &STatoolsPickerPanel::SetControlValues)
			.OnEditStarted(this, &STatoolsPickerPanel::PushUndo)
			.OnEdited(this, &STatoolsPickerPanel::SaveWorking)
			.OnUndo(this, &STatoolsPickerPanel::Undo)
			.OnPickedButtonsChanged(this, &STatoolsPickerPanel::OnPickedButtonsChanged)
		];
	AddHelpers(*Frame);

	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SImage).Image(FCoreStyle::Get().GetBrush("GenericWhiteBox")).ColorAndOpacity(FLinearColor(0.008f, 0.01f, 0.014f)) // As in the canvas.
		]
		+ SOverlay::Slot()
		[
			SNew(SScaleBox).Stretch(EStretch::ScaleToFit).VAlign(VAlign_Top)
			[
				SNew(SBox)
				.WidthOverride_Lambda([this]() { return FOptionalSize(float(bHelperColumns ? ColumnsWidth : ClassicWidth)); })
				.HeightOverride(float(FrameHeight))
				[
					Frame
				]
			]
		];
}

void STatoolsPickerPanel::AddHelpers(SCanvas& Frame)
{
	using namespace TatoolsHelpers;
	auto Place = [this, &Frame](EEdge Edge, double X, double Y, double Width, double Height, const TSharedRef<SWidget>& Widget)
	{
		Frame.AddSlot()
			.Position(TAttribute<FVector2D>::CreateLambda([this, Edge, X, Y]()
			{
				// The left column also takes the strip where the classic picker has its name.
				const double Shift = !bHelperColumns ? 0.0 : Edge == EEdge::Left ? -87.0 : ColumnsWidth - ClassicWidth;
				return FVector2D(X + Shift, Y);
			}))
			.Size(FVector2D(Width, Height))
			[
				Widget
			];
	};
	auto Add = [this, &Place](EEdge Edge, double X, double Y, double Width, const FText& Label, const FText& ToolTip, TFunction<void()> Action)
	{
		Place(Edge, X, Y, Width, 27.0, MakeHelperButton(Label, ToolTip, MoveTemp(Action)));
	};
	/** A button for a pose function. Shows what the function reports. */
	auto AddPose = [&Add](double X, double Y, double Width, const FText& Label, const FText& ToolTip, TFunction<bool(FString&)> Action)
	{
		Add(EEdge::Right, X, Y, Width, Label, ToolTip, [Action = MoveTemp(Action)]()
		{
			FString Message;
			const bool bOk = Action(Message);
			Notify(Message, bOk);
		});
	};
	auto AddTitle = [&Place](double X, double Y, double Width, const FText& Text)
	{
		Place(EEdge::Right, X, Y, Width, 32.0, MakeCaption(Text, TEXT("Bold"), 18, FLinearColor::White));
	};
	const FLinearColor HintColor = FLinearColor::FromSRGBColor(FColor(109, 147, 173));

	// Left: the rig, selection sets, and All, Body and Mirror.
	Place(EEdge::Left, 117.0, 415.0, 143.0, 49.0, MakeHelperButton(LOCTEXT("SelectRig", "Select Rig"),
		LOCTEXT("SelectRigTip", "Select this character in the level, and its Control Rig track in Sequencer."), [this]() { SelectRigActor(); }));

	const TSharedRef<SHorizontalBox> SelectRow = SNew(SHorizontalBox);
	auto AddSelect = [this, &SelectRow](float Fill, const FText& Label, const FText& ToolTip, TFunction<void()> Action)
	{
		SelectRow->AddSlot().FillWidth(Fill).Padding(1.f, 0.f)[ MakeHelperButton(Label, ToolTip, MoveTemp(Action)) ];
	};
	AddSelect(63.f, LOCTEXT("SelectAll", "All"), LOCTEXT("SelectAllTip", "Select every control of the rig."), [this]() { SelectWholeRig(true); });
	AddSelect(63.f, LOCTEXT("SelectBody", "Body"), LOCTEXT("SelectBodyTip", "Select every control except root, global and body offset."), [this]() { SelectWholeRig(false); });
	AddSelect(76.f, LOCTEXT("Mirror", "Mirror"), LOCTEXT("MirrorTip", "Select the same controls on the other side."), [this]() { MirrorSelection(); });

	Place(EEdge::Left, 92.0, 483.0, 212.0, 385.0,
		SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				MakeCaption(LOCTEXT("SelectionSets", "Selection Sets"), TEXT("Bold"), 18, FLinearColor::White)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(26.f).HeightOverride(26.f)
				[
					MakeHelperButton(LOCTEXT("NewSet", "+"), LOCTEXT("NewSetTip", "New selection set with the controls selected now."), [this]() { AddSelectionSet(); })
				]
			]
		]
		+ SScrollBox::Slot()
		[
			MakeCaption(LOCTEXT("SetHint", "(ctrl+click to set)\n(alt+click to edit name)"), TEXT("Regular"), 12, HintColor)
		]
		+ SScrollBox::Slot().Padding(0.f, 6.f, 0.f, 0.f)
		[
			// Room for the three rows of the classic picker, so the row below stays in its place.
			SNew(SBox).MinDesiredHeight(146.f)[ SAssignNew(SelectionSetBox, SVerticalBox) ]
		]
		+ SScrollBox::Slot()
		[
			SNew(SBox).HeightOverride(27.f)[ SelectRow ]
		]
		+ SScrollBox::Slot().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SAssignNew(LongSetBox, SVerticalBox)
		]);

	// Right: poses, filters and keys.
	AddTitle(703.0, 171.0, 218.0, LOCTEXT("PoseTitle", "Pose"));
	AddPose(703.0, 205.0, 107.0, LOCTEXT("CopyPose", "Copy"), LOCTEXT("CopyPoseTip", "Copy the pose. With controls selected, only those are copied."),
		[this](FString& Message) { return UTatoolsPoseLibrary::CopyPose(CopiedPose, Message); });
	Add(EEdge::Right, 812.0, 205.0, 109.0, LOCTEXT("MirrorPose", "Mirror"), LOCTEXT("MirrorPoseTip", "Swap left and right at the playhead."), [this]() { MirrorPose(); });
	AddPose(703.0, 235.0, 218.0, LOCTEXT("PastePose", "Paste Pose"), LOCTEXT("PastePoseTip", "Key the copied pose at the playhead. With controls selected, only those change."),
		[this](FString& Message) { return UTatoolsPoseLibrary::PastePose(CopiedPose, false, Message); });
	AddPose(703.0, 265.0, 218.0, LOCTEXT("PasteMirrored", "Paste Mirrored"), LOCTEXT("PasteMirroredTip", "Key the copied pose with left and right swapped."),
		[this](FString& Message) { return UTatoolsPoseLibrary::PastePose(CopiedPose, true, Message); });

	AddTitle(703.0, 453.0, 218.0, LOCTEXT("FilterTitle", "Filter"));
	Add(EEdge::Right, 703.0, 488.0, 150.0, LOCTEXT("AlignFirst", "Align to First"), LOCTEXT("AlignFirstTip", "Moves each curve so that the keys selected in the Curve Editor line up with the first one."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteAlignToKeyFilter(true); });
	Add(EEdge::Right, 855.0, 488.0, 66.0, LOCTEXT("AlignLast", "Last"), LOCTEXT("AlignLastTip", "Moves each curve so that the keys selected in the Curve Editor line up with the last one."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteAlignToKeyFilter(false); });
	Add(EEdge::Right, 703.0, 517.0, 218.0, LOCTEXT("Euler", "Euler"), LOCTEXT("EulerTip", "Takes the flips out of the rotation keys selected in the Curve Editor."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteEulerFilter(); });
	Add(EEdge::Right, 703.0, 547.0, 150.0, LOCTEXT("ShiftFirst", "Shift First to Now"), LOCTEXT("ShiftFirstTip", "Moves the keys selected in the Curve Editor in time, so that the first one is at the playhead."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteShiftKeysFilter(true); });
	Add(EEdge::Right, 855.0, 547.0, 66.0, LOCTEXT("ShiftLast", "Last"), LOCTEXT("ShiftLastTip", "Moves the keys selected in the Curve Editor in time, so that the last one is at the playhead."),
		[]() { UThreepeatAnimToolsBPLibrary::ThreepeatExecuteShiftKeysFilter(false); });

	AddPose(693.0, 686.0, 179.0, LOCTEXT("SwitchIKFK", "Switch IK/FK"), LOCTEXT("SwitchIKFKTip", "Switch the selected arm or leg between IK and FK at the playhead without changing the pose."),
		[](FString& Message) { return UTatoolsPoseLibrary::SwitchIKFK(Message); });
	AddPose(693.0, 716.0, 179.0, LOCTEXT("KeySelected", "Key Selected"), LOCTEXT("KeySelectedTip", "Key the selected controls at the playhead."),
		[](FString& Message) { return UTatoolsPoseLibrary::KeyControls(true, Message); });
	AddPose(693.0, 746.0, 179.0, LOCTEXT("KeyAll", "Key Whole Rig"), LOCTEXT("KeyAllTip", "Key every control at the playhead."),
		[](FString& Message) { return UTatoolsPoseLibrary::KeyControls(false, Message); });

	// The page, when there is more than one.
	auto HasPages = [this]() { return !Canvas->GetPage().IsEmpty() || Working->GetPages().Num() > 0; };
	Place(EEdge::Right, 596.0, 811.0, 190.0, 32.0,
		SNew(STextBlock).Text(LOCTEXT("ShowControls", "Show Controls")).Font(GetFont(TEXT("Bold"), 18)).ColorAndOpacity(FLinearColor::White).Justification(ETextJustify::Center)
		.Visibility_Lambda([this, HasPages]() { return HasPages() && !bHelperColumns ? EVisibility::HitTestInvisible : EVisibility::Collapsed; }));
	Place(EEdge::Right, 793.0, 806.0, 164.0, 40.0,
		SNew(SComboButton)
		.ToolTipText(LOCTEXT("ShowControlsTip", "Which page of buttons to show."))
		.OnGetMenuContent(this, &STatoolsPickerPanel::MakePageMenu)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Center)
		.Visibility_Lambda([HasPages]() { return HasPages() ? EVisibility::Visible : EVisibility::Collapsed; })
		.ButtonContent()
		[
			SNew(STextBlock).Text_Lambda([this]() { return GetPageLabel(Canvas->GetPage()); }).Font(GetFont(TEXT("Bold"), 16)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		]);
	Place(EEdge::Left, 10.0, 955.0, 150.0, 44.0,
		SNew(STextBlock).Text_Lambda([this]() { return GetPageLabel(Canvas->GetPage()); }).Font(GetFont(TEXT("Bold"), 24)).ColorAndOpacity(FLinearColor::White)
		.Justification(ETextJustify::Center).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		.Visibility_Lambda([this]() { return Working->PagesBelow > 0.f && !bHelperColumns ? EVisibility::HitTestInvisible : EVisibility::Collapsed; }));

	auto AddFavorites = [&](double Y, double Height, const FText& Title, TSharedPtr<SVerticalBox>& Box)
	{
		AddTitle(690.0, Y, 260.0, Title);
		Place(EEdge::Right, 690.0, Y + 33.0, 260.0, 22.0, MakeCaption(LOCTEXT("FavoriteHint", "(ctrl+click to set)"), TEXT("Regular"), 12, HintColor));
		Place(EEdge::Right, 712.0, Y + 58.0, 221.0, Height,
			SNew(SScrollBox)
			+ SScrollBox::Slot()[ SAssignNew(Box, SVerticalBox) ]);
	};
	AddFavorites(866.0, 120.0, LOCTEXT("LevelTitle", "Level Select"), LevelBox);
	AddFavorites(1050.0, 90.0, LOCTEXT("SequenceTitle", "Level Sequence Select"), SequenceBox);
	RebuildFavorites(false);
	RebuildFavorites(true);
}

void STatoolsPickerPanel::UpdateHelperLayout()
{
	using namespace TatoolsHelpers;
	if (bEditMode)
	{
		return; // The layout must not jump while buttons are being moved.
	}
	// The places of the helpers in the classic layout.
	static const FBox2D Taken[] = {
		FBox2D(FVector2D(92.0, 415.0), FVector2D(304.0, 868.0)),
		FBox2D(FVector2D(703.0, 171.0), FVector2D(921.0, 292.0)),
		FBox2D(FVector2D(703.0, 453.0), FVector2D(921.0, 574.0)),
		FBox2D(FVector2D(693.0, 686.0), FVector2D(872.0, 773.0)),
		FBox2D(FVector2D(596.0, 806.0), FVector2D(957.0, 846.0)),
		FBox2D(FVector2D(690.0, 866.0), FVector2D(950.0, FrameHeight)) };
	const FVector2D& Size = Working->CanvasSize;
	const double Fit = FMath::Min(ClassicWidth / FMath::Max(Size.X, 1.0), FrameHeight / FMath::Max(Size.Y, 1.0));
	const double Left = (ClassicWidth - Size.X * Fit) * 0.5;
	bHelperColumns = false;
	for (const FTatoolsPickerButton& Button : Working->Buttons)
	{
		const FVector2D Center = Button.Position * Fit + FVector2D(Left, 0.0);
		const FBox2D Box(Center - Button.Size * Fit * 0.5, Center + Button.Size * Fit * 0.5);
		for (const FBox2D& Place : Taken)
		{
			bHelperColumns |= Place.Intersect(Box);
		}
	}
	Invalidate(EInvalidateWidgetReason::Layout);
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
	LongSetBox->ClearChildren();
	const FSlateFontInfo Font = TatoolsHelpers::GetFont(TEXT("Regular"), 12);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	TSharedPtr<SHorizontalBox> Row;
	// Two sets in a row. Long names get a row of their own, under All, Body and Mirror.
	auto AddSet = [&](const FString& Name, const TSharedRef<SWidget>& Widget)
	{
		const TSharedRef<SWidget> Sized = SNew(SBox).HeightOverride(37.f)[ Widget ];
		if (Measure->Measure(Name, Font).X > 94.0)
		{
			LongSetBox->AddSlot().AutoHeight().Padding(2.f)[ Sized ];
			return;
		}
		if (!Row.IsValid() || Row->NumSlots() == 2)
		{
			SelectionSetBox->AddSlot().AutoHeight()[ SAssignNew(Row, SHorizontalBox) ];
		}
		Row->AddSlot().FillWidth(1.f).Padding(2.f)[ Sized ];
	};
	for (int32 Index = 0; Index < Working->SelectionSets.Num(); ++Index)
	{
		const FTatoolsSelectionSet& Set = Working->SelectionSets[Index];
		if (Index == RenamingSet)
		{
			TSharedPtr<SEditableTextBox> TextBox;
			AddSet(Set.Name,
				SAssignNew(TextBox, SEditableTextBox)
				.Font(Font)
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
				}));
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
		AddSet(Set.Name,
			SNew(SButton)
			.ButtonStyle(&TatoolsHelpers::GetSetStyle())
			.ButtonColorAndOpacity(Set.Color)
			.ContentPadding(FMargin(2.f, 0.f))
			.VAlign(VAlign_Center)
			.ToolTipText(FText::Format(LOCTEXT("SetTip", "{0}: {1} controls\n\nClick to select.\nShift+click adds them to the selection, Ctrl+Shift+click takes them out.\nCtrl+click fills this set with the controls selected now.\nAlt+click renames it."),
				FText::FromString(Set.Name), FText::AsNumber(Set.Controls.Num())))
			.OnClicked_Lambda([this, Index]()
			{
				OnSelectionSetClicked(Index);
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Text(FText::FromString(Set.Name)).Font(Font).ColorAndOpacity(FLinearColor::White)
				.Justification(ETextJustify::Center).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]);
	}
	if (Row.IsValid() && Row->NumSlots() == 1)
	{
		Row->AddSlot().FillWidth(1.f).Padding(2.f)[ SNew(SBox) ]; // Keeps the last one half a row wide.
	}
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
	const TSharedPtr<SVerticalBox>& Box = bLevels ? LevelBox : SequenceBox;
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
		Box->AddSlot().AutoHeight().Padding(2.f, 0.f, 2.f, 3.f)
		[
			SNew(SBox).HeightOverride(27.f)[ MakeHelperButton(Label, ToolTip, [this, bLevels, Index]() { OnFavoriteClicked(bLevels, Index); }) ]
		];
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
