// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "UObject/SoftObjectPath.h"

#include "TatoolsPickerPreset.generated.h"

/** What a picker button does. */
UENUM(BlueprintType)
enum class ETatoolsButtonKind : uint8
{
	/** Selects its controls. */
	Select,
	/** Turns its controls on and off, for example an IK/FK switch. */
	Toggle,
	/** Drag to set the value of its controls, for example a finger curl. */
	Slider
};

/** One shape on the picker. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsPickerButton
{
	GENERATED_BODY()

	/** Text on the button. May be empty. The tooltip always lists the controls. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FString Label;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	ETatoolsButtonKind Kind = ETatoolsButtonKind::Select;

	/** Value at the left end of a slider. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools", meta = (EditCondition = "Kind == ETatoolsButtonKind::Slider", EditConditionHides))
	float Min = 0.f;

	/** Value at the right end of a slider. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools", meta = (EditCondition = "Kind == ETatoolsButtonKind::Slider", EditConditionHides))
	float Max = 1.f;

	/** Page the button is on, for example Face. Leave empty for the main page. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FString Page;

	/** Controls this button selects or changes. Names the current rig does not have are ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	TArray<FName> Controls;

	/** Center of the button, in canvas units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FVector2D Position = FVector2D(100.0, 100.0);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FVector2D Size = FVector2D(26.0, 26.0);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FLinearColor Color = FLinearColor(0.8f, 0.3f, 0.02f, 0.85f);
};

/** A named group of controls. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsSelectionSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	TArray<FName> Controls;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FLinearColor Color = FLinearColor(0.1f, 0.2f, 0.35f, 1.0f);
};

/**
 * Everything the Tatools preset picker needs for one kind of character.
 * Also a Data Table row: make a Data Table with this row type to keep presets in assets or edit them as CSV.
 */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsPickerPreset : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	FString Name;

	/** Control Rig classes this preset is for. The strongest signal for automatic selection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Auto select")
	TArray<FSoftClassPath> ControlRigs;

	/** Skeletons this preset is for. Used when no preset names the Control Rig itself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Auto select", meta = (AllowedClasses = "/Script/Engine.Skeleton"))
	TArray<FSoftObjectPath> Skeletons;

	/** Lets this preset match any rig that has nearly all of its controls. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Auto select")
	bool bMatchByControls = true;

	/** Size of the drawing area that button positions refer to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout")
	FVector2D CanvasSize = FVector2D(1000.0, 1200.0);

	/** Name of the main page in the Show Controls list, for example Fingers. Leave empty for Main. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout")
	FString MainPageName;

	/** Other pages replace only the part of the main page below this height, so the body stays in view. 0 replaces all of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout", meta = (ClampMin = "0"))
	float PagesBelow = 0.f;

	/** Where the background picture goes on the canvas. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout")
	FVector2D BackgroundPosition = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout")
	FVector2D BackgroundSize = FVector2D(1000.0, 900.0);

	/** Background as a texture asset. Ignored when BackgroundPng is set. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout", meta = (AllowedClasses = "/Script/Engine.Texture2D"))
	FSoftObjectPath BackgroundTexture;

	/** Background picture as base64 PNG, so a preset is one self-contained file or table row. */
	UPROPERTY(BlueprintReadWrite, Category = "Tatools|Layout")
	FString BackgroundPng;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Layout")
	TArray<FTatoolsPickerButton> Buttons;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools")
	TArray<FTatoolsSelectionSet> SelectionSets;

	/** Every control named by a button. */
	TSet<FName> GetButtonControls() const;

	/** The names of the extra pages, in the order their first buttons appear. The main page is not in it. */
	TArray<FString> GetPages() const;
};

/** What is written to a .tatools.json file. */
USTRUCT()
struct FTatoolsPresetFile
{
	GENERATED_BODY()

	static constexpr int32 CurrentVersion = 1;

	UPROPERTY()
	int32 TatoolsPresetVersion = 0;

	UPROPERTY()
	FTatoolsPickerPreset Preset;
};
