// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/ObjectMacros.h"

#include "TatoolsPoseLibrary.generated.h"

/** The values of one control, relative to its rest place on the rig. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsControlPose
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Pose")
	FName Control;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Pose")
	FTransform Transform = FTransform::Identity;
};

/** A pose of a Control Rig. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsPose
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Pose")
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Pose")
	TArray<FTatoolsControlPose> Controls;

	/** Picture of the pose as base64 PNG. */
	UPROPERTY(BlueprintReadWrite, Category = "Tatools|Pose")
	FString ThumbnailPng;
};

/**
 * Poses and keys for the current Control Rig at the Sequencer playhead.
 * Every function reports what it did, or why it could not, in OutMessage.
 */
UCLASS()
class THREEPEATANIMTOOLS_API UTatoolsPoseLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Reads the pose the rig shows now. With controls selected, only those are read. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static bool CopyPose(FTatoolsPose& OutPose, FString& OutMessage);

	/** Keys a pose at the playhead. bMirror swaps left and right. With controls selected, only those change. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static bool PastePose(const FTatoolsPose& Pose, bool bMirror, FString& OutMessage);

	/** Keys the rig as it is now at the playhead: the selected controls, or all of them. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static bool KeyControls(bool bSelectedOnly, FString& OutMessage);

	/**
	 * Switches the arms and legs with a selected control between IK and FK at the playhead. The controls that
	 * take over are first moved to where the limb is, so the pose does not change.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static bool SwitchIKFK(FString& OutMessage);

	/** Saved poses, from <Project>/Config/Tatools/Poses. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static TArray<FTatoolsPose> LoadPoses();

	/** Saves a pose to the project. An empty name or one in use gets a number. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static bool SavePose(FTatoolsPose Pose, FString& OutMessage);

	UFUNCTION(BlueprintCallable, Category = "Tatools|Pose")
	static bool DeletePose(const FString& Name, FString& OutMessage);
};
