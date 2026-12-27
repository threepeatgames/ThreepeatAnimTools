// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "STatoolsPolishWizard.h"

#include "Brushes/SlateColorBrush.h"
#include "Framework/Notifications/NotificationManager.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STatoolsPolishWizard"

const FName STatoolsPolishWizard::TabName(TEXT("TatoolsPolishWizard"));

void STatoolsPolishWizard::Construct(const FArguments& InArgs)
{
	const TPair<EPage, FText> Names[] = {
		{ EPage::Anticipation, LOCTEXT("Step1", "1  Anticipation") },
		{ EPage::Arcs, LOCTEXT("Step2", "2  Arcs") },
		{ EPage::Overlap, LOCTEXT("Step3", "3  Overlap") },
		{ EPage::Finish, LOCTEXT("Step4", "4  Finish") } };
	const TSharedRef<SWrapBox> Steps = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	for (const TPair<EPage, FText>& Name : Names)
	{
		Steps->AddSlot()
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsEnabled_Lambda([this]() { return bRunning; })
			.IsChecked_Lambda([this, Step = Name.Key]() { return Page == Step ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Step = Name.Key](ECheckBoxState) { GoTo(Step); })
			[
				SNew(STextBlock).Margin(FMargin(8.f, 3.f)).Text(Name.Value)
			]
		];
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(10.f)[ Steps ]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(10.f, 0.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return int32(Page); })
				+ SWidgetSwitcher::Slot()[ MakeStartPage() ]
				+ SWidgetSwitcher::Slot()[ MakeAnticipationPage() ]
				+ SWidgetSwitcher::Slot()[ MakeArcsPage() ]
				+ SWidgetSwitcher::Slot()[ MakeOverlapPage() ]
				+ SWidgetSwitcher::Slot()[ MakeFinishPage() ]
			]
			+ SScrollBox::Slot().Padding(0.f, 10.f)
			[
				SNew(STextBlock).AutoWrapText(true).Text(this, &STatoolsPolishWizard::GetResultText)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(10.f, 4.f)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(12.f, 4.f))
			.Visibility_Lambda([this]() { return bRunning ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SWrapBox::Slot()
			[
				SNew(SButton)
				.Text_Lambda([]() { return ULevelSequenceEditorBlueprintLibrary::IsPlaying() ? LOCTEXT("Pause", "Pause") : LOCTEXT("Play", "Play"); })
				.ToolTipText(LOCTEXT("PlayTip", "Plays the sequence. Turn on looping in Sequencer to keep watching while you move the sliders."))
				.OnClicked_Lambda([]()
				{
					if (ULevelSequenceEditorBlueprintLibrary::IsPlaying())
					{
						ULevelSequenceEditorBlueprintLibrary::Pause();
					}
					else
					{
						ULevelSequenceEditorBlueprintLibrary::Play();
					}
					return FReply::Handled();
				})
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("OriginalTip", "Shows the motion without any of these changes, to compare."))
				.IsChecked_Lambda([this]() { return bShowOriginal ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bShowOriginal = State == ECheckBoxState::Checked; Refresh(); })
				[
					SNew(STextBlock).Text(LOCTEXT("Original", "Show original"))
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(10.f)
		[
			SNew(SHorizontalBox).Visibility_Lambda([this]() { return bRunning ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("Cancel", "Cancel")).ToolTipText(LOCTEXT("CancelTip", "Puts every key back as it was."))
				.OnClicked_Lambda([this]() { Cancel(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
			[
				SNew(SButton).Text(LOCTEXT("Back", "Back")).IsEnabled_Lambda([this]() { return Page > EPage::Anticipation; })
				.OnClicked_Lambda([this]() { GoTo(EPage(uint8(Page) - 1)); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
				.Text_Lambda([this]() { return Page == EPage::Finish ? LOCTEXT("Keep", "Keep changes") : LOCTEXT("Next", "Next"); })
				.OnClicked_Lambda([this]()
				{
					if (Page == EPage::Finish)
					{
						Finish();
					}
					else
					{
						GoTo(EPage(uint8(Page) + 1));
					}
					return FReply::Handled();
				})
			]
		]
	];
	RegisterActiveTimer(0.05f, FWidgetActiveTimerDelegate::CreateSP(this, &STatoolsPolishWizard::Update));
}

STatoolsPolishWizard::~STatoolsPolishWizard()
{
	if (bRunning && !IsEngineExitRequested() && Session.IsCurrent())
	{
		Session.Cancel();
	}
}

TSharedRef<SWidget> STatoolsPolishWizard::MakePage(const FText& Title, const FText& Help, const TSharedRef<SWidget>& Content)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 13)).Text(Title)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(STextBlock).AutoWrapText(true).Text(Help)
		]
		+ SVerticalBox::Slot().AutoHeight()[ Content ];
}

TSharedRef<SWidget> STatoolsPolishWizard::MakeSlider(const FText& Label, const FText& ToolTip, float FTatoolsPolishSettings::* Value, float Max, TFunction<FText(float)> Text)
{
	// The editor's own slider track is almost as dark as the window behind it.
	static const FSliderStyle Style = FSliderStyle(FAppStyle::Get().GetWidgetStyle<FSliderStyle>("Slider"))
		.SetNormalBarImage(FSlateColorBrush(FLinearColor(0.25f, 0.25f, 0.25f)))
		.SetHoveredBarImage(FSlateColorBrush(FLinearColor(0.4f, 0.4f, 0.4f)))
		.SetBarThickness(4.f);
	return SNew(SHorizontalBox).ToolTipText(ToolTip)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(110.f)[ SNew(STextBlock).Text(Label) ]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(4.f, 6.f)
		[
			SNew(SSlider).Style(&Style).MinValue(0.f).MaxValue(Max)
			.Value_Lambda([this, Value]() { return Settings.*Value; })
			.OnValueChanged_Lambda([this, Value](float New)
			{
				Settings.*Value = New;
				bShowOriginal = false;
				Refresh();
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(90.f)[ SNew(STextBlock).Text_Lambda([this, Value, Text]() { return Text(Settings.*Value); }) ]
		];
}

FText STatoolsPolishWizard::GetFramesText(float Seconds) const
{
	FNumberFormattingOptions OneDigit;
	OneDigit.SetMaximumFractionalDigits(1);
	return FText::Format(LOCTEXT("Frames", "{0} frames"), FText::AsNumber(Seconds * Session.GetFramesPerSecond(), &OneDigit));
}

TSharedRef<SWidget> STatoolsPolishWizard::MakeStartPage()
{
	return MakePage(LOCTEXT("StartTitle", "Add anticipation, arcs and overlap"),
		LOCTEXT("StartHelp", "Works on smooth keys: after Blocking to spline, or on any other animation of the rig. You see every change on the character while you tune it, and nothing is kept until the last page.\n\n1. In Sequencer, set the range with I and O. Without one, the playback range is used.\n2. To change only some parts, select their controls. Otherwise the whole body takes part.\n3. Press Start."),
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(LOCTEXT("Start", "Start"))
			.OnClicked_Lambda([this]() { Begin(); return FReply::Handled(); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f, 0.f, 2.f)
		[
			SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("FeetLabel", "Foot controls. Legs are left alone so that planted feet do not slide. Change these for rigs with other names."))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SEditableTextBox)
			.Text_Lambda([this]()
			{
				return FText::FromString(FString::JoinBy(FootControls, TEXT(", "), [](const FName& Name) { return Name.ToString(); }));
			})
			.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
			{
				TArray<FString> Names;
				Text.ToString().ParseIntoArray(Names, TEXT(","));
				FootControls.Reset();
				for (const FString& Name : Names)
				{
					if (!Name.TrimStartAndEnd().IsEmpty())
					{
						FootControls.Add(FName(*Name.TrimStartAndEnd()));
					}
				}
			})
		]);
}

TSharedRef<SWidget> STatoolsPolishWizard::MakeAnticipationPage()
{
	return MakePage(LOCTEXT("AnticipationTitle", "Anticipation"),
		LOCTEXT("AnticipationHelp", "The character goes a little the other way before each move. The wind-up is taken from the hold before the move, so poses and arrivals stay on their frames."),
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSlider(LOCTEXT("Size", "Size"), LOCTEXT("SizeTip", "How far it goes back, as a share of the move. Heavy or cartoony moves need more. 0 turns it off."),
				&FTatoolsPolishSettings::Anticipation, 0.5f, [](float Value) { return FText::AsPercent(Value); })
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSlider(LOCTEXT("Length", "Length"), LOCTEXT("LengthTip", "How long the wind-up takes. Longer feels heavier. When a hold is shorter than this, the wind-up gets shorter and smaller."),
				&FTatoolsPolishSettings::AnticipationTime, 1.f, [this](float Value) { return GetFramesText(Value); })
		]);
}

TSharedRef<SWidget> STatoolsPolishWizard::MakeArcsPage()
{
	const TPair<ETatoolsArcDirection, FText> Ways[] = {
		{ ETatoolsArcDirection::AroundShoulder, LOCTEXT("Around", "Around the shoulder") },
		{ ETatoolsArcDirection::Up, LOCTEXT("Up", "Up") },
		{ ETatoolsArcDirection::Down, LOCTEXT("Down", "Down") } };
	const TSharedRef<SWrapBox> Buttons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	for (const TPair<ETatoolsArcDirection, FText>& Way : Ways)
	{
		Buttons->AddSlot()
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([this, Direction = Way.Key]() { return Settings.ArcDirection == Direction ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Direction = Way.Key](ECheckBoxState) { Settings.ArcDirection = Direction; bShowOriginal = false; Refresh(); })
			[
				SNew(STextBlock).Margin(FMargin(8.f, 3.f)).Text(Way.Value)
			]
		];
	}
	return MakePage(LOCTEXT("ArcsTitle", "Arcs"),
		LOCTEXT("ArcsHelp", "Hands on IK controls cut straight from pose to pose. This bends their path. Around the shoulder never makes an arm reach further than in your poses. Up and Down bend everything that travels, also the hips, so select the controls you want before you start."),
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSlider(LOCTEXT("ArcAmount", "Amount"), LOCTEXT("ArcAmountTip", "How much the path bends. 0 turns it off."),
				&FTatoolsPolishSettings::Arcs, 1.f, [](float Value) { return FText::AsPercent(Value); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f)[ Buttons ]);
}

TSharedRef<SWidget> STatoolsPolishWizard::MakeOverlapPage()
{
	return MakePage(LOCTEXT("OverlapTitle", "Overlap"),
		LOCTEXT("OverlapHelp", "The hips lead, and the spine, head, arms and fingers follow in turn. They reach each pose a little late and settle on it. In a pose without a hold, the late parts do not get there completely."),
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSlider(LOCTEXT("Delay", "Delay"), LOCTEXT("DelayTip", "How late the parts furthest from the hips arrive. The parts in between get a share of it. 0 turns overlap off."),
				&FTatoolsPolishSettings::Overlap, 0.3f, [this](float Value) { return GetFramesText(Value); })
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSlider(LOCTEXT("Follow", "Follow-through"), LOCTEXT("FollowTip", "How far the late parts swing past their pose before they settle. 0 is stiff."),
				&FTatoolsPolishSettings::FollowThrough, 1.f, [](float Value) { return FText::AsPercent(Value); })
		]);
}

TSharedRef<SWidget> STatoolsPolishWizard::MakeFinishPage()
{
	return MakePage(LOCTEXT("FinishTitle", "Keep these changes?"),
		LOCTEXT("FinishHelp", "Play it once more, and compare it with Show original. You can go back to any page. After Keep changes, one undo takes everything back."),
		SNullWidget::NullWidget);
}

FText STatoolsPolishWizard::GetResultText() const
{
	if (!Problem.IsEmpty() || !bRunning)
	{
		return Problem;
	}
	const TatoolsLoop::FPolishReport& Report = Session.GetReport();
	FNumberFormattingOptions OneDigit;
	OneDigit.SetMaximumFractionalDigits(1);
	switch (Page)
	{
	case EPage::Anticipation:
		return FText::Format(LOCTEXT("WindUps", "Moves with a hold to wind up in: {0}. Moves without one, which stay as they are: {1}.\n\n{2}"),
			FText::AsNumber(Report.NumWindUps), FText::AsNumber(Report.NumWithoutHold), Session.GetSummary());
	case EPage::Arcs:
		return Report.NumArcs == 0
			? LOCTEXT("NoArcs", "No path bends with these settings. The hands may swing already, or use FK, which moves them in arcs by itself.")
			: FText::Format(LOCTEXT("ArcCount", "Paths that bend: {0}, by up to {1} cm."), FText::AsNumber(Report.NumArcs), FText::AsNumber(Report.LargestArc, &OneDigit));
	case EPage::Overlap:
		return FText::Format(LOCTEXT("TrailCount", "Controls that arrive late: {0}."), FText::AsNumber(Report.NumTrailing));
	default:
		return FText::Format(LOCTEXT("Total", "Changed controls: {0}.\n{1}"), FText::AsNumber(Report.NumControls), Session.GetSummary());
	}
}

void STatoolsPolishWizard::Begin()
{
	FString Message;
	Settings = FTatoolsPolishSettings();
	Settings.FootControls = FootControls;
	bRunning = Session.Begin(FootControls, Message);
	Problem = FText::FromString(Message);
	if (bRunning)
	{
		Settings.Arcs = 0.f;
		Settings.Overlap = 0.f;
		bVisitedArcs = bVisitedOverlap = bShowOriginal = false;
		GoTo(EPage::Anticipation);
	}
}

void STatoolsPolishWizard::GoTo(EPage InPage)
{
	Page = InPage;
	const FTatoolsPolishSettings Usual;
	if (Page == EPage::Arcs && !bVisitedArcs)
	{
		bVisitedArcs = true;
		Settings.Arcs = Usual.Arcs;
	}
	if (Page == EPage::Overlap && !bVisitedOverlap)
	{
		bVisitedOverlap = true;
		Settings.Overlap = Usual.Overlap;
	}
	Refresh();
}

void STatoolsPolishWizard::Refresh()
{
	bPending = true;
}

EActiveTimerReturnType STatoolsPolishWizard::Update(double, float)
{
	if (!bRunning)
	{
		return EActiveTimerReturnType::Continue;
	}
	if (!Session.IsCurrent())
	{
		// Undo, or a key changed by hand. Starting from the old keys again would throw that away.
		bRunning = bPending = false;
		Session = TatoolsLoop::FPolishSession();
		Page = EPage::Start;
		Problem = LOCTEXT("Changed", "The keys were changed outside this window, so it stopped and left them as they are. Undo takes back what it had done. Press Start to begin again.");
		return EActiveTimerReturnType::Continue;
	}
	if (bPending)
	{
		bPending = false;
		if (bShowOriginal)
		{
			Session.ShowOriginal();
		}
		else
		{
			Session.Apply(Settings);
		}
	}
	return EActiveTimerReturnType::Continue;
}

void STatoolsPolishWizard::Finish()
{
	// The preview is a tick behind the sliders, and may be showing the original.
	if (Session.IsCurrent())
	{
		const bool bChanged = Session.Apply(Settings);
		if (!bChanged)
		{
			Session.Cancel();
		}
		FNotificationInfo Info(bChanged ? LOCTEXT("Kept", "Added to the keys. One undo takes it back.") : LOCTEXT("NothingKept", "Everything is turned off, so the keys stayed as they were."));
		Info.ExpireDuration = 4.f;
		FSlateNotificationManager::Get().AddNotification(Info);
		bRunning = bPending = false;
		Session = TatoolsLoop::FPolishSession();
		Page = EPage::Start;
	}
}

void STatoolsPolishWizard::Cancel()
{
	if (Session.IsCurrent())
	{
		Session.Cancel();
		bRunning = bPending = false;
		Problem = FText::GetEmpty();
		Page = EPage::Start;
	}
}

#undef LOCTEXT_NAMESPACE
