// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "STatoolsPickerCanvas.h"

#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/Base64.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace TatoolsCanvas
{
	/** Shift adds and Ctrl removes, the same as the classic picker's additive selection. */
	static ETatoolsSelectMode GetMode(const FPointerEvent& Event)
	{
		return Event.IsShiftDown() ? ETatoolsSelectMode::Add : Event.IsControlDown() ? ETatoolsSelectMode::Remove : ETatoolsSelectMode::Replace;
	}
}

void STatoolsPickerCanvas::Construct(const FArguments& InArgs)
{
	OnSelectControls = InArgs._OnSelectControls;
	OnSetValue = InArgs._OnSetValue;
	OnEditStarted = InArgs._OnEditStarted;
	OnEdited = InArgs._OnEdited;
	OnUndo = InArgs._OnUndo;
	OnPickedButtonsChanged = InArgs._OnPickedButtonsChanged;
}

void STatoolsPickerCanvas::SetPreset(const TSharedPtr<FTatoolsPickerPreset>& InPreset)
{
	Preset = InPreset;
	Hovered = INDEX_NONE;
	Sliding = INDEX_NONE;
	bDragging = false;
	const int32 NumButtons = Preset.IsValid() ? Preset->Buttons.Num() : 0;
	for (auto It = Picked.CreateIterator(); It; ++It)
	{
		if (*It >= NumButtons || !IsShown(Preset->Buttons[*It]))
		{
			It.RemoveCurrent();
		}
	}
	LoadBackground();
	Invalidate(EInvalidateWidgetReason::Paint);
}

void STatoolsPickerCanvas::LoadBackground()
{
	BackgroundTexture.Reset();
	BackgroundBrush = FSlateBrush();
	if (!Preset.IsValid())
	{
		return;
	}
	UTexture2D* Texture = nullptr;
	TArray<uint8> Bytes;
	if (!Preset->BackgroundPng.IsEmpty() && FBase64::Decode(Preset->BackgroundPng, Bytes))
	{
		Texture = FImageUtils::ImportBufferAsTexture2D(Bytes);
	}
	if (!Texture)
	{
		Texture = Cast<UTexture2D>(Preset->BackgroundTexture.TryLoad());
	}
	if (Texture)
	{
		BackgroundTexture.Reset(Texture);
		BackgroundBrush.SetResourceObject(Texture);
		BackgroundBrush.ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
		BackgroundBrush.DrawAs = ESlateBrushDrawType::Image;
	}
}

void STatoolsPickerCanvas::SetEditMode(bool bEnabled)
{
	bEditMode = bEnabled;
	SetPickedButtons({});
}

void STatoolsPickerCanvas::SetPage(const FString& InPage)
{
	Page = InPage;
	Hovered = INDEX_NONE;
	SetPickedButtons({}); // Or Delete would remove buttons nobody can see.
}

float STatoolsPickerCanvas::GetValue(const FTatoolsPickerButton& Button) const
{
	for (const FName& Control : Button.Controls)
	{
		if (const float* Value = Values.Find(Control))
		{
			return *Value;
		}
	}
	return 0.f;
}

float STatoolsPickerCanvas::GetSliderValue(const FTatoolsPickerButton& Button, const FVector2D& CanvasPosition)
{
	const double Left = Button.Position.X - Button.Size.X * 0.5;
	const double Alpha = FMath::Clamp((CanvasPosition.X - Left) / FMath::Max(Button.Size.X, 1.0), 0.0, 1.0);
	return float(FMath::Lerp(double(Button.Min), double(Button.Max), Alpha));
}

void STatoolsPickerCanvas::FinishSlider(const FVector2D& CanvasPosition)
{
	if (Preset.IsValid() && Preset->Buttons.IsValidIndex(Sliding))
	{
		const FTatoolsPickerButton& Button = Preset->Buttons[Sliding];
		OnSetValue.ExecuteIfBound(Button.Controls, GetSliderValue(Button, CanvasPosition), true);
	}
	Sliding = INDEX_NONE;
}

