// Copyright Threepeat LLC, 2024. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "Containers/Map.h"
#include "CurveEditorTypes.h"
#include "Filters/CurveEditorFilterBase.h"

#include "ICurveEditorToolExtension.h"
#include "Misc/FrameNumber.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"

#include "CurveEditorMakeHoldFilter.generated.h"


class FCurveEditor;
class UObject;
struct FCurveModelID;
struct FKeyHandleSet;

/**
 * 
 */
UCLASS(DisplayName="Threepeat - Make Hold")
class THREEPEATANIMTOOLS_API UCurveEditorMakeHoldFilter : public UCurveEditorFilterBase
{
	GENERATED_BODY()

public:

	UCurveEditorMakeHoldFilter() = default;

	/** If true, use the last key as the held value (defaults to using the first key's value). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bHoldOnLast = false;

	/**
	 * Experimental. If true, the hold starts with the velocity the curve had going into it and
	 * springs past the held value before settling, instead of stopping dead. Bakes one key per frame.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bOvershoot = false;

	/** Spring stiffness for the overshoot. Higher values settle faster and bounce more often. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "bOvershoot", ClampMin = "0.0"))
	float OvershootSpringConstant = 100.0f;

	/** Spring damping for the overshoot. Higher values give less bounce. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "bOvershoot", ClampMin = "0.0"))
	float OvershootDamping = 5.0f;

	/** How far before the first selected key (in seconds) to sample the curve to work out the incoming velocity. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "bOvershoot", ClampMin = "0.001"))
	float OvershootPrerollHistorySeconds = 0.1f;

protected:

	virtual void ApplyFilter_Impl(TSharedRef<FCurveEditor> InCurveEditor, const TMap<FCurveModelID, FKeyHandleSet>& InKeysToOperateOn, TMap<FCurveModelID, FKeyHandleSet>& OutKeysToSelect) override;
	virtual bool CanApplyFilter_Impl(TSharedRef<FCurveEditor> InCurveEditor) override;
};
