// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include "TatoolsLoopLibrary.generated.h"

class UAnimSequence;
class UIKRetargeter;
class USkeletalMesh;

/** Which part of the loop may change to close the seam. */
UENUM(BlueprintType)
enum class ETatoolsLoopBlend : uint8
{
	/** The last frames bend into the first pose. The start stays as animated. */
	End,
	/** The first frames start from the last pose. The end stays as animated. */
	Start,
	/** Both sides meet halfway. Each changes half as much. */
	Both
};

/** What to do with the distance the character covers during one cycle. */
UENUM(BlueprintType)
enum class ETatoolsTravel : uint8
{
	/** Keep it: each cycle carries on from where the last one ended (root motion). */
	Keep,
	/** Take it out evenly, so the character stays on the spot. */
	InPlace
};

USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsLoopSettings
{
	GENERATED_BODY()

	/** Length of the inertialized blend. Short is snappier, long is smoother but changes more of the motion. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Loop", meta = (ClampMin = "0.0", Units = "s"))
	float BlendSeconds = 0.25f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Loop")
	ETatoolsLoopBlend Blend = ETatoolsLoopBlend::End;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Loop")
	ETatoolsTravel Travel = ETatoolsTravel::Keep;

	/** Anim Sequences only: find the frames that match best and trim the clip to them first. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Loop")
	bool bFindBestRange = false;

	/** Shortest loop that Find Best Range may pick. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Loop", meta = (EditCondition = "bFindBestRange", ClampMin = "0.1", Units = "s"))
	float MinLoopSeconds = 0.5f;

	/**
	 * Bones and controls that can carry the character through the scene, most important first. The first one that
	 * moves more than 10 units sets the distance per cycle. The travel setting applies to X and Y only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Loop")
	TArray<FName> TravelNames = {
		TEXT("root"), TEXT("pelvis"), TEXT("hips"),
		TEXT("root_ctrl"), TEXT("global_ctrl"), TEXT("body_ctrl"), TEXT("body_offset_ctrl"),
		TEXT("foot_l_ik_ctrl"), TEXT("foot_r_ik_ctrl"), TEXT("hand_l_ik_ctrl"), TEXT("hand_r_ik_ctrl"),
		TEXT("foot_l_ctrl"), TEXT("foot_r_ctrl"), TEXT("hand_l_ctrl"), TEXT("hand_r_ctrl"),
		TEXT("leg_l_pv_ik_ctrl"), TEXT("leg_r_pv_ik_ctrl"), TEXT("arm_l_pv_ik_ctrl"), TEXT("arm_r_pv_ik_ctrl"),
		TEXT("ik_foot_root"), TEXT("ik_hand_root") };
};

USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsInsertSettings
{
	GENERATED_BODY()

	/** Blend in from the keys already on the rig, and back out to them after the clip. 0 cuts straight in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Insert", meta = (ClampMin = "0.0", Units = "s"))
	float BlendSeconds = 0.25f;

	/**
	 * Start the clip where the character is, facing the same way. Off: play it where it was recorded.
	 * The clip's height is always kept.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Insert")
	bool bStartAtCharacter = true;

	/** Leave out keys that are not needed. Mocap has one key per frame, which is hard to edit by hand. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Insert")
	bool bReduceKeys = true;

	/** How far the reduced curves may stray from the clip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Insert", meta = (EditCondition = "bReduceKeys", ClampMin = "0.0001"))
	float KeyTolerance = 0.01f;

	/** Needed only when the clip is for a different skeleton than the character. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Insert")
	TSoftObjectPtr<UIKRetargeter> Retargeter;
};

USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsFootLockSettings
{
	GENERATED_BODY()

	/**
	 * Work out how planted feet move from the clip itself. Retargeted characters often travel further than their legs
	 * step, so that every planted foot slides. Turn it off to set the limits by hand.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Feet")
	bool bFindLimits = true;

	/**
	 * When the planted feet slide along with the travel, first make the character travel as far as its legs step, so
	 * that holding the feet does not stretch the legs. Keeps the start, the direction and the height.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Feet", meta = (EditCondition = "bFindLimits"))
	bool bMatchTravel = true;

	/** A planted foot moves slower than this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Feet", meta = (EditCondition = "!bFindLimits", ClampMin = "0.1", Units = "CentimetersPerSecond"))
	float MaxSpeed = 20.f;

	/** A planted foot is no higher than this above the lowest point it reaches in the range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Feet", meta = (EditCondition = "!bFindLimits", ClampMin = "0.0", Units = "cm"))
	float MaxHeight = 5.f;

	/** How long the foot takes to ease into and out of each hold. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Feet", meta = (ClampMin = "0.0", Units = "s"))
	float BlendSeconds = 0.15f;

	/** The IK controls that place the feet. For modular rigs, leave out the module. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Feet")
	TArray<FName> FootControls = { TEXT("foot_l_ik_ctrl"), TEXT("foot_r_ik_ctrl"), TEXT("foot_l_ctrl"), TEXT("foot_r_ctrl") };
};

/** What Clean Up Take does, in this order. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsCleanUpSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Clean up")
	bool bSmooth = true;

	/** Lower removes more shaking, and also softens fast moves such as hits and foot plants. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Clean up", meta = (EditCondition = "bSmooth", ClampMin = "0.5", Units = "Hz"))
	float SmoothCutoffHz = 8.f;

	/** Holds planted feet still, after matching the travel to the steps when that is on under Feet. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Clean up")
	bool bLockFeet = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Clean up", meta = (EditCondition = "bLockFeet"))
	FTatoolsFootLockSettings Feet;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Clean up")
	bool bReduceKeys = true;

	/** How far a curve may move when keys are taken out: centimeters, degrees, and a hundredth of it for scales and sliders. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Clean up", meta = (EditCondition = "bReduceKeys", ClampMin = "0.0"))
	float KeyTolerance = 0.1f;
};

/** How stepped blocking becomes smooth motion. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsBlockingSettings
{
	GENERATED_BODY()

	/** How quickly the character moves from pose to pose. Higher makes the moves shorter and the holds longer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Blocking", meta = (ClampMin = "0.1", UIMin = "0.25", UIMax = "4.0"))
	float MoveSpeed = 1.f;

	/**
	 * How far a held pose drifts towards the next one, so that the character does not freeze. 0.03 is 3% of the way.
	 * The feet, and the controls that carry them, never drift.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Blocking", meta = (ClampMin = "0.0", ClampMax = "0.5", UIMax = "0.2"))
	float HoldDrift = 0.03f;

	/** Leave controls without stepped keys alone. Turn it off to treat every key in the range as a pose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Blocking")
	bool bOnlySteppedKeys = true;

	/** The IK controls that place the feet. For modular rigs, leave out the module. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Blocking")
	TArray<FName> FootControls = { TEXT("foot_l_ik_ctrl"), TEXT("foot_r_ik_ctrl"), TEXT("foot_l_ctrl"), TEXT("foot_r_ctrl") };
};

/** Which way a move bends away from a straight line. */
UENUM(BlueprintType)
enum class ETatoolsArcDirection : uint8
{
	/** Hands swing around the shoulder. Parts that do not hang on a joint two bones up stay as they are. */
	AroundShoulder,
	/** Everything that travels rises on the way. */
	Up,
	/** Everything that travels dips on the way. */
	Down
};

/** Anticipation, arcs and overlap for motion that already has smooth keys. 0 leaves one out. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsPolishSettings
{
	GENERATED_BODY()

	/** How far a part goes the other way before it moves, as a share of the move. Needs a hold before the move. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMax = "0.5"))
	float Anticipation = 0.15f;

	/** How long the wind-up takes, taken from the end of the hold. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish", meta = (ClampMin = "0.05", UIMax = "1.0", Units = "s"))
	float AnticipationTime = 0.25f;

	/** How much moves bend. At 1 a hand keeps its distance to the shoulder, or a move rises or dips a quarter of its length. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Arcs = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish")
	ETatoolsArcDirection ArcDirection = ETatoolsArcDirection::AroundShoulder;

	/** How late the parts furthest from the hips arrive. Those in between arrive in turn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish", meta = (ClampMin = "0.0", ClampMax = "0.5", UIMax = "0.3", Units = "s"))
	float Overlap = 0.1f;

	/** How far the late parts swing past their pose before they settle. 0 does not swing past. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FollowThrough = 0.5f;

	/** The IK controls that place the feet. The legs stay as they are. For modular rigs, leave out the module. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Polish")
	TArray<FName> FootControls = { TEXT("foot_l_ik_ctrl"), TEXT("foot_r_ik_ctrl"), TEXT("foot_l_ctrl"), TEXT("foot_r_ctrl") };
};

/** What to do to every clip of a batch. Retargeting comes first, then smoothing, then the loop. */
USTRUCT(BlueprintType)
struct THREEPEATANIMTOOLS_API FTatoolsBatchSettings
{
	GENERATED_BODY()

	/** Retargets clips made for another skeleton to the current character. Leave empty to skip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Batch")
	TSoftObjectPtr<UIKRetargeter> Retargeter;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Batch")
	bool bSmooth = true;

	/** Lower removes more shaking, and also softens fast moves such as hits and foot plants. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Batch", meta = (EditCondition = "bSmooth", ClampMin = "0.5", Units = "Hz"))
	float SmoothCutoffHz = 8.f;

	/** Python drops the b of bLoop, which would give this the same name as the settings below. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Batch", meta = (ScriptName = "MakeLoop"))
	bool bLoop = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tatools|Batch", meta = (EditCondition = "bLoop"))
	FTatoolsLoopSettings Loop;
};

/** Seamless loops and mocap clean-up. Every function reports what it did, or why it could not, in OutMessage. */
UCLASS()
class THREEPEATANIMTOOLS_API UTatoolsLoopLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Makes a looping copy of an Anim Sequence next to the original. The original is not changed. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Loop")
	static UAnimSequence* MakeLoopingAnimSequence(UAnimSequence* Source, const FTatoolsLoopSettings& Settings, FString& OutMessage);

	/**
	 * Makes the keys of the current Control Rig loop over the Sequencer selection range, or the playback range
	 * when there is no selection range. With controls selected, only those change.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Loop")
	static bool MakeSequencerLoop(const FTatoolsLoopSettings& Settings, FString& OutMessage);

	/** Bakes an Anim Sequence, such as a markerless mocap take, onto the current Control Rig at the playhead. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Insert")
	static bool InsertAnimation(UAnimSequence* Clip, const FTatoolsInsertSettings& Settings, FString& OutMessage);

	/**
	 * Finds when the feet are planted and holds them still, over the Sequencer selection range or the playback
	 * range. Works on the IK foot controls. Run it before taking the travel out of a loop.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Clean up")
	static bool LockFeet(const FTatoolsFootLockSettings& Settings, FString& OutMessage);

	/** Takes fast shaking out of the rig's keys over the same range. With controls selected, only those change. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Clean up")
	static bool SmoothSequencerKeys(float CutoffHz, FString& OutMessage);

	/**
	 * Takes out keys that are not needed to keep each curve within Tolerance of where it is now, over the Sequencer
	 * selection range or the playback range. With controls selected, only those change. Tolerance is centimeters for
	 * locations and degrees for rotations. Scales and number controls use a hundredth of it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Clean up")
	static bool ReduceSequencerKeys(float Tolerance, FString& OutMessage);

	/**
	 * Smooths the keys, matches the travel to the steps, holds planted feet still and takes out spare keys, over the
	 * same range and as one undo step. Changes the whole rig, whatever is selected. Steps that do not apply are skipped,
	 * and OutMessage says why. When a step goes wrong, every key stays as it was.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Clean up")
	static bool CleanUpTake(const FTatoolsCleanUpSettings& Settings, FString& OutMessage);

	/**
	 * Turns stepped blocking into smooth motion over the Sequencer selection range or the playback range. Every pose stays
	 * as it is on its frame. Where there is time to hold a pose, a key is added where the move out of it starts. Feet that
	 * are in one place in two poses stay there in between. With controls selected, only those change.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Blocking")
	static bool BlockingToSpline(const FTatoolsBlockingSettings& Settings, FString& OutMessage);

	/**
	 * Adds anticipation, arcs and overlap to smooth keys over the Sequencer selection range or the playback range, as one
	 * undo step. The legs stay as they are. With controls selected, only those change. The wizard under Tools > Tatools
	 * does the same with a live preview.
	 */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Polish")
	static bool AddPolish(const FTatoolsPolishSettings& Settings, FString& OutMessage);

	/** Makes a copy of an Anim Sequence without the shaking. The original is not changed. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Clean up")
	static UAnimSequence* MakeSmoothAnimSequence(UAnimSequence* Source, float CutoffHz, FString& OutMessage);

	/** Retargets, smooths and loops many clips at once. Makes new assets and leaves the originals alone. */
	UFUNCTION(BlueprintCallable, Category = "Tatools|Clean up")
	static TArray<UAnimSequence*> ProcessClips(const TArray<UAnimSequence*>& Clips, USkeletalMesh* TargetMesh, const FTatoolsBatchSettings& Settings, FString& OutMessage);
};