void STatoolsPickerCanvas::SetRigState(const TSet<FName>& InAvailable, const TSet<FName>& InSelected, const TMap<FName, float>& InValues)
{
	Values = InValues;
	Available = InAvailable;
	Selected = InSelected;
	Invalidate(EInvalidateWidgetReason::Paint);
}

void STatoolsPickerCanvas::SetPickedButtons(const TSet<int32>& Indices)
{
	Picked = Indices;
	OnPickedButtonsChanged.ExecuteIfBound();
	Invalidate(EInvalidateWidgetReason::Paint);
}

void STatoolsPickerCanvas::DeletePickedButtons()
{
	if (!Preset.IsValid() || Picked.Num() == 0)
	{
		return;
	}
	OnEditStarted.ExecuteIfBound();
	TArray<int32> Indices = Picked.Array();
	Indices.Sort([](int32 A, int32 B) { return A > B; });
	for (const int32 Index : Indices)
	{
		Preset->Buttons.RemoveAt(Index);
	}
	Hovered = INDEX_NONE;
	SetPickedButtons({});
	OnEdited.ExecuteIfBound();
}

void STatoolsPickerCanvas::Nudge(const FVector2D& Delta)
{
	OnEditStarted.ExecuteIfBound();
	for (const int32 Index : Picked)
	{
		Preset->Buttons[Index].Position += Delta;
	}
	OnEdited.ExecuteIfBound();
	Invalidate(EInvalidateWidgetReason::Paint);
}

FVector2D STatoolsPickerCanvas::ComputeDesiredSize(float) const
{
	return FVector2D(420.0, 500.0);
}

double STatoolsPickerCanvas::GetFit(const FGeometry& Geometry, FVector2D& OutOffset) const
{
	const FVector2D Size(Geometry.GetLocalSize());
	const FVector2D Canvas = Preset.IsValid() ? Preset->CanvasSize : FVector2D(1000.0, 1200.0);
	const double Fit = FMath::Max(0.01, FMath::Min(Size.X / Canvas.X, Size.Y / Canvas.Y));
	OutOffset = (Size - Canvas * Fit) * 0.5;
	return Fit;
}

