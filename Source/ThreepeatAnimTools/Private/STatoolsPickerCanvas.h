// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/SlateBrush.h"
#include "TatoolsPickerPreset.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

enum class ETatoolsSelectMode : uint8
{
	Replace,
	Add,
	Remove
};

/**
 * Draws a preset and turns clicks into control selection. In edit mode it moves and selects buttons instead.
 * The canvas edits the preset it is given and reports each finished edit, so the owner can save and undo.
 */
class STatoolsPickerCanvas : public SLeafWidget
{
public:
	/** bFinished is false while a slider is being dragged. */
	DECLARE_DELEGATE_ThreeParams(FOnSetValue, const TArray<FName>& /*Controls*/, float /*Value*/, bool /*bFinished*/);
	DECLARE_DELEGATE_TwoParams(FOnSelectControls, const TArray<FName>& /*Controls*/, ETatoolsSelectMode /*Mode*/);

	SLATE_BEGIN_ARGS(STatoolsPickerCanvas) {}
		SLATE_EVENT(FOnSelectControls, OnSelectControls)
		SLATE_EVENT(FOnSetValue, OnSetValue)
		/** Called just before buttons change, so the owner can store an undo step. */
		SLATE_EVENT(FSimpleDelegate, OnEditStarted)
		SLATE_EVENT(FSimpleDelegate, OnEdited)
		SLATE_EVENT(FSimpleDelegate, OnUndo)
		SLATE_EVENT(FSimpleDelegate, OnPickedButtonsChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Shows a preset. The canvas keeps the pointer and edits through it. */
	void SetPreset(const TSharedPtr<FTatoolsPickerPreset>& InPreset);
	void SetEditMode(bool bEnabled);

	/** Shows the buttons of one page. An empty name is the main page. The others can keep its upper part, see PagesBelow. */
	void SetPage(const FString& InPage);
	const FString& GetPage() const { return Page; }

	/**
	 * Which controls the rig has, which of those are selected, and the values of its on/off and number controls.
	 * Buttons for missing controls are greyed out.
	 */
	void SetRigState(const TSet<FName>& InAvailable, const TSet<FName>& InSelected, const TMap<FName, float>& InValues);

	const TSet<int32>& GetPickedButtons() const { return Picked; }
	void SetPickedButtons(const TSet<int32>& Indices);
	void DeletePickedButtons();

	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseLeave(const FPointerEvent& Event) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override;
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	/** Fits the canvas into the widget, centered. Returns pixels per canvas unit. */
	double GetFit(const FGeometry& Geometry, FVector2D& OutOffset) const;
	FVector2D ToCanvas(const FGeometry& Geometry, const FVector2D& ScreenPosition) const;
	bool IsShown(const FTatoolsPickerButton& Button) const
	{
		return Button.Page == Page || (Button.Page.IsEmpty() && Preset->PagesBelow > 0.f && Button.Position.Y < Preset->PagesBelow);
	}
	/** Value of the first of the button's controls that has one. */
	float GetValue(const FTatoolsPickerButton& Button) const;
	/** Value that a slider has at a place on the canvas. */
	static float GetSliderValue(const FTatoolsPickerButton& Button, const FVector2D& CanvasPosition);
	void FinishSlider(const FVector2D& CanvasPosition);
	int32 FindButton(const FVector2D& CanvasPosition) const;
	TSet<int32> FindButtonsInDrag() const;
	void LoadBackground();
	void Nudge(const FVector2D& Delta);

	TSharedPtr<FTatoolsPickerPreset> Preset;
	TSet<FName> Available;
	TSet<FName> Selected;
	TMap<FName, float> Values;
	FString Page;
	bool bEditMode = false;

	TStrongObjectPtr<UTexture2D> BackgroundTexture;
	FSlateBrush BackgroundBrush;
	FSlateRoundedBoxBrush ButtonBrush = FSlateRoundedBoxBrush(FLinearColor::White, 5.f);

	TSet<int32> Picked;
	int32 Hovered = INDEX_NONE;
	/** The slider being dragged. */
	int32 Sliding = INDEX_NONE;

	bool bDragging = false;
	bool bMovingButtons = false;
	bool bMoved = false;
	FVector2D DragStart = FVector2D::ZeroVector;
	FVector2D DragEnd = FVector2D::ZeroVector;

	FOnSelectControls OnSelectControls;
	FOnSetValue OnSetValue;
	FSimpleDelegate OnEditStarted;
	FSimpleDelegate OnEdited;
	FSimpleDelegate OnUndo;
	FSimpleDelegate OnPickedButtonsChanged;
};
