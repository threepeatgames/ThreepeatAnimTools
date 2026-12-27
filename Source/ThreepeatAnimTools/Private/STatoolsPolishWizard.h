// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TatoolsLoopLibrary.h"
#include "TatoolsPolish.h"
#include "Widgets/SCompoundWidget.h"

/**
 * The window that adds anticipation, arcs and overlap one page at a time. The character shows every change right away.
 * Closing the window before Finish puts the keys back.
 */
class STatoolsPolishWizard : public SCompoundWidget
{
public:
	static const FName TabName;

	SLATE_BEGIN_ARGS(STatoolsPolishWizard) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STatoolsPolishWizard() override;

private:
	enum class EPage : uint8 { Start, Anticipation, Arcs, Overlap, Finish };

	TSharedRef<SWidget> MakeStartPage();
	TSharedRef<SWidget> MakeAnticipationPage();
	TSharedRef<SWidget> MakeArcsPage();
	TSharedRef<SWidget> MakeOverlapPage();
	TSharedRef<SWidget> MakeFinishPage();
	TSharedRef<SWidget> MakePage(const FText& Title, const FText& Help, const TSharedRef<SWidget>& Content);
	/** A labeled slider. Text shows the value in the animator's units. */
	TSharedRef<SWidget> MakeSlider(const FText& Label, const FText& ToolTip, float FTatoolsPolishSettings::* Value, float Max, TFunction<FText(float)> Text);
	FText GetFramesText(float Seconds) const;

	void Begin();
	void GoTo(EPage InPage);
	void Finish();
	void Cancel();
	/** Shows the changes with the settings of now, on the next tick. */
	void Refresh();
	EActiveTimerReturnType Update(double, float);
	FText GetResultText() const;

	EPage Page = EPage::Start;
	TatoolsLoop::FPolishSession Session;
	/** Each part starts at 0 and gets its usual amount when its page is first opened. */
	FTatoolsPolishSettings Settings;
	TArray<FName> FootControls = FTatoolsPolishSettings().FootControls;
	bool bRunning = false;
	bool bPending = false;
	bool bShowOriginal = false;
	bool bVisitedArcs = false;
	bool bVisitedOverlap = false;
	FText Problem;
};