FVector2D STatoolsPickerCanvas::ToCanvas(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
{
	FVector2D Offset;
	const double Fit = GetFit(Geometry, Offset);
	return (FVector2D(Geometry.AbsoluteToLocal(ScreenPosition)) - Offset) / Fit;
}

int32 STatoolsPickerCanvas::FindButton(const FVector2D& CanvasPosition) const
{
	if (Preset.IsValid())
	{
		// Last drawn is on top.
		for (int32 Index = Preset->Buttons.Num() - 1; Index >= 0; --Index)
		{
			const FTatoolsPickerButton& Button = Preset->Buttons[Index];
			if (!IsShown(Button))
			{
				continue;
			}
			const FVector2D Delta = CanvasPosition - Button.Position;
			if (FMath::Abs(Delta.X) <= Button.Size.X * 0.5 && FMath::Abs(Delta.Y) <= Button.Size.Y * 0.5)
			{
				return Index;
			}
		}
	}
	return INDEX_NONE;
}

TSet<int32> STatoolsPickerCanvas::FindButtonsInDrag() const
{
	TSet<int32> Result;
	const FVector2D Min = FVector2D::Min(DragStart, DragEnd);
	const FVector2D Max = FVector2D::Max(DragStart, DragEnd);
	for (int32 Index = 0; Preset.IsValid() && Index < Preset->Buttons.Num(); ++Index)
	{
		const FTatoolsPickerButton& Button = Preset->Buttons[Index];
		// Dragging over the body should not pick up its switches and sliders as well.
		if (!IsShown(Button) || (!bEditMode && Button.Kind != ETatoolsButtonKind::Select))
		{
			continue;
		}
		const FVector2D& Position = Button.Position;
		if (Position.X >= Min.X && Position.X <= Max.X && Position.Y >= Min.Y && Position.Y <= Max.Y)
		{
			Result.Add(Index);
		}
	}
	return Result;
}

int32 STatoolsPickerCanvas::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	FVector2D Offset;
	const double Fit = GetFit(AllottedGeometry, Offset);
	auto MakeRect = [&](const FVector2D& Min, const FVector2D& Size)
	{
		return AllottedGeometry.ToPaintGeometry(FVector2f(Size * Fit), FSlateLayoutTransform(FVector2f(Offset + Min * Fit)));
	};
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), White, ESlateDrawEffect::None, FLinearColor(0.008f, 0.01f, 0.014f));
	if (!Preset.IsValid())
	{
		return LayerId;
	}
	if (BackgroundTexture.IsValid() && (Page.IsEmpty() || Preset->PagesBelow > 0.f))
	{
		FSlateDrawElement::MakeBox(OutDrawElements, ++LayerId, MakeRect(Preset->BackgroundPosition, Preset->BackgroundSize), &BackgroundBrush, ESlateDrawEffect::None, FLinearColor::White);
	}

	const int32 HighlightLayer = ++LayerId;
	const int32 ButtonLayer = ++LayerId;
	const int32 FillLayer = ++LayerId;
	const int32 TextLayer = ++LayerId;
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	for (int32 Index = 0; Index < Preset->Buttons.Num(); ++Index)
	{
		const FTatoolsPickerButton& Button = Preset->Buttons[Index];
		if (!IsShown(Button))
		{
			continue;
		}
		int32 NumAvailable = 0, NumSelected = 0;
		for (const FName& Control : Button.Controls)
		{
			NumAvailable += Available.Contains(Control);
			NumSelected += Selected.Contains(Control);
		}
		const bool bAll = NumSelected > 0 && NumSelected == NumAvailable;
		const bool bPicked = bEditMode && Picked.Contains(Index);
		const FVector2D Min = Button.Position - Button.Size * 0.5;

		if (bAll || bPicked)
		{
			const FVector2D Border(3.0 / Fit, 3.0 / Fit);
			FSlateDrawElement::MakeBox(OutDrawElements, HighlightLayer, MakeRect(Min - Border, Button.Size + Border * 2.0), &ButtonBrush, ESlateDrawEffect::None,
				bPicked ? FLinearColor(1.f, 0.8f, 0.1f) : FLinearColor::White);
		}
		FLinearColor Color = Button.Color;
		if (NumAvailable == 0 && !bEditMode)
		{
			Color = FLinearColor(0.1f, 0.1f, 0.1f, 0.35f);
		}
		else if (bAll || Index == Hovered)
		{
			Color = FMath::Lerp(Color, FLinearColor::White, bAll ? 0.45f : 0.2f);
			Color.A = 1.f;
		}
		double Filled = 1.0;
		if (Button.Kind == ETatoolsButtonKind::Toggle)
		{
			Filled = GetValue(Button) > 0.5f ? 1.0 : 0.0;
		}
		else if (Button.Kind == ETatoolsButtonKind::Slider)
		{
			const double Range = double(Button.Max) - Button.Min;
			Filled = FMath::IsNearlyZero(Range) ? 0.0 : FMath::Clamp((GetValue(Button) - Button.Min) / Range, 0.0, 1.0);
		}
		// A switch that is off, and the empty part of a slider, show a dark version of the color.
		const FLinearColor Empty(Color.R * 0.25f, Color.G * 0.25f, Color.B * 0.25f, Color.A);
		FSlateDrawElement::MakeBox(OutDrawElements, ButtonLayer, MakeRect(Min, Button.Size), &ButtonBrush, ESlateDrawEffect::None, Filled < 1.0 ? Empty : Color);
		if (Filled > 0.0 && Filled < 1.0)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, FillLayer, MakeRect(Min, FVector2D(Button.Size.X * Filled, Button.Size.Y)), White, ESlateDrawEffect::None, Color);
		}

		if (!Button.Label.IsEmpty())
		{
			const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Clamp(FMath::RoundToInt32(12.0 * Fit), 6, 24));
			const FVector2D TextSize(Measure->Measure(Button.Label, Font));
			const FVector2D TextMin = Offset + Button.Position * Fit - TextSize * 0.5;
			FSlateDrawElement::MakeText(OutDrawElements, TextLayer, AllottedGeometry.ToPaintGeometry(FVector2f(TextSize), FSlateLayoutTransform(FVector2f(TextMin))),
				Button.Label, Font, ESlateDrawEffect::None, FLinearColor::White);
		}
	}

	if (bDragging && bMoved && !bMovingButtons)
	{
		const FVector2D Min = FVector2D::Min(DragStart, DragEnd);
		const FVector2D Max = FVector2D::Max(DragStart, DragEnd);
		FSlateDrawElement::MakeBox(OutDrawElements, ++LayerId, MakeRect(Min, Max - Min), White, ESlateDrawEffect::None, FLinearColor(0.2f, 0.5f, 1.f, 0.2f));
	}
	return LayerId;
}

