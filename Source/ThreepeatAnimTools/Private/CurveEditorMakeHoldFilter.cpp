// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "CurveEditorMakeHoldFilter.h"
#include "ThreepeatAnimTools.h"

#include "CurveDataAbstraction.h"
#include "CurveEditor.h"
#include "CurveEditorSelection.h"
#include "CurveModel.h"
#include "ITimeSlider.h"
#include "Math/UnrealMathUtility.h"

namespace TatoolsMakeHold
{
	/** One semi-implicit Euler step of a damped spring pulling CurrentValue toward TargetValue. */
	static void SpringStep(double& CurrentValue, double TargetValue, double& Velocity, double DeltaTime, double Stiffness, double Damping)
	{
		const double Displacement = CurrentValue - TargetValue;
		const double SpringAcceleration = (-Stiffness * Displacement) - (Damping * Velocity);

		Velocity += SpringAcceleration * DeltaTime;
		CurrentValue += Velocity * DeltaTime;
	}
}

bool UCurveEditorMakeHoldFilter::CanApplyFilter_Impl(TSharedRef<FCurveEditor> InCurveEditor)
{
	return InCurveEditor->GetSelection().Count() > 0;
}

void UCurveEditorMakeHoldFilter::ApplyFilter_Impl(TSharedRef<FCurveEditor> InCurveEditor, const TMap<FCurveModelID, FKeyHandleSet>& InKeysToOperateOn, TMap<FCurveModelID, FKeyHandleSet>& OutKeysToSelect)
{
	TArray<FKeyHandle> KeyHandles;
	TArray<FKeyHandle> KeyHandlesToDelete, KeyHandlesToModify;
	TArray<FKeyPosition> SelectedKeyPositions;
	TArray<FKeyPosition> NewKeyPositions;

	const double frameInterval = InCurveEditor->InputSnapRateAttribute.Get().AsInterval();
	const FKeyAttributes DefaultKeyAttributes = InCurveEditor->GetDefaultKeyAttribute().Get();

	// Playhead time, passed to RemoveKeys the same way FCurveEditor::DeleteSelection does.
	double CurrentTime = 0.0;
	if (TSharedPtr<ITimeSliderController> TimeSliderController = InCurveEditor->GetTimeSliderController())
	{
		CurrentTime = TimeSliderController->GetTickResolution().AsSeconds(TimeSliderController->GetScrubPosition());
	}

	UE_LOG(LogTatools, Verbose, TEXT("MakeHold: num curves: %d"), InKeysToOperateOn.Num());

	for (const TTuple<FCurveModelID, FKeyHandleSet>& Pair : InKeysToOperateOn)
	{
		// first check if curve exists
		FCurveModel* Curve = InCurveEditor->FindCurve(Pair.Key);
		if (!Curve)
		{
			continue;
		}

		KeyHandles.Reset(Pair.Value.Num());
		KeyHandles.Append(Pair.Value.AsArray().GetData(), Pair.Value.Num());

		// Get all the selected keys
		SelectedKeyPositions.SetNum(KeyHandles.Num());
		Curve->GetKeyPositions(KeyHandles, SelectedKeyPositions);

		// Find the hull of the range of the selected keys
		double MinKey = TNumericLimits<double>::Max(), MaxKey = TNumericLimits<double>::Lowest();
		for (const FKeyPosition& Key : SelectedKeyPositions)
		{
			MinKey = FMath::Min(Key.InputValue, MinKey);
			MaxKey = FMath::Max(Key.InputValue, MaxKey);
		}

		// Get all keys that exist between the time range
		KeyHandles.Reset();
		Curve->GetKeys(MinKey, MaxKey, TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), KeyHandles);

		if (KeyHandles.Num() < 2)
		{
			continue;
		}

		// get the key positions for every key in the range
		SelectedKeyPositions.SetNum(KeyHandles.Num());
		Curve->GetKeyPositions(KeyHandles, SelectedKeyPositions);

		const int32 lastKeyNum = KeyHandles.Num() - 1;
		const double holdStartTime = SelectedKeyPositions[0].InputValue;
		const double holdEndTime = SelectedKeyPositions[lastKeyNum].InputValue;
		const double holdValue = bHoldOnLast ? SelectedKeyPositions[lastKeyNum].OutputValue : SelectedKeyPositions[0].OutputValue;

		// Sample the incoming velocity before any keys change.
		double inboundVelocity = 0.0;
		if (bOvershoot && OvershootPrerollHistorySeconds > 0.f)
		{
			double valueAtStart = 0.0, valueBeforeStart = 0.0;
			if (Curve->Evaluate(holdStartTime, valueAtStart) && Curve->Evaluate(holdStartTime - OvershootPrerollHistorySeconds, valueBeforeStart))
			{
				inboundVelocity = (valueAtStart - valueBeforeStart) / OvershootPrerollHistorySeconds;
			}
			UE_LOG(LogTatools, Verbose, TEXT("MakeHold: inbound velocity %f"), inboundVelocity);
		}

		// Pin the first and last keys to the hold value and delete everything in between.
		NewKeyPositions.Reset();
		KeyHandlesToDelete.Reset();
		KeyHandlesToModify.Reset();

		KeyHandlesToModify.Add(KeyHandles[0]);
		KeyHandlesToModify.Add(KeyHandles[lastKeyNum]);
		NewKeyPositions.Add(FKeyPosition(holdStartTime, holdValue));
		NewKeyPositions.Add(FKeyPosition(holdEndTime, holdValue));

		for (int32 KeyIndex = 1; KeyIndex < lastKeyNum; KeyIndex++)
		{
			KeyHandlesToDelete.Add(KeyHandles[KeyIndex]);
		}

		Curve->Modify();
		Curve->SetKeyPositions(KeyHandlesToModify, NewKeyPositions);
		Curve->RemoveKeys(KeyHandlesToDelete, CurrentTime);

		if (frameInterval <= 0.0)
		{
			continue;
		}

		if (bOvershoot && !FMath::IsNearlyZero(inboundVelocity))
		{
			// Bake one key per frame between the ends, springing from the hold value with the inbound velocity.
			constexpr int32 SubStepsPerFrame = 8;
			const double subStep = frameInterval / SubStepsPerFrame;
			double currentValue = holdValue;
			double velocity = inboundVelocity;

			for (double keyTime = holdStartTime + frameInterval; keyTime < holdEndTime - (frameInterval * 0.5); keyTime += frameInterval)
			{
				for (int32 Step = 0; Step < SubStepsPerFrame; ++Step)
				{
					TatoolsMakeHold::SpringStep(currentValue, holdValue, velocity, subStep, OvershootSpringConstant, OvershootDamping);
				}
				Curve->AddKey(FKeyPosition(keyTime, currentValue), DefaultKeyAttributes);
			}
		}
		else
		{
			// Plain hold: one extra key in the middle so the hold stays flat regardless of tangents.
			const int32 numFramesPastFirst = FMath::RoundToInt(((holdEndTime - holdStartTime) / 2.0) / frameInterval);
			if (numFramesPastFirst > 0)
			{
				Curve->AddKey(FKeyPosition(holdStartTime + numFramesPastFirst * frameInterval, holdValue), DefaultKeyAttributes);
			}
		}
	}
}