FReply STatoolsPickerCanvas::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !Preset.IsValid())
	{
		return FReply::Unhandled();
	}
	DragStart = DragEnd = ToCanvas(Geometry, FVector2D(Event.GetScreenSpacePosition()));
	const int32 Index = FindButton(DragStart);
	if (!bEditMode && Index != INDEX_NONE && Preset->Buttons[Index].Kind == ETatoolsButtonKind::Slider)
	{
		Sliding = Index;
		OnSetValue.ExecuteIfBound(Preset->Buttons[Index].Controls, GetSliderValue(Preset->Buttons[Index], DragStart), false);
		return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}
	bDragging = true;
	bMoved = false;
	bMovingButtons = false;

	if (bEditMode && Index != INDEX_NONE)
	{
		TSet<int32> NewPicked = Picked;
		if (Event.IsControlDown())
		{
			NewPicked.Remove(Index);
		}
		else
		{
			if (!Event.IsShiftDown() && !Picked.Contains(Index))
			{
				NewPicked.Reset();
			}
			NewPicked.Add(Index);
			bMovingButtons = true;
		}
		SetPickedButtons(NewPicked);
	}
	return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
}

FReply STatoolsPickerCanvas::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const FVector2D Position = ToCanvas(Geometry, FVector2D(Event.GetScreenSpacePosition()));
	if (Sliding != INDEX_NONE)
	{
		DragEnd = Position;
		if (Preset.IsValid() && Preset->Buttons.IsValidIndex(Sliding))
		{
			const FTatoolsPickerButton& Button = Preset->Buttons[Sliding];
			OnSetValue.ExecuteIfBound(Button.Controls, GetSliderValue(Button, Position), false);
		}
		return FReply::Handled();
	}
	if (!bDragging)
	{
		const int32 NewHovered = FindButton(Position);
		if (NewHovered != Hovered)
		{
			Hovered = NewHovered;
			FString Tip;
			if (Hovered != INDEX_NONE)
			{
				const TArray<FName>& Controls = Preset->Buttons[Hovered].Controls;
				const int32 NumShown = FMath::Min(Controls.Num(), 12);
				for (int32 Index = 0; Index < NumShown; ++Index)
				{
					Tip += (Index > 0 ? TEXT("\n") : TEXT("")) + Controls[Index].ToString();
				}
				if (NumShown < Controls.Num())
				{
					Tip += FString::Printf(TEXT("\n+ %d more"), Controls.Num() - NumShown);
				}
			}
			SetToolTipText(FText::FromString(Tip));
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		return FReply::Unhandled();
	}

	// A small dead zone, so a click with a shaky hand is still a click.
	FVector2D Offset;
	if (!bMoved && FVector2D::Distance(Position, DragStart) * GetFit(Geometry, Offset) < 4.0)
	{
		return FReply::Handled();
	}
	if (bMovingButtons)
	{
		if (!bMoved)
		{
			OnEditStarted.ExecuteIfBound();
		}
		for (const int32 Index : Picked)
		{
			FVector2D& ButtonPosition = Preset->Buttons[Index].Position;
			ButtonPosition += Position - DragEnd;
		}
	}
	bMoved = true;
	DragEnd = Position;
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled();
}

FReply STatoolsPickerCanvas::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() == EKeys::LeftMouseButton && Sliding != INDEX_NONE)
	{
		FinishSlider(ToCanvas(Geometry, FVector2D(Event.GetScreenSpacePosition())));
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !bDragging)
	{
		return FReply::Unhandled();
	}
	bDragging = false;
	const ETatoolsSelectMode Mode = TatoolsCanvas::GetMode(Event);

	if (bEditMode)
	{
		if (bMovingButtons)
		{
			if (bMoved)
			{
				// Buttons stay on the canvas, or there would be no way to grab them again.
				for (const int32 Index : Picked)
				{
					FVector2D& Position = Preset->Buttons[Index].Position;
					Position = FVector2D::Max(FVector2D::ZeroVector, FVector2D::Min(Position, Preset->CanvasSize)).RoundToVector();
				}
				OnEdited.ExecuteIfBound();
			}
		}
		else
		{
			TSet<int32> InDrag = bMoved ? FindButtonsInDrag() : TSet<int32>();
			SetPickedButtons(Mode == ETatoolsSelectMode::Add ? Picked.Union(InDrag) : Mode == ETatoolsSelectMode::Remove ? Picked.Difference(InDrag) : InDrag);
		}
	}
	else
	{
		TSet<int32> Indices;
		if (bMoved)
		{
			Indices = FindButtonsInDrag();
		}
		else if (const int32 Index = FindButton(DragStart); Index != INDEX_NONE)
		{
			const FTatoolsPickerButton& Button = Preset->Buttons[Index];
			if (Button.Kind == ETatoolsButtonKind::Toggle)
			{
				OnSetValue.ExecuteIfBound(Button.Controls, GetValue(Button) > 0.5f ? 0.f : 1.f, true);
				return FReply::Handled().ReleaseMouseCapture();
			}
			Indices.Add(Index);
		}
		TSet<FName> Controls;
		for (const int32 Index : Indices)
		{
			Controls.Append(Preset->Buttons[Index].Controls);
		}
		// An empty click clears the selection, as it does in the viewport.
		OnSelectControls.ExecuteIfBound(Controls.Array(), Mode);
	}
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled().ReleaseMouseCapture();
}

void STatoolsPickerCanvas::OnMouseLeave(const FPointerEvent& Event)
{
	SLeafWidget::OnMouseLeave(Event);
	Hovered = INDEX_NONE;
	Invalidate(EInvalidateWidgetReason::Paint);
}

void STatoolsPickerCanvas::OnMouseCaptureLost(const FCaptureLostEvent& Event)
{
	SLeafWidget::OnMouseCaptureLost(Event);
	if (Sliding != INDEX_NONE)
	{
		FinishSlider(DragEnd); // Closes the undo step.
	}
	if (bDragging && bMovingButtons && bMoved)
	{
		OnEdited.ExecuteIfBound(); // The buttons already moved, so save them where they are.
	}
	bDragging = false;
}

FReply STatoolsPickerCanvas::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (!bEditMode || !Preset.IsValid())
	{
		return FReply::Unhandled();
	}
	const FKey Key = Event.GetKey();
	if (Key == EKeys::Z && Event.IsControlDown())
	{
		OnUndo.ExecuteIfBound();
		return FReply::Handled();
	}
	if (Picked.Num() > 0)
	{
		if (Key == EKeys::Delete || Key == EKeys::BackSpace)
		{
			DeletePickedButtons();
			return FReply::Handled();
		}
		const double Step = Event.IsShiftDown() ? 10.0 : 1.0;
		const FVector2D Delta = Key == EKeys::Left ? FVector2D(-Step, 0) : Key == EKeys::Right ? FVector2D(Step, 0)
			: Key == EKeys::Up ? FVector2D(0, -Step) : Key == EKeys::Down ? FVector2D(0, Step) : FVector2D::ZeroVector;
		if (!Delta.IsZero())
		{
			Nudge(Delta);
			return FReply::Handled();
		}
	}
	return FReply::Unhandled();
}
