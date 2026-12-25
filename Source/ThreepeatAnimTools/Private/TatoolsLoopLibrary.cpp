// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsLoopLibrary.h"
#include "Core/TatoolsBlockingMath.h"
#include "Core/TatoolsFootMath.h"
#include "Core/TatoolsLoopMath.h"
#include "Core/TatoolsMotionMath.h"
#include "TatoolsChannels.h"
#include "TatoolsSequencerUtils.h"
#include "ThreepeatAnimTools.h"

#include "Algo/BinarySearch.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetData.h"
#include "AssetToolsModule.h"
#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "IPythonScriptPlugin.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "ReferenceSkeleton.h"
#include "Retargeter/IKRetargeter.h"
#include "Rigs/RigHierarchy.h"
#include "ScopedTransaction.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "TatoolsLoop"

namespace TatoolsLoop
{
	using namespace TatoolsCore;

	static double GetEndShare(ETatoolsLoopBlend Blend)
	{
		return Blend == ETatoolsLoopBlend::End ? 1.0 : Blend == ETatoolsLoopBlend::Start ? 0.0 : 0.5;
	}

	// ---------------------------------------------------------------- Anim Sequences

	/** Bones that describe the pose well enough to compare frames. */
	static bool IsPoseBone(const FString& Name)
	{
		static const TCHAR* const Parts[] = { TEXT("spine"), TEXT("head"), TEXT("upperarm_"), TEXT("lowerarm_"), TEXT("hand_"), TEXT("thigh_"), TEXT("calf_"), TEXT("foot_"), TEXT("ball_") };
		if (Name.StartsWith(TEXT("ik_")) || Name.Contains(TEXT("twist")) || Name.Contains(TEXT("correct")))
		{
			return false;
		}
		for (const TCHAR* Part : Parts)
		{
			if (Name.StartsWith(Part))
			{
				return true;
			}
		}
		return false;
	}

	/** Bone positions per frame, relative to the hips on the ground plane, for FindBestLoop. */
	static std::vector<std::vector<double>> GetPoseFeatures(const UAnimSequence* Anim, const TMap<FName, TArray<FTransform>>& Tracks, int32 NumKeys)
	{
		std::vector<std::vector<double>> Features;
		const USkeleton* Skeleton = Anim->GetSkeleton();
		if (!Skeleton)
		{
			return Features;
		}
		const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
		const int32 NumBones = Ref.GetRawBoneNum();

		TArray<const TArray<FTransform>*> BoneTracks;
		TArray<int32> PoseBones;
		int32 Hips = INDEX_NONE;
		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const FName Name = Ref.GetBoneName(Bone);
			const TArray<FTransform>* Track = Tracks.Find(Name);
			BoneTracks.Add(Track && Track->Num() == NumKeys ? Track : nullptr);
			if (Hips == INDEX_NONE && (Name == TEXT("pelvis") || Name == TEXT("hips")))
			{
				Hips = Bone;
			}
			if (IsPoseBone(Name.ToString().ToLower()))
			{
				PoseBones.Add(Bone);
			}
		}
		if (PoseBones.Num() < 6)
		{
			// Unknown naming: spread about 40 bones over the skeleton.
			PoseBones.Reset();
			for (int32 Bone = 0; Bone < NumBones; Bone += FMath::Max(1, NumBones / 40))
			{
				PoseBones.Add(Bone);
			}
		}
		if (Hips == INDEX_NONE)
		{
			Hips = 0;
		}

		TArray<FTransform> Pose;
		Pose.SetNum(NumBones);
		Features.reserve(NumKeys);
		for (int32 Key = 0; Key < NumKeys; ++Key)
		{
			for (int32 Bone = 0; Bone < NumBones; ++Bone)
			{
				const FTransform Local = BoneTracks[Bone] ? (*BoneTracks[Bone])[Key] : Ref.GetRawRefBonePose()[Bone];
				const int32 Parent = Ref.GetRawParentIndex(Bone);
				Pose[Bone] = Parent == INDEX_NONE ? Local : Local * Pose[Parent]; // Parents come first.
			}
			const FVector Origin = Pose[Hips].GetLocation();
			std::vector<double> Frame;
			Frame.reserve(PoseBones.Num() * 3 + 1);
			Frame.push_back(Origin.Z);
			for (const int32 Bone : PoseBones)
			{
				const FVector P = Pose[Bone].GetLocation();
				Frame.push_back(P.X - Origin.X);
				Frame.push_back(P.Y - Origin.Y);
				Frame.push_back(P.Z);
			}
			Features.push_back(MoveTemp(Frame));
		}
		return Features;
	}

	/** Writes one scalar per key into a component of the transforms. */
	static std::vector<double> GetAxis(const TArray<FVector>& Values, int32 Axis)
	{
		std::vector<double> Result(Values.Num());
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			Result[Index] = Values[Index][Axis];
		}
		return Result;
	}

	/** Every bone track of a clip. */
	static TMap<FName, TArray<FTransform>> GetTracks(const IAnimationDataModel* Model)
	{
		TMap<FName, TArray<FTransform>> Tracks;
		TArray<FName> Names;
		Model->GetBoneTrackNames(Names);
		for (const FName& Name : Names)
		{
			Model->GetBoneTrackTransforms(Name, Tracks.Add(Name));
		}
		return Tracks;
	}

	static void SplitKeys(const TArray<FTransform>& Keys, TArray<FVector>& OutPositions, std::vector<FQuat4>& OutRotations, TArray<FVector>& OutScales)
	{
		for (const FTransform& Key : Keys)
		{
			const FQuat Rotation = Key.GetRotation();
			OutPositions.Add(Key.GetLocation());
			OutScales.Add(Key.GetScale3D());
			OutRotations.push_back({ Rotation.X, Rotation.Y, Rotation.Z, Rotation.W });
		}
	}

	static TArray<FQuat> ToQuats(const std::vector<FQuat4>& Rotations)
	{
		TArray<FQuat> Result;
		for (const FQuat4& Rotation : Rotations)
		{
			Result.Add(FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W).GetNormalized());
		}
		return Result;
	}

	/** Travel shorter than this is drift, and gets closed like everything else. */
	static constexpr double MinTravel = 10.0;

	/** The bone that carries the character: the first of the travel bones that really goes somewhere. */
	static FName FindTravelBone(const IAnimationDataModel* Model, const TArray<FName>& TravelNames)
	{
		for (const FName& Name : TravelNames)
		{
			TArray<FTransform> Keys;
			if (Model->IsValidBoneTrackName(Name))
			{
				Model->GetBoneTrackTransforms(Name, Keys);
			}
			if (Keys.Num() > 1 && FVector::Dist2D(Keys[0].GetLocation(), Keys.Last().GetLocation()) > MinTravel)
			{
				return Name;
			}
		}
		return NAME_None;
	}

	static void LoopVectors(TArray<FVector>& Values, const FLoopOptions& Options, bool bTravelBone, ETatoolsTravel Travel)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			std::vector<double> Series = GetAxis(Values, Axis);
			FLoopOptions AxisOptions = Options;
			if (bTravelBone && Axis < 2)
			{
				AxisOptions.bKeepTravel = Travel == ETatoolsTravel::Keep;
				if (Travel == ETatoolsTravel::InPlace)
				{
					RemoveTravel(Series);
				}
			}
			MakeLoop(Series, AxisOptions);
			for (int32 Index = 0; Index < Values.Num(); ++Index)
			{
				Values[Index][Axis] = Series[Index];
			}
		}
	}

	// ---------------------------------------------------------------- Sequencer channels

	/**
	 * Value of every animated channel at a moment and where it is heading, so a later change can be blended to match.
	 * Stored by control name, because baking an animation can replace the channels themselves.
	 */
	struct FSnapshot
	{
		/** Per control: three location, three rotation, then the other channels. X is the value, Y the one a frame on. */
		TMap<FName, TArray<TOptional<FVector2D>>> Values;

		/**
		 * PreviousTime is on the side that stays. The other side can be empty, and a character that walks up to the seam
		 * would seem to stand still there.
		 */
		static FSnapshot Take(const TMap<FName, FControlChannels>& Controls, FFrameNumber Time, FFrameNumber PreviousTime)
		{
			FSnapshot Result;
			for (const TPair<FName, FControlChannels>& Pair : Controls)
			{
				TArray<TOptional<FVector2D>>& Out = Result.Values.Add(Pair.Key);
				auto Add = [&](const FMovieSceneFloatChannel* Channel)
				{
					const double Value = IsAnimated(Channel) ? Sample(Channel, Time) : 0.0;
					Out.Add(IsAnimated(Channel) ? TOptional<FVector2D>(FVector2D(Value, 2.0 * Value - Sample(Channel, PreviousTime))) : TOptional<FVector2D>());
				};
				for (const FMovieSceneFloatChannel* Channel : Pair.Value.Location)
				{
					Add(Channel);
				}
				for (const FMovieSceneFloatChannel* Channel : Pair.Value.Rotation)
				{
					Add(Channel);
				}
				if (IsAnimated(Pair.Value.Rotation[0]) && IsAnimated(Pair.Value.Rotation[1]) && IsAnimated(Pair.Value.Rotation[2]))
				{
					// The same turn can be written in several ways, and the frame before may use another one.
					const FVec3 Value = Sample3(Pair.Value.Rotation, Time);
					const FVec3 Previous = NearestEuler(Sample3(Pair.Value.Rotation, PreviousTime), Value);
					Out[3]->Y = 2.0 * Value.X - Previous.X;
					Out[4]->Y = 2.0 * Value.Y - Previous.Y;
					Out[5]->Y = 2.0 * Value.Z - Previous.Z;
				}
				for (const FMovieSceneFloatChannel* Channel : Pair.Value.Other)
				{
					Add(Channel);
				}
			}
			return Result;
		}
	};

	/**
	 * Blends new keys into the pose stored in Wanted, which was taken at Seam and at Seam + Direction * Step.
	 * Direction 1 changes the frames after the seam, -1 the frames before it.
	 */
	static void BlendSeam(TMap<FName, FControlChannels>& Controls, const FSnapshot& Wanted, FFrameNumber Seam, int32 Direction, FFrameNumber Step, int32 BlendFrames)
	{
		const FFrameNumber Next = Seam + Frames(Step, Direction);
		const FFrameNumber Far = Seam + Frames(Step, Direction * BlendFrames);
		auto Apply = [&](FMovieSceneFloatChannel* Channel, const FSeam& SeamInfo)
		{
			if (FMath::IsNearlyZero(SeamInfo.Offset, 1e-4) && FMath::IsNearlyZero(SeamInfo.Velocity, 1e-4))
			{
				return;
			}
			AddOffset(Channel, FMath::Min(Seam, Far), FMath::Max(Seam, Far), Step, [&](FFrameNumber Time)
			{
				return InertialOffset(SeamInfo.Offset, SeamInfo.Velocity, BlendFrames, FMath::Abs(double(Time.Value - Seam.Value)) / Step.Value);
			});
		};
		auto ApplyPlain = [&](FMovieSceneFloatChannel* Channel, const TOptional<FVector2D>& Target)
		{
			if (Channel && Target.IsSet())
			{
				Apply(Channel, MakeSeam(Target->X, Target->Y, Sample(Channel, Seam), Sample(Channel, Next)));
			}
		};

		for (TPair<FName, FControlChannels>& Pair : Controls)
		{
			FControlChannels& Control = Pair.Value;
			const TArray<TOptional<FVector2D>>* Targets = Wanted.Values.Find(Pair.Key);
			if (!Targets || Targets->Num() != 6 + Control.Other.Num())
			{
				continue;
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				ApplyPlain(Control.Location[Axis], (*Targets)[Axis]);
			}
			for (int32 Index = 0; Index < Control.Other.Num(); ++Index)
			{
				ApplyPlain(Control.Other[Index], (*Targets)[6 + Index]);
			}
			const TOptional<FVector2D>& X = (*Targets)[3];
			const TOptional<FVector2D>& Y = (*Targets)[4];
			const TOptional<FVector2D>& Z = (*Targets)[5];
			if (X.IsSet() && Y.IsSet() && Z.IsSet() && Control.Rotation[0] && Control.Rotation[1] && Control.Rotation[2])
			{
				FVec3 Target0 = { X->X, Y->X, Z->X };
				FVec3 Target1 = { X->Y, Y->Y, Z->Y };
				const FVec3 Actual0 = Sample3(Control.Rotation, Seam);
				const FVec3 Actual1 = NearestEuler(Sample3(Control.Rotation, Next), Actual0);
				Target0 = NearestEuler(Target0, Actual0);
				Target1 = NearestEuler(Target1, Target0);
				const FSeam Seams[3] = {
					MakeSeam(Target0.X, Target1.X, Actual0.X, Actual1.X),
					MakeSeam(Target0.Y, Target1.Y, Actual0.Y, Actual1.Y),
					MakeSeam(Target0.Z, Target1.Z, Actual0.Z, Actual1.Z) };
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Apply(Control.Rotation[Axis], Seams[Axis]);
				}
			}
		}
	}

	/** Closes the loop of a set of channels between two frames. */
	static void LoopChannel(FMovieSceneFloatChannel* Channel, const FSeam& StartSeam, const FSeam& EndSeam, FFrameNumber First, FFrameNumber Last, FFrameNumber Step, double Blend, double EndShare)
	{
		const double NumFrames = double(Last.Value - First.Value) / Step.Value;
		const FFrameNumber BlendTicks(FMath::RoundToInt32(Blend) * Step.Value);
		auto Offset = [&](FFrameNumber Time)
		{
			return LoopOffset(StartSeam, EndSeam, double(Time.Value - First.Value) / Step.Value, NumFrames, Blend, EndShare);
		};
		auto IsZero = [](const FSeam& Seam) { return FMath::IsNearlyZero(Seam.Offset, 1e-4) && FMath::IsNearlyZero(Seam.Velocity, 1e-4); };
		if (EndShare < 1.0 && !IsZero(StartSeam))
		{
			AddOffset(Channel, First, First + BlendTicks, Step, Offset);
		}
		if (EndShare > 0.0 && !IsZero(EndSeam))
		{
			AddOffset(Channel, Last - BlendTicks, Last, Step, Offset);
		}
	}

	/** Runs the best-range search when it is asked for. OutRange stays invalid when it is not. */
	static bool FindRange(UAnimSequence* Source, const FTatoolsLoopSettings& Settings, FLoopRange& OutRange, FString& OutMessage)
	{
		const IAnimationDataModel* Model = Source->GetDataModel();
		const int32 NumKeys = Model->GetNumberOfKeys();
		if (NumKeys < 4)
		{
			OutMessage = LOCTEXT("MsgTheClipIsTooShortTo", "The clip is too short to loop.").ToString();
			return false;
		}
		if (!Settings.bFindBestRange)
		{
			return true;
		}
		// The search compares every pair of frames. Past this many it would look like a hang.
		if (NumKeys > 6000)
		{
			OutMessage = LOCTEXT("MsgTheClipHasMoreThanFrames", "The clip has more than 6000 frames. Trim it to the part you want, then find the loop in that.").ToString();
			return false;
		}
		OutRange = FindBestLoop(GetPoseFeatures(Source, GetTracks(Model), NumKeys), FMath::RoundToInt32(Settings.MinLoopSeconds * Model->GetFrameRate().AsDecimal()), NumKeys - 1);
		if (!OutRange.IsValid())
		{
			OutMessage = LOCTEXT("MsgNoLoopFoundTryAShorter", "No loop found. Try a shorter minimum length, or turn off Find Best Range.").ToString();
			return false;
		}
		return true;
	}

	/** Makes a clip loop, trimmed to Range when that is valid. Changes the clip itself. */
	static void LoopInPlace(UAnimSequence* Result, const FTatoolsLoopSettings& Settings, const FLoopRange& Range)
	{
		IAnimationDataController& Controller = Result->GetController();
		const IAnimationDataModel* Model = Result->GetDataModel();
		const double FramesPerSecond = Model->GetFrameRate().AsDecimal();
		Controller.OpenBracket(LOCTEXT("MakeLoop", "Make Loop"), false);

		if (Range.IsValid())
		{
			// Trim through the controller so curves, notifies and sync markers move along with the bones.
			const int32 NumFrames = Model->GetNumberOfFrames();
			if (Range.Last < NumFrames)
			{
				Controller.ResizeNumberOfFrames(FFrameNumber(Range.Last), FFrameNumber(Range.Last), FFrameNumber(NumFrames), false);
			}
			if (Range.First > 0)
			{
				Controller.ResizeNumberOfFrames(FFrameNumber(Range.Last - Range.First), FFrameNumber(0), FFrameNumber(Range.First), false);
			}
			if (Model->GetNumberOfFrames() != Range.Last - Range.First)
			{
				UE_LOG(LogTatools, Warning, TEXT("Trimming %s gave %d frames, expected %d."), *Result->GetName(), Model->GetNumberOfFrames(), Range.Last - Range.First);
			}
		}

		FLoopOptions Options;
		Options.BlendFrames = Settings.BlendSeconds * FramesPerSecond;
		Options.EndShare = GetEndShare(Settings.Blend);

		const FName TravelBone = FindTravelBone(Model, Settings.TravelNames);
		TArray<FName> TrackNames;
		Model->GetBoneTrackNames(TrackNames);
		for (const FName& Name : TrackNames)
		{
			TArray<FTransform> Keys;
			Model->GetBoneTrackTransforms(Name, Keys);
			if (Keys.Num() < 3)
			{
				continue;
			}

			TArray<FVector> Positions, Scales;
			std::vector<FQuat4> Rotations;
			SplitKeys(Keys, Positions, Rotations, Scales);

			LoopVectors(Positions, Options, Name == TravelBone, Settings.Travel);
			LoopVectors(Scales, Options, false, Settings.Travel);
			MakeLoop(Rotations, Options);

			Controller.SetBoneTrackKeys(Name, Positions, ToQuats(Rotations), Scales, false);
		}

		Controller.CloseBracket(false);
		Result->bLoop = true;
		Result->MarkPackageDirty();
	}

	/** Takes fast shaking out of every bone of a clip. Changes the clip itself. */
	static void SmoothInPlace(UAnimSequence* Clip, double CutoffHz)
	{
		IAnimationDataController& Controller = Clip->GetController();
		const IAnimationDataModel* Model = Clip->GetDataModel();
		const double FramesPerSecond = Model->GetFrameRate().AsDecimal();
		Controller.OpenBracket(LOCTEXT("SmoothClip", "Smooth Clip"), false);
		for (const TPair<FName, TArray<FTransform>>& Track : GetTracks(Model))
		{
			if (Track.Value.Num() < 4)
			{
				continue;
			}
			TArray<FVector> Positions, Scales;
			std::vector<FQuat4> Rotations;
			SplitKeys(Track.Value, Positions, Rotations, Scales);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				std::vector<double> Series = GetAxis(Positions, Axis);
				SmoothSeries(Series, CutoffHz, FramesPerSecond);
				for (int32 Index = 0; Index < Positions.Num(); ++Index)
				{
					Positions[Index][Axis] = Series[Index];
				}
			}
			SmoothSeries(Rotations, CutoffHz, FramesPerSecond);
			Controller.SetBoneTrackKeys(Track.Key, Positions, ToQuats(Rotations), Scales, false);
		}
		Controller.CloseBracket(false);
		Clip->MarkPackageDirty();
	}

	/** Copies a clip next to the original. */
	static UAnimSequence* CopyClip(UAnimSequence* Source, const TCHAR* Suffix, FString& OutMessage)
	{
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		FString PackageName, AssetName;
		AssetTools.CreateUniqueAssetName(Source->GetOutermost()->GetName(), Suffix, PackageName, AssetName);
		UAnimSequence* Result = Cast<UAnimSequence>(AssetTools.DuplicateAsset(AssetName, FPackageName::GetLongPackagePath(PackageName), Source));
		if (!Result)
		{
			OutMessage = LOCTEXT("MsgCouldNotMakeACopyOf", "Could not make a copy of the clip.").ToString();
		}
		return Result;
	}
}

UAnimSequence* UTatoolsLoopLibrary::MakeLoopingAnimSequence(UAnimSequence* Source, const FTatoolsLoopSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	if (!Source || !Source->GetDataModel())
	{
		OutMessage = LOCTEXT("MsgPickAnAnimSequenceFirst", "Pick an Anim Sequence first.").ToString();
		return nullptr;
	}
	// Look for the range before making a copy, so a failed search leaves nothing behind.
	FLoopRange Range;
	if (!FindRange(Source, Settings, Range, OutMessage))
	{
		return nullptr;
	}
	UAnimSequence* Result = CopyClip(Source, TEXT("_Loop"), OutMessage);
	if (!Result)
	{
		return nullptr;
	}
	LoopInPlace(Result, Settings, Range);

	OutMessage = FText::Format(LOCTEXT("MsgMadeS", "Made {0} ({1} s)."), FText::FromString(Result->GetName()), FText::AsNumber(Result->GetPlayLength(), &FNumberFormattingOptions().SetMaximumFractionalDigits(2))).ToString();
	if (Range.IsValid())
	{
		OutMessage += FText::Format(LOCTEXT("MsgUsedFramesToOfTheOriginal", " Used frames {0} to {1} of the original."), FText::AsNumber(Range.First), FText::AsNumber(Range.Last)).ToString();
		if (Range.Mismatch > 3.0)
		{
			OutMessage += LOCTEXT("MsgTheBestMatchWasNotClose", " The best match was not close, so check the blend for sliding feet.").ToString();
		}
	}
	return Result;
}

UAnimSequence* UTatoolsLoopLibrary::MakeSmoothAnimSequence(UAnimSequence* Source, float CutoffHz, FString& OutMessage)
{
	using namespace TatoolsLoop;

	if (!Source || !Source->GetDataModel())
	{
		OutMessage = LOCTEXT("MsgPickAnAnimSequenceFirst", "Pick an Anim Sequence first.").ToString();
		return nullptr;
	}
	UAnimSequence* Result = CopyClip(Source, TEXT("_Smooth"), OutMessage);
	if (Result)
	{
		SmoothInPlace(Result, CutoffHz);
		OutMessage = FText::Format(LOCTEXT("MsgMadeWithoutTheShakingAboveHz", "Made {0} without the shaking above {1} Hz."), FText::FromString(Result->GetName()), FText::AsNumber(CutoffHz, &FNumberFormattingOptions().SetMaximumFractionalDigits(1))).ToString();
	}
	return Result;
}

bool UTatoolsLoopLibrary::MakeSequencerLoop(const FTatoolsLoopSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	const TSharedPtr<ISequencer> Sequencer = TatoolsPrivate::GetActiveSequencer();
	TatoolsPrivate::FRigInfo Rig;
	UMovieSceneSection* Section = nullptr;
	if (!Sequencer.IsValid() || !FindRig(Rig, Section, OutMessage))
	{
		OutMessage = OutMessage.IsEmpty() ? LOCTEXT("MsgOpenALevelSequenceFirst", "Open a Level Sequence first.").ToString() : OutMessage;
		return false;
	}

	const FFrameNumber Step = GetStep(*Sequencer);
	FFrameNumber First;
	int32 NumFrames = 0;
	if (!GetRange(*Sequencer, 4, First, NumFrames))
	{
		OutMessage = LOCTEXT("MsgTheRangeIsTooShortTo", "The range is too short to loop. Set a selection range in Sequencer (I and O keys).").ToString();
		return false;
	}
	const FFrameNumber Last = First + Frames(Step, NumFrames);

	const double EndShareSetting = GetEndShare(Settings.Blend);
	const double Blend = FMath::RoundToDouble(ClampBlend(Settings.BlendSeconds * Sequencer->GetFocusedDisplayRate().AsDecimal(), NumFrames, EndShareSetting));
	const TArray<FName> Selected = Rig.Rig->CurrentControlSelection();
	TMap<FName, FControlChannels> Controls = GetControlChannels(Section, TSet<FName>(Selected));

	// How far the character goes in one cycle. Body, feet and hands all have to use the same distance, or they
	// drift apart. Read from the whole rig, so looping only a foot still follows the body.
	double CycleTravel[2] = { 0.0, 0.0 };
	const TMap<FName, FControlChannels> AllControls = GetControlChannels(Section, TSet<FName>());
	for (const FName& Name : Settings.TravelNames)
	{
		const FControlChannels* Control = nullptr;
		for (const TPair<FName, FControlChannels>& Pair : AllControls)
		{
			Control = Pair.Key == Name || TatoolsPrivate::WithoutModule(Pair.Key) == Name ? &Pair.Value : Control;
		}
		if (Control)
		{
			const double X = Sample(Control->Location[0], Last) - Sample(Control->Location[0], First);
			const double Y = Sample(Control->Location[1], Last) - Sample(Control->Location[1], First);
			if (FMath::Sqrt(X * X + Y * Y) > MinTravel)
			{
				CycleTravel[0] = X;
				CycleTravel[1] = Y;
				break;
			}
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("SequencerLoop", "Make Seamless Loop"));
	Section->SetFlags(RF_Transactional);
	Section->Modify();

	int32 NumChanged = 0;
	auto LoopScalar = [&](FMovieSceneFloatChannel* Channel, double Travel)
	{
		if (!IsAnimated(Channel))
		{
			return;
		}
		if (Settings.Travel == ETatoolsTravel::InPlace && Travel != 0.0)
		{
			AddOffset(Channel, First, Last, Step, [&](FFrameNumber Time)
			{
				return -Travel * double((Time - First).Value) / double((Last - First).Value);
			});
			Travel = 0.0;
		}
		const double X0 = Sample(Channel, First), X1 = Sample(Channel, First + Step);
		const double XN = Sample(Channel, Last), XM = Sample(Channel, Last - Step);
		LoopChannel(Channel,
			MakeSeam(XN - Travel, XN - Travel + (XN - XM), X0, X1),
			MakeSeam(X0 + Travel, X0 + Travel - (X1 - X0), XN, XM),
			First, Last, Step, Blend, EndShareSetting);
		++NumChanged;
	};

	for (TPair<FName, FControlChannels>& Pair : Controls)
	{
		FControlChannels& Control = Pair.Value;
		// A control under a moving parent (feet under a moving root control) does not travel by itself.
		const double OwnX = Sample(Control.Location[0], Last) - Sample(Control.Location[0], First);
		const double OwnY = Sample(Control.Location[1], Last) - Sample(Control.Location[1], First);
		const double Along = OwnX * CycleTravel[0] + OwnY * CycleTravel[1];
		const bool bTravels = (Settings.TravelNames.Contains(Pair.Key) || Settings.TravelNames.Contains(TatoolsPrivate::WithoutModule(Pair.Key)))
			&& Along > 0.5 * (CycleTravel[0] * CycleTravel[0] + CycleTravel[1] * CycleTravel[1]);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			LoopScalar(Control.Location[Axis], bTravels && Axis < 2 ? CycleTravel[Axis] : 0.0);
		}
		for (FMovieSceneFloatChannel* Channel : Control.Other)
		{
			LoopScalar(Channel, 0.0);
		}

		if (!IsAnimated(Control.Rotation[0]) || !IsAnimated(Control.Rotation[1]) || !IsAnimated(Control.Rotation[2]))
		{
			for (FMovieSceneFloatChannel* Channel : Control.Rotation)
			{
				LoopScalar(Channel, 0.0);
			}
			continue;
		}

		const FVec3 X0 = Sample3(Control.Rotation, First), X1 = NearestEuler(Sample3(Control.Rotation, First + Step), X0);
		const FVec3 XN = Sample3(Control.Rotation, Last), XM = NearestEuler(Sample3(Control.Rotation, Last - Step), XN);
		bool bFlipped = false;
		const FVec3 StartAtEnd = NearestEuler(X0, XN, &bFlipped);
		const FVec3 StartStepAtEnd = NearestEuler(X1, StartAtEnd);
		const FVec3 EndAtStart = NearestEuler(XN, X0);
		const FVec3 EndStepAtStart = NearestEuler(XM, EndAtStart);
		// If the two ends use different Euler forms, half offsets on each side would not meet in one pose.
		const double EndShare = bFlipped && Settings.Blend == ETatoolsLoopBlend::Both ? 1.0 : EndShareSetting;

		const double A0[3] = { X0.X, X0.Y, X0.Z }, A1[3] = { X1.X, X1.Y, X1.Z };
		const double AN[3] = { XN.X, XN.Y, XN.Z }, AM[3] = { XM.X, XM.Y, XM.Z };
		const double S0[3] = { StartAtEnd.X, StartAtEnd.Y, StartAtEnd.Z }, S1[3] = { StartStepAtEnd.X, StartStepAtEnd.Y, StartStepAtEnd.Z };
		const double E0[3] = { EndAtStart.X, EndAtStart.Y, EndAtStart.Z }, E1[3] = { EndStepAtStart.X, EndStepAtStart.Y, EndStepAtStart.Z };
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			LoopChannel(Control.Rotation[Axis],
				MakeSeam(E0[Axis], E0[Axis] + (E0[Axis] - E1[Axis]), A0[Axis], A1[Axis]),
				MakeSeam(S0[Axis], S0[Axis] - (S1[Axis] - S0[Axis]), AN[Axis], AM[Axis]),
				First, Last, Step, Blend, EndShare);
			++NumChanged;
		}
	}

	if (NumChanged == 0)
	{
		OutMessage = Selected.Num() > 0 ? LOCTEXT("MsgTheSelectedControlsHaveNoKeys", "The selected controls have no keys.").ToString() : LOCTEXT("MsgTheRigHasNoKeysTo", "The rig has no keys to loop.").ToString();
		return false;
	}
	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	const FText Scope = Selected.Num() > 0 ? FText::Format(LOCTEXT("SelectedScope", "{0} selected controls"), FText::AsNumber(Selected.Num())) : LOCTEXT("WholeRigScope", "whole rig");
	OutMessage = FText::Format(LOCTEXT("SequencerLooped", "{0} now loops over {1} frames ({2})."), FText::FromString(Rig.GetLabel()), FText::AsNumber(NumFrames), Scope).ToString();
	return true;
}

namespace TatoolsLoop
{
	/** The character a clip was made on. */
	static USkeletalMesh* GetSourceMesh(const UAnimSequence* Clip, FString& OutMessage)
	{
		USkeletalMesh* Mesh = Clip->GetPreviewMesh();
		if (!Mesh && Clip->GetSkeleton())
		{
			Mesh = Clip->GetSkeleton()->GetPreviewMesh();
		}
		if (!Mesh)
		{
			OutMessage = FText::Format(LOCTEXT("MsgSetAPreviewMeshOnSo", "Set a preview mesh on {0} so Tatools knows which character it was made on."), FText::FromString(Clip->GetName())).ToString();
		}
		return Mesh;
	}

	/**
	 * Retargets through Python. The C++ batch function changed its parameters between 5.6 and 5.8, while the
	 * Python call has taken these same arguments in all of them.
	 */
	static UAnimSequence* Retarget(UAnimSequence* Clip, USkeletalMesh* SourceMesh, USkeletalMesh* TargetMesh, UObject* Retargeter, FString& OutMessage)
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (!Python || !Python->IsPythonAvailable())
		{
			OutMessage = LOCTEXT("MsgTurnOnThePythonEditorScript", "Turn on the Python Editor Script Plugin to retarget from here.").ToString();
			return nullptr;
		}
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
		Command.Command = FString::Printf(TEXT(
			"import unreal\n"
			"_tatools_result = unreal.IKRetargetBatchOperation.duplicate_and_retarget("
			"[unreal.EditorAssetLibrary.find_asset_data('%s')], unreal.load_asset('%s'), unreal.load_asset('%s'), unreal.load_asset('%s'), "
			"suffix='_%s', include_referenced_assets=False)\n"
			"print('TATOOLS_RETARGETED=' + (str(_tatools_result[0].package_name) if _tatools_result else ''))\n"),
			*Clip->GetPathName(), *SourceMesh->GetPathName(), *TargetMesh->GetPathName(), *Retargeter->GetPathName(), *TargetMesh->GetName());

		const bool bRan = Python->ExecPythonCommandEx(Command);
		for (const FPythonLogOutputEntry& Line : Command.LogOutput)
		{
			FString PackageName;
			if (Line.Output.Split(TEXT("TATOOLS_RETARGETED="), nullptr, &PackageName))
			{
				PackageName.TrimStartAndEndInline();
				if (UAnimSequence* Result = LoadObject<UAnimSequence>(nullptr, *PackageName))
				{
					return Result;
				}
			}
		}
		UE_LOG(LogTatools, Warning, TEXT("Retarget failed (%s): %s"), bRan ? TEXT("no result") : TEXT("script error"), *Command.CommandResult);
		OutMessage = LOCTEXT("MsgRetargetingFailedTheOutputLogHas", "Retargeting failed. The Output Log has the details.").ToString();
		return nullptr;
	}
}

namespace TatoolsLoop
{
	/** Removes keys in a range that the bake did not write, so old keys do not stay behind between the new ones. */
	static void RemoveOldKeys(FMovieSceneChannel* Channel, FFrameNumber First, FFrameNumber Last, FFrameNumber BakeStep)
	{
		TArray<FFrameNumber> Times;
		TArray<FKeyHandle> Handles, Old;
		Channel->GetKeys(TRange<FFrameNumber>(TRangeBound<FFrameNumber>::Inclusive(First), TRangeBound<FFrameNumber>::Inclusive(Last)), &Times, &Handles);
		for (int32 Index = 0; Index < Times.Num(); ++Index)
		{
			if ((Times[Index] - First).Value % BakeStep.Value != 0)
			{
				Old.Add(Handles[Index]);
			}
		}
		Channel->DeleteKeys(Old);
	}

	/** Switches need a key only where they change. */
	template <typename ChannelType>
	static void RemoveRepeats(ChannelType* Channel, FFrameNumber First, FFrameNumber Last)
	{
		auto Data = Channel->GetData();
		for (int32 Index = Data.GetTimes().Num() - 1; Index > 0; --Index)
		{
			const FFrameNumber Time = Data.GetTimes()[Index];
			if (Time > First && Time <= Last && Data.GetValues()[Index] == Data.GetValues()[Index - 1])
			{
				Data.RemoveKey(Index);
			}
		}
	}

	/**
	 * Bakes a clip onto a section so that it starts at Start. Unreal's function counts from the start of the playback
	 * range, ignores the time when the section has a fixed length, and reduces the keys of the whole section.
	 * Only controls that are not masked change, and only between Start and End.
	 */
	static bool BakeClip(UMovieSceneControlRigParameterSection* Section, UAnimSequence* Clip, USkeletalMeshComponent* Mesh, FFrameNumber Start, FFrameNumber End, FFrameNumber Step, double Tolerance)
	{
		const UMovieScene* MovieScene = Section->GetTypedOuter<UMovieScene>();
		if (!MovieScene || !Clip->GetDataModel())
		{
			return false;
		}
		const FFrameRate TickResolution = MovieScene->GetTickResolution();
		const FFrameNumber BakeStep = FMath::Max(TickResolution.AsFrameNumber(Clip->GetSamplingFrameRate().AsInterval()), FFrameNumber(1));
		const FFrameNumber BakeEnd = Start + Frames(BakeStep, Clip->GetDataModel()->GetNumberOfKeys() - 1);
		const FFrameNumber Last = FMath::Max(End, BakeEnd);

		// Where each switch stood at the end, for the keys that follow the clip.
		TMap<FName, bool> SwitchesAtEnd;
		for (const TPair<FName, FMovieSceneBoolChannel*>& Pair : GetBoolChannels(Section, TSet<FName>()))
		{
			bool bValue = false;
			Pair.Value->Evaluate(FFrameTime(End), bValue);
			SwitchesAtEnd.Add(Pair.Key, bValue);
		}

		const TRange<FFrameNumber> OldRange = Section->GetRange();
		Section->SetRange(TRange<FFrameNumber>::All());
		const bool bBaked = UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSectionWithRange(Section, Clip, Mesh,
			Start - MovieScene->GetPlaybackRange().GetLowerBoundValue(), false, FFrameNumber(0), FFrameNumber(0), EMovieSceneTimeUnit::TickResolution,
			false, 0.f, EMovieSceneKeyInterpolation::SmartAuto, true);
		Section->SetRange(TRange<FFrameNumber>::Hull(OldRange, TRange<FFrameNumber>::Inclusive(Start, End)));
		if (!bBaked)
		{
			return false;
		}

		for (TPair<FName, FControlChannels>& Pair : GetControlChannels(Section, TSet<FName>()))
		{
			if (!Section->GetControlNameMask(Pair.Key))
			{
				continue;
			}
			TArray<FMovieSceneFloatChannel*> Channels = Pair.Value.Other;
			Channels.Append(Pair.Value.Location, 3);
			Channels.Append(Pair.Value.Rotation, 3);
			for (FMovieSceneFloatChannel* Channel : Channels)
			{
				if (!IsAnimated(Channel))
				{
					continue;
				}
				RemoveOldKeys(Channel, Start, Last, BakeStep);
				if (Last > End)
				{
					// The clip's last key can fall just past the last whole frame. Settle End first, then drop it.
					const double AtEnd = Sample(Channel, End);
					TArray<FKeyHandle> Past;
					Channel->GetKeys(TRange<FFrameNumber>(TRangeBound<FFrameNumber>::Exclusive(End), TRangeBound<FFrameNumber>::Inclusive(Last)), nullptr, &Past);
					Channel->DeleteKeys(Past);
					SetKey(Channel, End, AtEnd);
				}
				RebuildKeys(Channel, Start, End, Step, Tolerance);
			}
		}
		for (const TPair<FName, FMovieSceneBoolChannel*>& Pair : GetBoolChannels(Section, TSet<FName>()))
		{
			if (!Section->GetControlNameMask(Pair.Key) || Pair.Value->GetNumKeys() == 0)
			{
				continue;
			}
			RemoveOldKeys(Pair.Value, Start, Last, BakeStep);
			SetKey(Pair.Value, End, SwitchesAtEnd[Pair.Key]);
			RemoveRepeats(Pair.Value, Start, Last);
		}
		return true;
	}

	static bool IsHips(const FName& Name)
	{
		return Name == TEXT("pelvis") || Name == TEXT("hips");
	}

	static FPlacement LineUp(const FTransform& From, const FTransform& To)
	{
		auto ToVec = [](const FVector& V) { return FVec3{ V.X, V.Y, V.Z }; };
		auto ToQuat = [](const FQuat& Q) { return FQuat4{ Q.X, Q.Y, Q.Z, Q.W }; };
		return TatoolsCore::LineUp(ToVec(From.GetLocation()), ToQuat(From.GetRotation()), ToVec(To.GetLocation()), ToQuat(To.GetRotation()));
	}

	/** Where a character is and which way it faces, in the character's own space. */
	struct FStance
	{
		FTransform Hips, Root;
		/** The root travels under the hips, so it gives the heading. Raw mocap often leaves it at the origin. */
		bool bRootFollows = false;

		void Compare(const FTransform& HipsRest, const FTransform& RootRest)
		{
			const FVector Drift = Root.InverseTransformPosition(Hips.GetLocation()) - RootRest.InverseTransformPosition(HipsRest.GetLocation());
			const FTransform HipsTurn(Hips.GetRotation() * HipsRest.GetRotation().Inverse());
			const FTransform RootTurn(Root.GetRotation() * RootRest.GetRotation().Inverse());
			bRootFollows = Drift.Size2D() < 50.0 && FMath::Abs(FMath::UnwindRadians(LineUp(RootTurn, HipsTurn).Yaw)) < UE_DOUBLE_PI / 3.0;
		}
	};

	static bool GetRigStance(UControlRig* Rig, FStance& Out)
	{
		const URigHierarchy* Hierarchy = Rig ? Rig->GetHierarchy() : nullptr;
		if (Hierarchy)
		{
			for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Bone))
			{
				if (IsHips(Key.Name))
				{
					FRigElementKey Root = Key;
					for (FRigElementKey Parent = Hierarchy->GetFirstParent(Root); Parent.Type == ERigElementType::Bone; Parent = Hierarchy->GetFirstParent(Root))
					{
						Root = Parent;
					}
					Out.Hips = Hierarchy->GetGlobalTransform(Key);
					Out.Root = Hierarchy->GetGlobalTransform(Root);
					Out.Compare(Hierarchy->GetGlobalTransform(Key, true), Hierarchy->GetGlobalTransform(Root, true));
					return true;
				}
			}
		}
		return false;
	}

	/**
	 * A temporary copy of the clip with the whole skeleton moved by its root bone. Sizes stay as they are. With more
	 * than one move, they are spread evenly over the clip.
	 */
	static UAnimSequence* MoveClip(UAnimSequence* Clip, TConstArrayView<FTransform> Moves)
	{
		const FReferenceSkeleton& Ref = Clip->GetSkeleton()->GetReferenceSkeleton();
		UAnimSequence* Result = DuplicateObject<UAnimSequence>(Clip, GetTransientPackage());
		const FName Root = Ref.GetBoneName(0);
		IAnimationDataController& Controller = Result->GetController();
		const IAnimationDataModel* Model = Result->GetDataModel();
		TArray<FTransform> Keys;
		if (Model->IsValidBoneTrackName(Root))
		{
			Model->GetBoneTrackTransforms(Root, Keys);
		}
		else
		{
			Controller.AddBoneCurve(Root, false);
		}
		if (Keys.Num() == 0)
		{
			Keys.Init(Ref.GetRawRefBonePose()[0], Model->GetNumberOfKeys());
		}
		TArray<FVector> Positions, Scales;
		TArray<FQuat> Rotations;
		for (int32 Index = 0; Index < Keys.Num(); ++Index)
		{
			const FTransform& Key = Keys[Index];
			const double At = double(Index) / FMath::Max(1, Keys.Num() - 1) * (Moves.Num() - 1);
			const int32 First = FMath::FloorToInt32(At);
			FTransform Move;
			Move.Blend(Moves[First], Moves[FMath::Min(First + 1, Moves.Num() - 1)], float(At - First));
			Positions.Add(Move.TransformPosition(Key.GetLocation()));
			Rotations.Add(Move.GetRotation() * Key.GetRotation());
			Scales.Add(Key.GetScale3D());
		}
		return Controller.SetBoneTrackKeys(Root, Positions, Rotations, Scales, false) ? Result : nullptr;
	}

	/**
	 * A temporary copy of the clip that starts where the character is, facing the same way. The whole skeleton is
	 * moved by its root bone, so the performance itself does not change. Null when the skeleton has no hips.
	 */
	static UAnimSequence* PlaceClip(UAnimSequence* Clip, const FStance& Wanted)
	{
		const USkeleton* Skeleton = Clip->GetSkeleton();
		const IAnimationDataModel* SourceModel = Clip->GetDataModel();
		if (!Skeleton || !SourceModel)
		{
			return nullptr;
		}
		const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
		int32 Hips = INDEX_NONE;
		for (int32 Bone = 0; Bone < Ref.GetRawBoneNum() && Hips == INDEX_NONE; ++Bone)
		{
			Hips = IsHips(Ref.GetBoneName(Bone)) ? Bone : INDEX_NONE;
		}
		if (Hips == INDEX_NONE)
		{
			return nullptr;
		}
		FStance Now;
		FTransform HipsRest = FTransform::Identity, RootRest = FTransform::Identity;
		for (int32 Bone = Hips; Bone != INDEX_NONE; Bone = Ref.GetRawParentIndex(Bone))
		{
			TArray<FTransform> Keys;
			if (SourceModel->IsValidBoneTrackName(Ref.GetBoneName(Bone)))
			{
				SourceModel->GetBoneTrackTransforms(Ref.GetBoneName(Bone), Keys);
			}
			RootRest = Ref.GetRawRefBonePose()[Bone];
			Now.Root = Keys.Num() > 0 ? Keys[0] : RootRest;
			Now.Hips = Now.Hips * Now.Root;
			HipsRest = HipsRest * RootRest;
		}
		Now.Compare(HipsRest, RootRest);
		// The hips twist with every step, so a walk lined up by its hips would set off at an angle.
		const bool bUseRoot = Now.bRootFollows && Wanted.bRootFollows;
		FTransform From = bUseRoot ? Now.Root : Now.Hips;
		FTransform To = bUseRoot ? Wanted.Root : Wanted.Hips;
		From.SetLocation(Now.Hips.GetLocation());
		To.SetLocation(Wanted.Hips.GetLocation());
		const FPlacement Placement = LineUp(From, To);
		return MoveClip(Clip, { FTransform(FQuat(FVector::UpVector, Placement.Yaw), FVector(Placement.X, Placement.Y, 0.0)) });
	}

	/** How far the character would have to travel to get from the pose in Wanted to the one at Seam, in centimeters. */
	static double GetGap(const TMap<FName, FControlChannels>& Controls, const FSnapshot& Wanted, FFrameNumber Seam)
	{
		double Gap = 0.0;
		for (const TPair<FName, FControlChannels>& Pair : Controls)
		{
			const TArray<TOptional<FVector2D>>* Targets = Wanted.Values.Find(Pair.Key);
			FVector Away = FVector::ZeroVector;
			for (int32 Axis = 0; Targets && Axis < 3; ++Axis)
			{
				if (Pair.Value.Location[Axis] && (*Targets)[Axis].IsSet())
				{
					Away[Axis] = Sample(Pair.Value.Location[Axis], Seam) - (*Targets)[Axis]->X;
				}
			}
			Gap = FMath::Max(Gap, Away.Size());
		}
		return Gap;
	}

	/** The old key closest to the clip, and the value of a channel that had no keys. Baking changes both. */
	struct FOldKey
	{
		TOptional<FFrameNumber> Time;
		FMovieSceneFloatValue Key;
		TOptional<float> Still;
	};

	/** Per control: three location, three rotation, then the other channels. Direction 1 looks before Seam, -1 after it. */
	static TMap<FName, TArray<FOldKey>> GetOldKeys(const TMap<FName, FControlChannels>& Controls, FFrameNumber Seam, int32 Direction)
	{
		TMap<FName, TArray<FOldKey>> Result;
		for (const TPair<FName, FControlChannels>& Pair : Controls)
		{
			TArray<FOldKey>& Out = Result.Add(Pair.Key);
			const auto Add = [&](const FMovieSceneFloatChannel* Channel)
			{
				FOldKey& Old = Out.AddDefaulted_GetRef();
				if (!Channel)
				{
					return;
				}
				const auto Data = Channel->GetData();
				const TArrayView<const FFrameNumber> Times = Data.GetTimes();
				const int32 Index = Direction > 0 ? Algo::LowerBound(Times, Seam) - 1 : Algo::UpperBound(Times, Seam);
				if (Times.IsValidIndex(Index))
				{
					Old.Time = Times[Index];
					Old.Key = Data.GetValues()[Index];
				}
				if (Times.IsEmpty() && Channel->GetDefault().IsSet())
				{
					Old.Still = Channel->GetDefault().GetValue();
				}
			};
			for (const FMovieSceneFloatChannel* Channel : Pair.Value.Location)
			{
				Add(Channel);
			}
			for (const FMovieSceneFloatChannel* Channel : Pair.Value.Rotation)
			{
				Add(Channel);
			}
			for (const FMovieSceneFloatChannel* Channel : Pair.Value.Other)
			{
				Add(Channel);
			}
		}
		return Result;
	}

	/**
	 * Keeps the old animation up to the frame before the clip (Direction 1) or from the frame after it (-1), and jumps
	 * straight to the clip. Old was taken at Seam, with the frame on the old side as its previous time.
	 */
	static void CutSeam(TMap<FName, FControlChannels>& Controls, const FSnapshot& Old, const TMap<FName, TArray<FOldKey>>& OldKeys, FFrameNumber Seam, int32 Direction, FFrameNumber Step)
	{
		const FFrameNumber Outside = Seam - Frames(Step, Direction);
		auto Cut = [&](FMovieSceneFloatChannel* Channel, TOptional<FVector2D> Target, const FOldKey& OldKey)
		{
			if (Channel && !Target.IsSet() && OldKey.Still.IsSet() && Channel->GetNumKeys() > 0)
			{
				// The clip gave it its first keys, and those would count for the whole sequence.
				Target = FVector2D(OldKey.Still.GetValue(), OldKey.Still.GetValue());
			}
			if (!Channel || !Target.IsSet())
			{
				return;
			}
			auto Data = Channel->GetData();
			if (const int32 Last = OldKey.Time.IsSet() ? Data.FindKey(OldKey.Time.GetValue()) : INDEX_NONE; Last != INDEX_NONE && OldKey.Key.InterpMode == RCIM_Cubic)
			{
				// An automatic tangent has turned toward the clip, which bends the old animation.
				Data.GetValues()[Last].TangentMode = OldKey.Key.TangentMode == RCTM_Break ? RCTM_Break : RCTM_User;
				Data.GetValues()[Last].Tangent = OldKey.Key.Tangent;
			}
			if (const int32 Last = Data.FindKey(Seam); Direction < 0 && Last != INDEX_NONE)
			{
				Data.GetValues()[Last].InterpMode = RCIM_Constant;
			}
			if (const int32 Existing = Data.FindKey(Outside); Existing != INDEX_NONE)
			{
				if (Direction > 0)
				{
					Data.GetValues()[Existing].InterpMode = RCIM_Constant;
				}
				return;
			}
			// With the slope the curve already had here, the new key doesn't change its shape.
			FMovieSceneFloatValue Key(float(2.0 * Target->X - Target->Y));
			Key.InterpMode = Direction > 0 ? RCIM_Constant : RCIM_Cubic;
			Key.TangentMode = RCTM_User;
			Key.Tangent.ArriveTangent = Key.Tangent.LeaveTangent = float((Target->Y - Target->X) / (Direction * Step.Value));
			Data.AddKey(Outside, Key);
		};
		for (TPair<FName, FControlChannels>& Pair : Controls)
		{
			const TArray<TOptional<FVector2D>>* Targets = Old.Values.Find(Pair.Key);
			const TArray<FOldKey>* Keys = OldKeys.Find(Pair.Key);
			if (!Targets || !Keys || Targets->Num() != 6 + Pair.Value.Other.Num() || Keys->Num() != Targets->Num())
			{
				continue;
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Cut(Pair.Value.Location[Axis], (*Targets)[Axis], (*Keys)[Axis]);
				Cut(Pair.Value.Rotation[Axis], (*Targets)[3 + Axis], (*Keys)[3 + Axis]);
			}
			for (int32 Index = 0; Index < Pair.Value.Other.Num(); ++Index)
			{
				Cut(Pair.Value.Other[Index], (*Targets)[6 + Index], (*Keys)[6 + Index]);
			}
		}
	}

	/** Where in the level the clip's origin was when it was recorded. Tatools Studio saves this with the clip. */
	static bool GetRecordedPlace(const UAnimSequence* Clip, FTransform& OutPlace)
	{
		const FString Value = Clip->GetPackage()->GetMetaData().GetValue(Clip, TEXT("TatoolsRecordedPlace"));
		return !Value.IsEmpty() && OutPlace.InitFromString(Value) && !OutPlace.ContainsNaN();
	}
}

bool UTatoolsLoopLibrary::InsertAnimation(UAnimSequence* Clip, const FTatoolsInsertSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	if (!Clip)
	{
		OutMessage = LOCTEXT("MsgPickAnAnimSequenceFirst", "Pick an Anim Sequence first.").ToString();
		return false;
	}
	const TSharedPtr<ISequencer> Sequencer = TatoolsPrivate::GetActiveSequencer();
	TatoolsPrivate::FRigInfo Rig;
	UMovieSceneSection* Section = nullptr;
	if (!Sequencer.IsValid() || !FindRig(Rig, Section, OutMessage))
	{
		OutMessage = OutMessage.IsEmpty() ? LOCTEXT("MsgOpenALevelSequenceFirst", "Open a Level Sequence first.").ToString() : OutMessage;
		return false;
	}
	USkeletalMeshComponent* MeshComponent = Rig.Mesh.Get();
	USkeletalMesh* Mesh = MeshComponent ? MeshComponent->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh || !Mesh->GetSkeleton())
	{
		OutMessage = LOCTEXT("MsgTheRigIsNotBoundTo", "The rig is not bound to a character with a skeletal mesh.").ToString();
		return false;
	}

	FTransform RecordedPlace;
	const bool bKnowsPlace = !Settings.bStartAtCharacter && GetRecordedPlace(Clip, RecordedPlace); // Retargeting makes a new clip.

	const USkeleton* ClipSkeleton = Clip->GetSkeleton();
	if (ClipSkeleton != Mesh->GetSkeleton() && !(ClipSkeleton && Mesh->GetSkeleton()->IsCompatibleForEditor(ClipSkeleton)))
	{
		UIKRetargeter* Retargeter = Settings.Retargeter.LoadSynchronous();
		if (!Retargeter)
		{
			OutMessage = FText::Format(LOCTEXT("MsgIsForTheSkeletonButThe", "{0} is for the skeleton {1}, but the character uses {2}. Pick an IK Retargeter and try again."), FText::FromString(Clip->GetName()), FText::FromString(GetNameSafe(ClipSkeleton)), FText::FromString(Mesh->GetSkeleton()->GetName())).ToString();
			return false;
		}
		USkeletalMesh* SourceMesh = GetSourceMesh(Clip, OutMessage);
		if (!SourceMesh)
		{
			return false;
		}
		Clip = Retarget(Clip, SourceMesh, Mesh, Retargeter, OutMessage);
		if (!Clip)
		{
			return false;
		}
	}

	const FFrameNumber Step = GetStep(*Sequencer);
	const FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
	// On a whole display frame, or every baked key would sit between frames.
	const FFrameNumber Start = GetPlayhead(*Sequencer);
	const int32 NumFrames = FMath::RoundToInt32(TickResolution.AsFrameNumber(Clip->GetPlayLength()).Value / double(Step.Value));
	const FFrameNumber End = Start + Frames(Step, NumFrames);
	if (NumFrames < 2)
	{
		OutMessage = LOCTEXT("MsgTheClipIsTooShort", "The clip is too short.").ToString();
		return false;
	}

	const FString ClipName = Clip->GetName();
	bool bPlaced = false;
	if (Settings.bStartAtCharacter)
	{
		// The bones can still be where they were before the playhead moved.
		Rig.Rig->Execute(FRigUnit_BeginExecution::EventName);
		FStance Stance;
		UAnimSequence* Placed = GetRigStance(Rig.Rig.Get(), Stance) ? PlaceClip(Clip, Stance) : nullptr;
		bPlaced = Placed != nullptr;
		Clip = bPlaced ? Placed : Clip;
	}
	else if (bKnowsPlace)
	{
		// The rig works in the character's space. Take that out on every frame, because the character itself can be
		// animated too.
		TArray<FFrameNumber> Times;
		for (int32 Frame = 0; Frame <= NumFrames; ++Frame)
		{
			Times.Add(Start + Frames(Step, Frame));
		}
		TArray<FTransform> Moves = UControlRigSequencerEditorLibrary::GetSkeletalMeshComponentWorldTransforms(Section->GetTypedOuter<ULevelSequence>(), MeshComponent, Times, EMovieSceneTimeUnit::TickResolution);
		if (Moves.Num() != Times.Num())
		{
			Moves = { MeshComponent->GetComponentTransform() };
		}
		for (FTransform& Move : Moves)
		{
			Move = RecordedPlace.GetRelativeTransform(Move);
		}
		UAnimSequence* Placed = MoveClip(Clip, Moves);
		if (!Placed)
		{
			OutMessage = LOCTEXT("MsgCouldNotMoveTheClip", "The clip could not be moved to the place where it was recorded.").ToString();
			return false;
		}
		Clip = Placed;
	}

	const FScopedTransaction Transaction(LOCTEXT("InsertAnimation", "Insert Animation On Rig"));
	Section->SetFlags(RF_Transactional);
	Section->Modify();

	// Remember how the old animation enters and leaves the range the clip will replace.
	TMap<FName, FControlChannels> Controls = GetControlChannels(Section, TSet<FName>());
	const FSnapshot Before = FSnapshot::Take(Controls, Start, Start - Step);
	const FSnapshot After = FSnapshot::Take(Controls, End, End + Step);
	const TMap<FName, TArray<FOldKey>> KeysBefore = GetOldKeys(Controls, Start, 1), KeysAfter = GetOldKeys(Controls, End, -1);
	bool bKeysBefore = false, bKeysAfter = false;
	for (const FMovieSceneFloatChannel* Channel : Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>())
	{
		for (const FFrameNumber Time : Channel->GetData().GetTimes())
		{
			bKeysBefore |= Time < Start;
			bKeysAfter |= Time > End;
		}
	}

	const TArray<FName> Selected = Rig.Rig->CurrentControlSelection();
	UMovieSceneControlRigParameterSection* RigSection = Cast<UMovieSceneControlRigParameterSection>(Section);
	if (!RigSection || !BakeClip(RigSection, Clip, MeshComponent, Start, End, Step, Settings.bReduceKeys ? Settings.KeyTolerance : -1.0))
	{
		OutMessage = LOCTEXT("MsgUnrealCouldNotBakeTheClip", "Unreal could not bake the clip onto this rig. The rig needs a Backwards Solve.").ToString();
		return false;
	}

	const int32 BlendFrames = FMath::Min(FMath::RoundToInt32(Settings.BlendSeconds * Sequencer->GetFocusedDisplayRate().AsDecimal()), NumFrames / 2);
	Controls = GetControlChannels(Section, TSet<FName>()); // Baking can rebuild the channels.
	// A clip that goes back to its place can be far from the pose before it. Blending would send the character gliding
	// across the level, so jump there.
	constexpr double MaxGap = 50.0;
	bool bBlended = false, bCut = false;
	const auto Join = [&](const FSnapshot& Old, FFrameNumber Seam, int32 Direction)
	{
		if (bKnowsPlace && GetGap(Controls, Old, Seam) > MaxGap)
		{
			CutSeam(Controls, Old, Direction > 0 ? KeysBefore : KeysAfter, Seam, Direction, Step);
			bCut = true;
		}
		else if (BlendFrames > 0)
		{
			BlendSeam(Controls, Old, Seam, Direction, Step, BlendFrames);
			bBlended = true;
		}
	};
	if (bKeysBefore)
	{
		Join(Before, Start, 1);
	}
	if (bKeysAfter)
	{
		Join(After, End, -1);
	}

	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	// Baking clears the selection, and with several characters the next tool would not know which one to use.
	for (const FName& Control : Selected)
	{
		Rig.Rig->SelectControl(Control, true);
	}
	OutMessage = FText::Format(LOCTEXT("MsgPutOnFramesFromThePlayhead", "Put {0} on {1}: {2} frames from the playhead{3}."), FText::FromString(ClipName), FText::FromString(Rig.GetLabel()), FText::AsNumber(NumFrames), bBlended ? LOCTEXT("MsgBlendedWithTheKeysAroundIt", ", blended with the keys around it") : FText::GetEmpty()).ToString();
	if (Settings.bStartAtCharacter && !bPlaced)
	{
		OutMessage += LOCTEXT("MsgItPlaysWhereItWasRecorded", " It plays where it was recorded, because no bone named pelvis or hips was found.").ToString();
	}
	if (bKnowsPlace)
	{
		OutMessage += LOCTEXT("MsgItPlaysAtItsPlace", " It plays at the place in the level where it was recorded.").ToString();
	}
	if (bCut)
	{
		OutMessage += LOCTEXT("MsgItJumpsThere", " That is far from the keys around it, so the character jumps there instead of blending.").ToString();
	}
	return true;
}

namespace TatoolsLoop
{
	/** The rig, section and frames that a clean-up tool works on. */
	struct FTake
	{
		TSharedPtr<ISequencer> Sequencer;
		TatoolsPrivate::FRigInfo Rig;
		UMovieSceneSection* Section = nullptr;
		FFrameNumber First, Last, Step;
		int32 NumFrames = 0;
		double FramesPerSecond = 30.0;
		/** Every frame, both ends included. */
		TArray<FFrameNumber> Times;

		bool Open(int32 MinFrames, FString& OutMessage)
		{
			Sequencer = TatoolsPrivate::GetActiveSequencer();
			if (!Sequencer.IsValid() || !FindRig(Rig, Section, OutMessage))
			{
				OutMessage = OutMessage.IsEmpty() ? LOCTEXT("MsgOpenALevelSequenceFirst", "Open a Level Sequence first.").ToString() : OutMessage;
				return false;
			}
			if (!GetRange(*Sequencer, MinFrames, First, NumFrames))
			{
				OutMessage = LOCTEXT("MsgTheRangeIsTooShortSet", "The range is too short. Set a selection range in Sequencer (I and O keys).").ToString();
				return false;
			}
			Step = GetStep(*Sequencer);
			Last = First + Frames(Step, NumFrames);
			FramesPerSecond = Sequencer->GetFocusedDisplayRate().AsDecimal();
			for (int32 Index = 0; Index <= NumFrames; ++Index)
			{
				Times.Add(First + Frames(Step, Index));
			}
			return true;
		}

		/** Call right before the first change. */
		void Modify() const
		{
			Section->SetFlags(RF_Transactional);
			Section->Modify();
		}

		void Changed() const
		{
			Section->MarkAsChanged(); // Reading world positions makes Sequencer cache the keys.
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
		}
	};

	enum class EStep : uint8
	{
		Done,
		/** There was nothing for it to do. The keys are as they were. */
		Skipped,
		/** Something went wrong, and the keys may be half changed. */
		Failed
	};

	/** Runs one tool as one undo step, and leaves no undo step behind when it changed nothing. */
	static bool RunAlone(const FText& Name, FString& OutMessage, TFunctionRef<EStep(FText&)> Run)
	{
		FScopedTransaction Transaction(Name);
		FText Message;
		const EStep Result = Run(Message);
		if (Result != EStep::Done)
		{
			Transaction.Cancel();
		}
		OutMessage = Message.ToString();
		return Result == EStep::Done;
	}

	/** A copy of the section's curves, to put back when a later step fails. */
	struct FSavedCurves
	{
		TArray<TPair<FMovieSceneFloatChannel*, FMovieSceneFloatChannel>> Curves;

		explicit FSavedCurves(const TArray<FMovieSceneFloatChannel*>& Channels)
		{
			for (FMovieSceneFloatChannel* Channel : Channels)
			{
				Curves.Emplace(Channel, *Channel);
			}
		}

		void Restore() const
		{
			for (const TPair<FMovieSceneFloatChannel*, FMovieSceneFloatChannel>& Pair : Curves)
			{
				*Pair.Key = Pair.Value;
			}
		}
	};

	/** The legs that use FK at some point in the range. The IK controls do not move those. */
	static TArray<FText> GetLegsInFK(const FTake& Take)
	{
		TArray<FText> Result;
		for (const TPair<FName, FMovieSceneBoolChannel*>& Pair : GetBoolChannels(Take.Section, TSet<FName>()))
		{
			const FString Name = TatoolsPrivate::WithoutModule(Pair.Key).ToString().ToLower();
			if (!Name.StartsWith(TEXT("leg_")) || !Name.Contains(TEXT("fk_ik")))
			{
				continue;
			}
			for (const FFrameNumber Time : Take.Times)
			{
				bool bIK = true;
				if (Pair.Value->Evaluate(FFrameTime(Time), bIK) && !bIK)
				{
					Result.Add(FText::FromName(Pair.Key));
					break;
				}
			}
		}
		return Result;
	}

	// ---------------------------------------------------------------- Feet and travel

	/** A control, where it is in the scene at every frame, and what carries it there. */
	struct FTracked
	{
		FName Name;
		FControlChannels Channels;
		TArray<FTransform> World;
		/** The keys are in the space of whatever carries the control at that frame. */
		TArray<FTransform> Parent;

		bool Read(const FTake& Take, FName InName, const FControlChannels& InChannels)
		{
			Name = InName;
			Channels = InChannels;
			World = UControlRigSequencerEditorLibrary::GetControlRigWorldTransforms(Take.Section->GetTypedOuter<ULevelSequence>(), Take.Rig.Rig.Get(), Name, Take.Times, EMovieSceneTimeUnit::TickResolution);
			if (World.Num() != Take.Times.Num())
			{
				return false;
			}
			Parent.Reset();
			for (int32 Index = 0; Index < World.Num(); ++Index)
			{
				const FVec3 Location = Sample3(Channels.Location, Take.Times[Index]);
				const FVec3 Rotation = Sample3(Channels.Rotation, Take.Times[Index]);
				const FTransform Local(FRotator(Rotation.Y, Rotation.Z, Rotation.X), FVector(Location.X, Location.Y, Location.Z));
				Parent.Add(Local.Inverse() * World[Index]);
			}
			return true;
		}

		std::vector<FVec3> GetPath() const
		{
			std::vector<FVec3> Path;
			for (const FTransform& Transform : World)
			{
				Path.push_back({ Transform.GetLocation().X, Transform.GetLocation().Y, Transform.GetLocation().Z });
			}
			return Path;
		}

		/** Where the control would go if only its parent moved. */
		std::vector<FVec3> GetCarriedPath() const
		{
			const FVector Start = Parent[0].InverseTransformPosition(World[0].GetLocation());
			std::vector<FVec3> Path;
			for (const FTransform& Transform : Parent)
			{
				const FVector Point = Transform.TransformPosition(Start);
				Path.push_back({ Point.X, Point.Y, Point.Z });
			}
			return Path;
		}

		/**
		 * Moves the control through the scene by an offset at each frame. With bMoveLater, the keys after the range move
		 * along by the last offset, so that the character does not jump there. OutMovedLater tells if there were any.
		 */
		void AddWorldOffsets(const FTake& Take, const std::vector<FVec3>& Offsets, bool bMoveLater, bool& bOutMovedLater)
		{
			TArray<FVector> InParent;
			for (int32 Index = 0; Index < Parent.Num(); ++Index)
			{
				const FVec3& Offset = Offsets[size_t(Index)];
				InParent.Add(Parent[Index].InverseTransformVector(FVector(Offset.X, Offset.Y, Offset.Z)));
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				FMovieSceneFloatChannel* Channel = Channels.Location[Axis];
				double Largest = 0.0;
				for (const FVector& Offset : InParent)
				{
					Largest = FMath::Max(Largest, FMath::Abs(Offset[Axis]));
				}
				if (!Channel || Largest < 1e-4)
				{
					continue;
				}
				AddOffset(Channel, Take.First, Take.Last, Take.Step, [&](FFrameNumber Time)
				{
					return InParent[(Time - Take.First).Value / Take.Step.Value][Axis];
				});
				if (bMoveLater)
				{
					TMovieSceneChannelData<FMovieSceneFloatValue> Data = Channel->GetData();
					for (int32 Index = 0; Index < Data.GetTimes().Num(); ++Index)
					{
						if (Data.GetTimes()[Index] > Take.Last)
						{
							Data.GetValues()[Index].Value += float(InParent.Last()[Axis]);
							bOutMovedLater = true;
						}
					}
					Channel->AutoSetTangents();
				}
			}
		}

		/** If the control has keys before, or after, the range. */
		bool HasKeysOutside(const FTake& Take, bool bAfter) const
		{
			for (FMovieSceneFloatChannel* const* Group : { Channels.Location, Channels.Rotation })
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const TArrayView<const FFrameNumber> Times = Group[Axis] ? Group[Axis]->GetTimes() : TArrayView<const FFrameNumber>();
					if (Times.Num() > 0 && (bAfter ? Times.Last() > Take.Last : Times[0] < Take.First))
					{
						return true;
					}
				}
			}
			return false;
		}

		bool CanTurn() const
		{
			return Channels.Rotation[0] && Channels.Rotation[1] && Channels.Rotation[2];
		}

		/** Turns the control in place about the scene's up axis by an angle at each frame. Radians. */
		void AddWorldTurns(const FTake& Take, const std::vector<double>& Turns)
		{
			double Largest = 0.0;
			for (const double Turn : Turns)
			{
				Largest = FMath::Max(Largest, FMath::Abs(Turn));
			}
			if (!CanTurn() || Largest < 1e-6)
			{
				return;
			}
			TArray<FVector> Offsets;
			for (int32 Index = 0; Index < World.Num(); ++Index)
			{
				const FVec3 Before = Sample3(Channels.Rotation, Take.Times[Index]);
				FTransform Turned = World[Index];
				Turned.SetRotation(FQuat(FVector::UpVector, Turns[size_t(Index)]) * World[Index].GetRotation());
				// Controls on the right side can be mirrored, and Inverse() is wrong for a mirrored parent.
				const FRotator Local = Turned.GetRelativeTransform(Parent[Index]).Rotator();
				// Stay on the same turn as the keys, so that the curves do not jump.
				const FVec3 After = NearestEuler({ Local.Roll, Local.Pitch, Local.Yaw }, Before);
				Offsets.Add(FVector(After.X - Before.X, After.Y - Before.Y, After.Z - Before.Z));
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				AddOffset(Channels.Rotation[Axis], Take.First, Take.Last, Take.Step, [&](FFrameNumber Time)
				{
					return Offsets[(Time - Take.First).Value / Take.Step.Value][Axis];
				});
			}
		}
	};

	/** Where the sole of a foot is, in the space of its control. */
	struct FSole
	{
		FVector Ball = FVector::ZeroVector;
		FVector Heel = FVector::ZeroVector;
		/** Off when the rig has no bone at the ball of the foot. Then the control itself stands in for the sole. */
		bool bFound = false;
	};

	/** Reads the sole from the rest pose: the ball from its bone, and the heel behind the ankle by the size of the foot. */
	static FSole GetSole(const UControlRig* Rig, FName Control)
	{
		FSole Sole;
		const URigHierarchy* Hierarchy = Rig ? Rig->GetHierarchy() : nullptr;
		const FRigElementKey ControlKey(Control, ERigElementType::Control);
		if (!Hierarchy || !Hierarchy->Contains(ControlKey))
		{
			return Sole;
		}
		const FTransform Rest = Hierarchy->GetGlobalTransform(ControlKey, true);
		const FVector Ankle = Rest.GetLocation();
		for (const TCHAR* Part : { TEXT("ball"), TEXT("toe") })
		{
			for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Bone))
			{
				const FString Name = Key.Name.ToString();
				const FRigElementKey Foot = Hierarchy->GetFirstParent(Key);
				if (!Name.Contains(Part) || Name.StartsWith(TEXT("ik_")) || Foot.Type != ERigElementType::Bone)
				{
					continue;
				}
				// The foot this control places is the one whose ankle it sits on.
				const FVector Ball = Hierarchy->GetGlobalTransform(Key, true).GetLocation();
				const FVector ToBall = Ball - Ankle;
				if (FVector::Dist(Hierarchy->GetGlobalTransform(Foot, true).GetLocation(), Ankle) > 0.25 * ToBall.Size() || ToBall.Size2D() < 0.5 * ToBall.Size())
				{
					continue;
				}
				Sole.Ball = Rest.InverseTransformPosition(Ball);
				Sole.Heel = Rest.InverseTransformPosition(FVector(Ankle.X - 0.35 * ToBall.X, Ankle.Y - 0.35 * ToBall.Y, Ball.Z));
				Sole.bFound = true;
				return Sole;
			}
		}
		return Sole;
	}

	/** Where the hips are at every frame, which the body turns around. Empty when the character has no such bone. */
	static std::vector<FVec3> GetHipsPath(const FTake& Take)
	{
		std::vector<FVec3> Path;
		USkeletalMeshComponent* Mesh = Take.Rig.Mesh.Get();
		const USkeletalMesh* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
		if (!Asset)
		{
			return Path;
		}
		const FReferenceSkeleton& Bones = Asset->GetRefSkeleton();
		for (int32 Bone = 0; Bone < Bones.GetRawBoneNum(); ++Bone)
		{
			if (IsHips(Bones.GetBoneName(Bone)))
			{
				const TArray<FTransform> World = UControlRigSequencerEditorLibrary::GetSkeletalMeshComponentWorldTransforms(Take.Section->GetTypedOuter<ULevelSequence>(), Mesh, Take.Times, EMovieSceneTimeUnit::TickResolution, Bones.GetBoneName(Bone));
				for (const FTransform& Transform : World)
				{
					Path.push_back({ Transform.GetLocation().X, Transform.GetLocation().Y, Transform.GetLocation().Z });
				}
				break;
			}
		}
		return Path;
	}

	static FFootMotion GetFootMotion(const FTracked& Foot, const FSole& Sole)
	{
		FFootMotion Motion;
		Motion.Control = Foot.GetPath();
		if (!Sole.bFound)
		{
			Motion.Ball = Motion.Heel = Motion.Control;
			return Motion;
		}
		for (const FTransform& Transform : Foot.World)
		{
			const FVector Ball = Transform.TransformPosition(Sole.Ball), Heel = Transform.TransformPosition(Sole.Heel);
			Motion.Ball.push_back({ Ball.X, Ball.Y, Ball.Z });
			Motion.Heel.push_back({ Heel.X, Heel.Y, Heel.Z });
		}
		return Motion;
	}

	/**
	 * Moves the whole character so that it travels as far as its legs step. Only the controls that carry the character
	 * change, which can be the root or the hips, feet and hands together. Returns false, with every key as it was, when
	 * the character does not travel as one.
	 */
	static bool ApplyTravel(const FTake& Take, const FContactFit& Fit, const TArray<FTracked>& Feet, const std::vector<FVec3>& Offsets, bool& bOutMovedLater)
	{
		const std::vector<FVec3> Drift = PathOf(Fit.Drift, Take.FramesPerSecond);
		double Reach = 0.0;
		for (const FVec3& Point : Drift)
		{
			Reach = FMath::Max(Reach, Length(Point) / FMath::Abs(Fit.Slide));
		}
		auto Share = [&](const std::vector<FVec3>& Path) { return TravelShare(Path, Drift) * Fit.Slide; };

		TArray<FTracked> Carriers;
		TSet<FName> FollowsTravel;
		for (const TPair<FName, FControlChannels>& Pair : GetControlChannels(Take.Section, TSet<FName>()))
		{
			// Reading world positions is slow, so look at the control's own keys first.
			FVector Lowest(UE_BIG_NUMBER), Highest(-UE_BIG_NUMBER);
			for (const FFrameNumber Time : Take.Times)
			{
				const FVec3 Location = Sample3(Pair.Value.Location, Time);
				Lowest = Lowest.ComponentMin(FVector(Location.X, Location.Y, Location.Z));
				Highest = Highest.ComponentMax(FVector(Location.X, Location.Y, Location.Z));
			}
			const FTracked* Known = Feet.FindByPredicate([&](const FTracked& Foot) { return Foot.Name == Pair.Key; });
			if (!Known && (Highest - Lowest).Size() < 0.3 * Reach)
			{
				continue;
			}
			FTracked Control;
			if (Known)
			{
				Control = *Known;
			}
			else if (!Control.Read(Take, Pair.Key, Pair.Value))
			{
				return false;
			}
			const std::vector<FVec3> Carried = Control.GetCarriedPath();
			std::vector<FVec3> Own = Control.GetPath();
			for (size_t Index = 0; Index < Own.size(); ++Index)
			{
				Own[Index] = { Own[Index].X - Carried[Index].X, Own[Index].Y - Carried[Index].Y, 0.0 };
			}
			if (Share(Carried) > 0.5)
			{
				FollowsTravel.Add(Pair.Key); // Moves along with a carrier.
			}
			else if (Share(Own) > 0.5)
			{
				FollowsTravel.Add(Pair.Key);
				Carriers.Add(MoveTemp(Control));
			}
		}
		if (Carriers.Num() == 0 || Feet.ContainsByPredicate([&](const FTracked& Foot) { return !FollowsTravel.Contains(Foot.Name); }))
		{
			return false;
		}

		TArray<FMovieSceneFloatChannel*> Channels;
		for (const FTracked& Carrier : Carriers)
		{
			for (FMovieSceneFloatChannel* Channel : Carrier.Channels.Location)
			{
				if (Channel)
				{
					Channels.Add(Channel);
				}
			}
		}
		const FSavedCurves Saved(Channels);
		Take.Modify();
		for (FTracked& Carrier : Carriers)
		{
			Carrier.AddWorldOffsets(Take, Offsets, true, bOutMovedLater);
			UE_LOG(LogTatools, Verbose, TEXT("Matched the travel of %s."), *Carrier.Name.ToString());
		}
		Take.Changed();

		// Rigs can tie their controls together in many ways, so check that the feet really went along.
		for (const FTracked& Foot : Feet)
		{
			FTracked Now;
			bool bFollowed = Now.Read(Take, Foot.Name, Foot.Channels);
			for (int32 Index = 0; bFollowed && Index < Now.World.Num(); ++Index)
			{
				const FVec3& Offset = Offsets[size_t(Index)];
				bFollowed = FVector::Dist(Now.World[Index].GetLocation(), Foot.World[Index].GetLocation() + FVector(Offset.X, Offset.Y, Offset.Z)) < 1.0;
			}
			if (!bFollowed)
			{
				UE_LOG(LogTatools, Warning, TEXT("%s did not follow the travel, so the travel was left as it was."), *Foot.Name.ToString());
				Saved.Restore();
				Take.Changed();
				bOutMovedLater = false;
				return false;
			}
		}
		return true;
	}

	static EStep LockFeetStep(const FTake& Take, const FTatoolsFootLockSettings& Settings, FText& OutMessage)
	{
		// No names would mean every control on the rig.
		if (Settings.FootControls.Num() == 0)
		{
			OutMessage = LOCTEXT("MsgAddTheNamesOfTheFeet", "Add the names of the feet under Foot Controls.");
			return EStep::Skipped;
		}
		TArray<FTracked> Feet;
		std::vector<std::vector<FVec3>> Paths;
		for (const TPair<FName, FControlChannels>& Pair : GetControlChannels(Take.Section, TSet<FName>(Settings.FootControls)))
		{
			if (!IsAnimated(Pair.Value.Location[0]) || !IsAnimated(Pair.Value.Location[1]) || !IsAnimated(Pair.Value.Location[2]))
			{
				continue;
			}
			// A foot is planted on the ground, not on the rig. After inserting a clip the root control carries the
			// travel, so in the control's own space a planted foot slides backwards. Work in world space.
			FTracked Foot;
			if (!Foot.Read(Take, Pair.Key, Pair.Value))
			{
				OutMessage = FText::Format(LOCTEXT("MsgCouldNotReadControl", "Sequencer could not tell where {0} is."), FText::FromName(Pair.Key));
				return EStep::Failed;
			}
			Paths.push_back(Foot.GetPath());
			Feet.Add(MoveTemp(Foot));
		}

		FContactFit Fit;
		if (Settings.bFindLimits)
		{
			Fit = FitContacts(Paths, Take.FramesPerSecond, FContactOptions());
			if (Fit.Drift.empty())
			{
				// Clean steps leave room for a looser limit, which catches feet that land or leave during a turn.
				Fit.Options.MaxSpeed = 30.0;
			}
		}
		else
		{
			Fit.Options.MaxSpeed = Settings.MaxSpeed;
			Fit.Options.MaxHeight = Settings.MaxHeight;
		}
		std::vector<FFootMotion> Motions;
		TArray<FText> WithoutBall;
		for (const FTracked& Foot : Feet)
		{
			const FSole Sole = GetSole(Take.Rig.Rig.Get(), Foot.Name);
			Motions.push_back(GetFootMotion(Foot, Sole));
			if (!Sole.bFound)
			{
				WithoutBall.Add(FText::FromName(Foot.Name));
			}
		}
		std::vector<FVec3> Body = Feet.Num() > 0 ? GetHipsPath(Take) : std::vector<FVec3>();
		if (Body.size() != size_t(Take.Times.Num()))
		{
			Body = MiddleOf(Motions);
		}
		const std::vector<std::vector<FFootStep>> FootSteps = FindSteps(Motions, Body, Take.FramesPerSecond, Fit.Options, Fit.Drift);
		int32 NumContacts = 0, NumTurned = 0;
		for (int32 Index = 0; Index < Feet.Num(); ++Index)
		{
			for (const FFootStep& Step : FootSteps[size_t(Index)])
			{
				++NumContacts;
				NumTurned += Settings.bHoldFootTurn && Step.bTurnsWithBody && Feet[Index].CanTurn() ? 1 : 0;
			}
		}
		if (NumContacts == 0)
		{
			OutMessage = Feet.Num() == 0 ? LOCTEXT("MsgNoIKFootControlsWithKeys", "No IK foot controls with keys were found. Check the names under Foot Controls, and that the legs use IK.")
				: Settings.bFindLimits ? LOCTEXT("MsgNoPlantedFeetFound", "No planted feet found in this range. If this is an in-place loop, lock the feet before taking the travel out. Otherwise turn off Find Limits and raise Max Speed or Max Height.")
				: LOCTEXT("MsgNoPlantedFeetFoundInThis", "No planted feet found in this range. Raise Max Speed or Max Height, or keep the travel if this is an in-place loop.");
			return EStep::Skipped;
		}

		// The IK controls only move the leg while it is in IK, so with FK they do not show how the legs step.
		const TArray<FText> LegsInFK = GetLegsInFK(Take);
		bool bMatched = false, bMovedLater = false;
		if (Settings.bMatchTravel && !Fit.Drift.empty() && LegsInFK.Num() == 0)
		{
			const std::vector<FVec3> Offsets = MatchTravel(Fit, Take.FramesPerSecond);
			bMatched = ApplyTravel(Take, Fit, Feet, Offsets, bMovedLater);
			for (size_t Foot = 0; bMatched && Foot < Motions.size(); ++Foot)
			{
				for (std::vector<FVec3>* Points : { &Motions[Foot].Control, &Motions[Foot].Ball, &Motions[Foot].Heel })
				{
					for (size_t Index = 0; Index < Offsets.size(); ++Index)
					{
						(*Points)[Index].X += Offsets[Index].X;
						(*Points)[Index].Y += Offsets[Index].Y;
					}
				}
			}
		}

		Take.Modify();
		int32 NumFeet = 0;
		for (int32 Index = 0; Index < Feet.Num(); ++Index)
		{
			const std::vector<FFootStep>& Steps = FootSteps[size_t(Index)];
			if (!Steps.empty())
			{
				const bool bHoldTurn = Settings.bHoldFootTurn && Feet[Index].CanTurn();
				const FFootOffsets Offsets = HoldSteps(Motions[size_t(Index)], Steps, Settings.BlendSeconds * Take.FramesPerSecond, bHoldTurn,
					Feet[Index].HasKeysOutside(Take, false), Feet[Index].HasKeysOutside(Take, true));
				bool bUnused = false;
				Feet[Index].AddWorldOffsets(Take, Offsets.Location, false, bUnused);
				Feet[Index].AddWorldTurns(Take, Offsets.Heading);
				++NumFeet;
			}
		}
		Take.Changed();

		TArray<FText> Parts;
		if (bMatched)
		{
			Parts.Add(FText::Format(Fit.Slide > 0.0
				? LOCTEXT("MsgShortenedTravel", "The character traveled further than its legs step, so its travel is now {0} shorter.")
				: LOCTEXT("MsgLengthenedTravel", "The character traveled less far than its legs step, so its travel is now {0} longer."), FText::AsPercent(FMath::Abs(Fit.Slide))));
			if (bMovedLater)
			{
				Parts.Add(LOCTEXT("MsgLaterKeysMoved", "Its keys after the range moved along."));
			}
		}
		Parts.Add(FText::Format(LOCTEXT("MsgLockedStepsOnFeet", "Locked {0} steps on {1} feet."), FText::AsNumber(NumContacts), FText::AsNumber(NumFeet)));
		if (NumTurned > 0)
		{
			Parts.Add(FText::Format(LOCTEXT("MsgStepsTurnedWithBody", "In {0} of them the foot turned along with the body, so its direction is held too."), FText::AsNumber(NumTurned)));
		}
		if (WithoutBall.Num() > 0)
		{
			Parts.Add(FText::Format(LOCTEXT("MsgNoBallOfFoot", "No bone for the ball of the foot was found for {0}, so the control itself is held still."), FText::Join(FText::AsCultureInvariant(TEXT(", ")), WithoutBall)));
		}
		if (!bMatched && !Fit.Drift.empty())
		{
			Parts.Add(FText::Format(Fit.Slide > 0.0
				? LOCTEXT("MsgTravelsFurther", "The character travels further than its legs step: the feet slid along with {0} of the travel. Check that the legs do not stretch.")
				: LOCTEXT("MsgTravelsLess", "The character travels less far than its legs step: the feet slid back by {0} of the travel. Check that the legs do not stretch."),
				FText::AsPercent(FMath::Abs(Fit.Slide))));
			if (Settings.bMatchTravel && LegsInFK.Num() == 0)
			{
				Parts.Add(LOCTEXT("MsgTravelNotMatched", "The travel could not be matched, because this rig does not move as one."));
			}
		}
		for (const FText& Leg : LegsInFK)
		{
			Parts.Add(FText::Format(LOCTEXT("MsgLegIsInFK", "{0} is set to FK, so that leg will not follow until you switch it to IK."), Leg));
		}
		OutMessage = FText::Join(FText::AsCultureInvariant(TEXT(" ")), Parts);
		return EStep::Done;
	}

	// ---------------------------------------------------------------- Smoothing and key reduction

	/** Changes every control when Only is empty. */
	static EStep SmoothStep(const FTake& Take, double CutoffHz, const TSet<FName>& Only, FText& OutMessage)
	{
		TMap<FName, FControlChannels> Controls = GetControlChannels(Take.Section, Only);
		bool bAnyKeys = false;
		for (const TPair<FName, FControlChannels>& Pair : Controls)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				bAnyKeys |= IsAnimated(Pair.Value.Location[Axis]) || IsAnimated(Pair.Value.Rotation[Axis]);
			}
		}
		if (!bAnyKeys)
		{
			OutMessage = LOCTEXT("MsgThereAreNoKeysToSmooth", "There are no keys to smooth.");
			return EStep::Skipped;
		}
		Take.Modify();

		int32 NumChanged = 0;
		auto SmoothChannels = [&](FMovieSceneFloatChannel* const* Channels, int32 Num, bool bAngles)
		{
			std::vector<double> Before[3], After[3];
			for (int32 Index = 0; Index <= Take.NumFrames; ++Index)
			{
				FVec3 Value;
				double* const Values[3] = { &Value.X, &Value.Y, &Value.Z };
				for (int32 Axis = 0; Axis < Num; ++Axis)
				{
					*Values[Axis] = Sample(Channels[Axis], Take.Times[Index]);
					Before[Axis].push_back(*Values[Axis]);
				}
				if (bAngles && Index > 0)
				{
					// A jump from 180 to -180 is no movement, and must not be smoothed into a spin.
					Value = NearestEuler(Value, { After[0].back(), After[1].back(), After[2].back() });
				}
				for (int32 Axis = 0; Axis < Num; ++Axis)
				{
					After[Axis].push_back(*Values[Axis]);
				}
			}
			// Keys after the range still count their turns the old way. Unless the curves meet them, write every value like it was.
			bool bOldTurns = false;
			for (int32 Axis = 0; Axis < Num; ++Axis)
			{
				bOldTurns |= IsAnimated(Channels[Axis]) && Channels[Axis]->GetTimes().Last() > Take.Last && FMath::Abs(After[Axis].back() - Before[Axis].back()) > 1.0;
			}
			for (int32 Axis = 0; Axis < Num; ++Axis)
			{
				const std::vector<double> Continuous = After[Axis];
				SmoothSeries(After[Axis], CutoffHz, Take.FramesPerSecond);
				for (int32 Index = 0; Index <= Take.NumFrames; ++Index)
				{
					// Fade in at both ends so the range still meets the keys around it.
					const double Fade = FMath::Clamp(FMath::Min(Index, Take.NumFrames - Index) / 3.0, 0.0, 1.0);
					After[Axis][Index] = FMath::Lerp(Continuous[Index], After[Axis][Index], Fade);
				}
			}
			for (int32 Index = 0; bAngles && bOldTurns && Index <= Take.NumFrames; ++Index)
			{
				const FVec3 Value = NearestEuler({ After[0][Index], After[1][Index], After[2][Index] }, { Before[0][Index], Before[1][Index], Before[2][Index] });
				After[0][Index] = Value.X;
				After[1][Index] = Value.Y;
				After[2][Index] = Value.Z;
			}
			for (int32 Axis = 0; Axis < Num; ++Axis)
			{
				if (!IsAnimated(Channels[Axis]))
				{
					continue;
				}
				AddOffset(Channels[Axis], Take.First, Take.Last, Take.Step, [&](FFrameNumber Time)
				{
					const int32 Index = (Time - Take.First).Value / Take.Step.Value;
					return After[Axis][Index] - Before[Axis][Index];
				});
				++NumChanged;
			}
		};
		for (TPair<FName, FControlChannels>& Pair : Controls)
		{
			FControlChannels& Control = Pair.Value;
			for (FMovieSceneFloatChannel* Channel : Control.Location)
			{
				SmoothChannels(&Channel, 1, false);
			}
			if (IsAnimated(Control.Rotation[0]) && IsAnimated(Control.Rotation[1]) && IsAnimated(Control.Rotation[2]))
			{
				SmoothChannels(Control.Rotation, 3, true);
			}
			else
			{
				for (FMovieSceneFloatChannel* Channel : Control.Rotation)
				{
					SmoothChannels(&Channel, 1, false);
				}
			}
		}
		Take.Changed();
		OutMessage = FText::Format(LOCTEXT("MsgSmoothedCurvesOverFrames", "Smoothed {0} curves over {1} frames."), FText::AsNumber(NumChanged), FText::AsNumber(Take.NumFrames));
		return EStep::Done;
	}

	/** Changes every control when Only is empty. */
	static EStep ReduceStep(const FTake& Take, double Tolerance, const TSet<FName>& Only, FText& OutMessage)
	{
		const double Within = FMath::Max(Tolerance, 0.0);
		TArray<TPair<FMovieSceneFloatChannel*, double>> Channels;
		int32 NumBefore = 0;
		for (TPair<FName, FControlChannels>& Pair : GetControlChannels(Take.Section, Only))
		{
			auto Add = [&](FMovieSceneFloatChannel* Channel, double ChannelTolerance)
			{
				if (IsAnimated(Channel))
				{
					NumBefore += CountKeys(Channel, Take.First, Take.Last);
					Channels.Emplace(Channel, ChannelTolerance);
				}
			};
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Add(Pair.Value.Location[Axis], Within);
				Add(Pair.Value.Rotation[Axis], Within);
			}
			for (FMovieSceneFloatChannel* Channel : Pair.Value.Other)
			{
				Add(Channel, 0.01 * Within); // Scales and sliders run from 0 to 1, where a tenth is a lot.
			}
		}
		if (NumBefore == 0)
		{
			OutMessage = LOCTEXT("MsgThereAreNoKeysToReduce", "There are no keys to reduce.");
			return EStep::Skipped;
		}
		Take.Modify();
		int32 NumRemoved = 0;
		for (const TPair<FMovieSceneFloatChannel*, double>& Pair : Channels)
		{
			NumRemoved += ReduceKeys(Pair.Key, Take.First, Take.Last, Take.Step, Pair.Value);
		}
		if (NumRemoved == 0)
		{
			OutMessage = LOCTEXT("MsgNoKeysToSpare", "Every key is needed at this tolerance. Raise it to remove more.");
			return EStep::Skipped;
		}
		Take.Changed();
		OutMessage = FText::Format(LOCTEXT("MsgReducedKeys", "Removed {0} of {1} keys."), FText::AsNumber(NumRemoved), FText::AsNumber(NumBefore));
		return EStep::Done;
	}

	// ---------------------------------------------------------------- Blocking to spline

	/** One curve of a blocked control. Frames count from the start of the range. */
	struct FBlockCurve
	{
		FMovieSceneFloatChannel* Channel = nullptr;
		std::vector<double> KeyFrames, KeyValues;
		/** What the curve holds up to its first key in the range. */
		double Before = 0.0;
		/** How the last key in the range leads to the ones after it. */
		ERichCurveInterpMode LastMode = RCIM_Cubic;
		bool bStepped = false;
		std::vector<double> AtPoses;
		/** The keys before and after the range, as they were. */
		TArray<FMovieSceneFloatValue> Outside;

		void Read(const FTake& Take, FMovieSceneFloatChannel* InChannel)
		{
			Channel = InChannel;
			const TArrayView<const FFrameNumber> Times = Channel->GetData().GetTimes();
			const TArrayView<const FMovieSceneFloatValue> Values = Channel->GetData().GetValues();
			Before = Times.Num() > 0 ? Values[0].Value : 0.0;
			for (int32 Index = 0; Index < Times.Num(); ++Index)
			{
				if (Times[Index] < Take.First || Times[Index] > Take.Last)
				{
					Outside.Add(Values[Index]);
				}
				if (Times[Index] < Take.First)
				{
					Before = Values[Index].Value;
				}
				else if (Times[Index] <= Take.Last)
				{
					KeyFrames.push_back(double((Times[Index] - Take.First).Value) / Take.Step.Value);
					KeyValues.push_back(Values[Index].Value);
					bStepped |= Values[Index].InterpMode == RCIM_Constant;
					LastMode = Index + 1 < Times.Num() ? Values[Index].InterpMode.GetValue() : RCIM_Cubic;
				}
			}
		}

		bool Varies() const
		{
			return std::any_of(AtPoses.begin(), AtPoses.end(), [this](double Value) { return std::fabs(Value - AtPoses[0]) > 1e-4; });
		}

		/** Replaces the keys in the range. */
		void Write(const FTake& Take, const std::vector<double>& Frames, const std::vector<double>& Values) const
		{
			TArray<FKeyHandle> OldKeys;
			Channel->GetKeys(TRange<FFrameNumber>(TRangeBound<FFrameNumber>::Inclusive(Take.First), TRangeBound<FFrameNumber>::Inclusive(Take.Last)), nullptr, &OldKeys);
			Channel->DeleteKeys(OldKeys);
			for (size_t Index = 0; Index < Frames.size(); ++Index)
			{
				FMovieSceneFloatValue Key(static_cast<float>(Values[Index]));
				Key.InterpMode = Index + 1 < Frames.size() ? RCIM_Cubic : LastMode;
				// Never swings past a key, also after the animator has moved some.
				Key.TangentMode = RCTM_SmartAuto;
				Channel->GetData().UpdateOrAddKey(Take.First + FFrameNumber(FMath::RoundToInt32(Frames[Index] * Take.Step.Value)), Key);
			}
			Channel->AutoSetTangents();
		}

		/** Each automatic tangent depends on the ones next to it, so new keys in the range also bend the curve far outside it. */
		void RestoreOutside(const FTake& Take) const
		{
			const TArrayView<const FFrameNumber> Times = Channel->GetData().GetTimes();
			const TArrayView<FMovieSceneFloatValue> Values = Channel->GetData().GetValues();
			for (int32 Index = 0, Next = 0; Index < Times.Num() && Next < Outside.Num(); ++Index)
			{
				if (Times[Index] < Take.First || Times[Index] > Take.Last)
				{
					Values[Index] = Outside[Next++];
				}
			}
		}
	};

	struct FBlockControl
	{
		FName Name;
		FControlChannels Channels;
		FBlockCurve Location[3], Rotation[3];
		TArray<FBlockCurve> Other;
		/** A foot, or something that carries one. Any drift would make the foot slide. */
		bool bCarriesFoot = false;

		void ForEach(TFunctionRef<void(FBlockCurve&)> Func)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Func(Location[Axis]);
				Func(Rotation[Axis]);
			}
			for (FBlockCurve& Curve : Other)
			{
				Func(Curve);
			}
		}

		FVec3 At(const FBlockCurve (&Curves)[3], size_t Pose) const
		{
			auto Get = [Pose](const FBlockCurve& Curve) { return Curve.AtPoses.empty() ? 0.0 : Curve.AtPoses[Pose]; };
			return { Get(Curves[0]), Get(Curves[1]), Get(Curves[2]) };
		}

		/** How far the control goes between two poses. Turning counts as moving something 30 cm away. Centimeters. */
		double GetDistance(size_t From, size_t To) const
		{
			const FVec3 A = At(Location, From), B = At(Location, To), RA = At(Rotation, From), RB = At(Rotation, To);
			const double Turn = FRotator(RA.Y, RA.Z, RA.X).Quaternion().AngularDistance(FRotator(RB.Y, RB.Z, RB.X).Quaternion());
			double Distance = FMath::Sqrt(FMath::Square(Length({ B.X - A.X, B.Y - A.Y, B.Z - A.Z })) + FMath::Square(30.0 * Turn));
			for (const FBlockCurve& Curve : Other)
			{
				// Sliders and scales mostly run from 0 to 1. A smile takes about as long as a small move.
				if (!Curve.AtPoses.empty())
				{
					Distance = FMath::Max(Distance, FMath::Min(10.0 * FMath::Abs(Curve.AtPoses[To] - Curve.AtPoses[From]), 20.0));
				}
			}
			return Distance;
		}
	};

	/** Float switches, such as IK/FK. Halfway between two poses they would show neither limb. */
	static bool IsSwitch(const FName& Name)
	{
		const FString Lower = Name.ToString().ToLower();
		return Lower.Contains(TEXT("switch")) || Lower.Contains(TEXT("fk_ik")) || Lower.Contains(TEXT("ik_fk"));
	}

	/** Takes out the keys between two frames. The keys on the two frames stay. */
	static void DeleteBetween(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To)
	{
		// GetKeys counts an exclusive bound as part of the range, which would take the two keys as well.
		const FFrameNumber OneTick(1);
		TArray<FKeyHandle> OldKeys;
		Channel->GetKeys(TRange<FFrameNumber>::Inclusive(From + OneTick, To - OneTick), nullptr, &OldKeys);
		Channel->DeleteKeys(OldKeys);
	}

	/** Adds keys after the frame From until the curve follows Wanted, which starts there. Returns false when it already did. */
	static bool AddMissingKeys(FMovieSceneFloatChannel* Channel, const FTake& Take, int32 From, const TArray<double>& Wanted)
	{
		bool bAdded = false;
		while (true)
		{
			int32 Worst = INDEX_NONE;
			double WorstError = 0.02;
			for (int32 Index = 1; Index + 1 < Wanted.Num(); ++Index)
			{
				const double Error = FMath::Abs(Sample(Channel, Take.Times[From + Index]) - Wanted[Index]);
				if (Error > WorstError)
				{
					WorstError = Error;
					Worst = Index;
				}
			}
			if (Worst == INDEX_NONE || Channel->GetData().FindKey(Take.Times[From + Worst]) != INDEX_NONE)
			{
				return bAdded;
			}
			Channel->AddCubicKey(Take.Times[From + Worst], float(Wanted[Worst]));
			Channel->AutoSetTangents();
			bAdded = true;
		}
	}

	/**
	 * A foot that is in one place in two poses stays there in between, also while the root control moves underneath it.
	 * World holds where the foot is in each pose. Returns how many times it had to be held.
	 */
	static int32 HoldFootBetweenPoses(const FTake& Take, const FBlockControl& Foot, const std::vector<FBlockPose>& Poses, const TArray<FTransform>& World)
	{
		FTracked Now;
		if (World.Num() != int32(Poses.size()) || !Now.Read(Take, Foot.Name, Foot.Channels))
		{
			return 0;
		}
		struct FFit
		{
			FMovieSceneFloatChannel* Channel;
			int32 From;
			TArray<double> Wanted;
		};
		TArray<FFit> Fits;
		int32 NumHeld = 0;
		for (int32 Pose = 0; Pose + 1 < World.Num(); ++Pose)
		{
			const int32 From = FMath::RoundToInt32(Poses[size_t(Pose)].Frame), To = FMath::RoundToInt32(Poses[size_t(Pose) + 1].Frame);
			const FTransform& A = World[Pose];
			const FTransform& B = World[Pose + 1];
			if (FVector::Dist(A.GetLocation(), B.GetLocation()) > 1.0)
			{
				continue;
			}
			// A foot that rolls or pivots in place keeps the turn it has.
			const bool bHoldTurn = A.GetRotation().AngularDistance(B.GetRotation()) < FMath::DegreesToRadians(3.0);
			TArray<double> Wanted[6];
			double Slide = 0.0, Turn = 0.0;
			FVec3 LastRotation = Sample3(Foot.Channels.Rotation, Take.Times[From]);
			for (int32 Index = From; Index <= To; ++Index)
			{
				FTransform Target = Now.World[Index];
				const double Alpha = double(Index - From) / FMath::Max(To - From, 1);
				Target.SetLocation(FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha));
				if (bHoldTurn)
				{
					Target.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha));
				}
				Slide = FMath::Max(Slide, FVector::Dist(Target.GetLocation(), Now.World[Index].GetLocation()));
				Turn = FMath::Max(Turn, Target.GetRotation().AngularDistance(Now.World[Index].GetRotation()));
				// Controls on the right side of a rig are often mirrored. Multiplying by an inverse goes wrong there.
				const FTransform Local = Target.GetRelativeTransform(Now.Parent[Index]);
				const FRotator Rotator = Local.Rotator();
				LastRotation = NearestEuler({ Rotator.Roll, Rotator.Pitch, Rotator.Yaw }, LastRotation);
				const double Values[6] = { Local.GetLocation().X, Local.GetLocation().Y, Local.GetLocation().Z, LastRotation.X, LastRotation.Y, LastRotation.Z };
				for (int32 Axis = 0; Axis < 6; ++Axis)
				{
					Wanted[Axis].Add(Values[Axis]);
				}
			}
			if (Slide < 0.1 && Turn < FMath::DegreesToRadians(0.2))
			{
				continue;
			}
			for (int32 Axis = 0; Axis < 6; ++Axis)
			{
				FMovieSceneFloatChannel* Channel = Axis < 3 ? Foot.Channels.Location[Axis] : Foot.Channels.Rotation[Axis - 3];
				if (IsAnimated(Channel))
				{
					DeleteBetween(Channel, Take.Times[From], Take.Times[To]);
					Fits.Add({ Channel, From, MoveTemp(Wanted[Axis]) });
				}
			}
			++NumHeld;
		}
		// Keys after a pose also change how the curve arrives there, so go round until every stretch fits.
		bool bAdded = true;
		for (int32 Round = 0; bAdded && Round < 5; ++Round)
		{
			bAdded = false;
			for (const FFit& Fit : Fits)
			{
				bAdded |= AddMissingKeys(Fit.Channel, Take, Fit.From, Fit.Wanted);
			}
		}
		return NumHeld;
	}

	/** Changes every control when Only is empty. */
	static EStep BlockingStep(const FTake& Take, const FTatoolsBlockingSettings& Settings, const TSet<FName>& Only, FText& OutMessage)
	{
		UControlRig* Rig = Take.Rig.Rig.Get();
		const URigHierarchy* Hierarchy = Rig->GetHierarchy();
		UMovieSceneControlRigParameterSection* RigSection = Cast<UMovieSceneControlRigParameterSection>(Take.Section);
		auto IsFoot = [&Settings](const FName& Name) { return Settings.FootControls.Contains(Name) || Settings.FootControls.Contains(TatoolsPrivate::WithoutModule(Name)); };

		TSet<FName> FootCarriers;
		for (const FRigElementKey& Key : Hierarchy->GetAllKeys(false, ERigElementType::Control))
		{
			if (IsFoot(Key.Name))
			{
				FootCarriers.Add(Key.Name);
				TArray<FRigElementKey> Pending = { Key };
				while (Pending.Num() > 0)
				{
					const FRigElementKey Child = Pending.Pop();
					for (const FRigElementKey& Parent : Hierarchy->GetParents(Child, false))
					{
						// Every space a control could switch to is listed as a parent. Those it does not use have no weight.
						if (!Hierarchy->GetParentWeight(Child, Parent).IsAlmostZero() && !FootCarriers.Contains(Parent.Name))
						{
							FootCarriers.Add(Parent.Name);
							Pending.Add(Parent);
						}
					}
				}
			}
		}

		TArray<FBlockControl> Controls;
		TArray<FText> ChangesSpace;
		std::vector<std::vector<double>> KeyFrames;
		for (const TPair<FName, FControlChannels>& Pair : GetControlChannels(Take.Section, Only))
		{
			if (IsSwitch(Pair.Key))
			{
				continue;
			}
			FBlockControl Control;
			Control.Name = Pair.Key;
			Control.Channels = Pair.Value;
			Control.bCarriesFoot = FootCarriers.Contains(Pair.Key);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (Pair.Value.Location[Axis])
				{
					Control.Location[Axis].Read(Take, Pair.Value.Location[Axis]);
				}
				if (Pair.Value.Rotation[Axis])
				{
					Control.Rotation[Axis].Read(Take, Pair.Value.Rotation[Axis]);
				}
			}
			for (FMovieSceneFloatChannel* Channel : Pair.Value.Other)
			{
				Control.Other.AddDefaulted_GetRef().Read(Take, Channel);
			}
			bool bHasKeys = false, bStepped = false;
			Control.ForEach([&](FBlockCurve& Curve)
			{
				bHasKeys |= !Curve.KeyFrames.empty();
				bStepped |= Curve.bStepped;
			});
			if (!bHasKeys || (Settings.bOnlySteppedKeys && !bStepped))
			{
				continue;
			}
			// Values on both sides of a change of space do not belong together, so nothing can go in between.
			const FSpaceControlNameAndChannel* Space = RigSection ? RigSection->GetSpaceChannel(Pair.Key) : nullptr;
			if (Space && Space->SpaceCurve.GetNumKeys() > 1)
			{
				ChangesSpace.Add(FText::FromName(Pair.Key));
				continue;
			}
			Control.ForEach([&KeyFrames](FBlockCurve& Curve) { KeyFrames.push_back(Curve.KeyFrames); });
			Controls.Add(MoveTemp(Control));
		}
		const std::vector<FBlockPose> Poses = FindPoses(KeyFrames);
		if (Poses.size() < 2)
		{
			OutMessage = Settings.bOnlySteppedKeys
				? LOCTEXT("MsgNoStepped", "There are no two poses with stepped keys in this range. Set the keys of your blocking to Constant, or turn off Only Stepped Keys.")
				: LOCTEXT("MsgNoPoses", "There are no two poses in this range.");
			return EStep::Skipped;
		}

		// Read where the feet are before any key changes.
		TArray<FFrameNumber> PoseTimes;
		int32 NumLinedUp = 0;
		for (const FBlockPose& Pose : Poses)
		{
			PoseTimes.Add(Take.First + FFrameNumber(FMath::RoundToInt32(Pose.Frame * Take.Step.Value)));
			NumLinedUp += Pose.Last > Pose.First ? 1 : 0;
		}
		TMap<FName, TArray<FTransform>> FeetInPoses;
		for (const FBlockControl& Control : Controls)
		{
			if (IsFoot(Control.Name))
			{
				FeetInPoses.Add(Control.Name, UControlRigSequencerEditorLibrary::GetControlRigWorldTransforms(Take.Section->GetTypedOuter<ULevelSequence>(), Rig, Control.Name, PoseTimes, EMovieSceneTimeUnit::TickResolution));
			}
		}

		for (FBlockControl& Control : Controls)
		{
			Control.ForEach([&Poses](FBlockCurve& Curve)
			{
				if (!Curve.KeyFrames.empty())
				{
					Curve.AtPoses = ValuesAtPoses(Curve.KeyFrames, Curve.KeyValues, Curve.Before, Poses);
				}
			});
			// Two poses can write nearly the same rotation half a turn or a full turn apart. In between it would spin.
			if (!Control.Rotation[0].AtPoses.empty() && !Control.Rotation[1].AtPoses.empty() && !Control.Rotation[2].AtPoses.empty())
			{
				for (size_t Pose = 1; Pose < Poses.size(); ++Pose)
				{
					const FVec3 Value = NearestEuler(Control.At(Control.Rotation, Pose), Control.At(Control.Rotation, Pose - 1));
					Control.Rotation[0].AtPoses[Pose] = Value.X;
					Control.Rotation[1].AtPoses[Pose] = Value.Y;
					Control.Rotation[2].AtPoses[Pose] = Value.Z;
				}
			}
		}

		// One leave frame for the whole character, so that the keys stay in columns and are easy to retime.
		std::vector<double> Leave;
		int32 NumHolds = 0;
		for (size_t Pose = 0; Pose + 1 < Poses.size(); ++Pose)
		{
			double Distance = 0.0;
			for (const FBlockControl& Control : Controls)
			{
				Distance = FMath::Max(Distance, Control.GetDistance(Pose, Pose + 1));
			}
			const double Move = MoveFrames(Distance, Take.FramesPerSecond, Settings.MoveSpeed);
			Leave.push_back(Distance < 0.01 ? -1.0 : LeaveFrame(Poses[Pose].Frame, Poses[Pose + 1].Frame, Move, 3.0));
			NumHolds += Leave.back() >= 0.0 ? 1 : 0;
		}

		Take.Modify();
		int32 NumControls = 0;
		for (FBlockControl& Control : Controls)
		{
			const double Drift = Control.bCarriesFoot ? 0.0 : FMath::Clamp(double(Settings.HoldDrift), 0.0, 0.5);
			bool bChanged = false;
			Control.ForEach([&](FBlockCurve& Curve)
			{
				if (Curve.AtPoses.empty())
				{
					return;
				}
				bChanged = true;
				std::vector<double> Frames, Values;
				if (!Curve.Varies())
				{
					// Nothing moves here. Keep the keys it has instead of adding a full column to every curve.
					Curve.Write(Take, Curve.KeyFrames, Curve.KeyValues);
					return;
				}
				for (size_t Pose = 0; Pose < Poses.size(); ++Pose)
				{
					Frames.push_back(Poses[Pose].Frame);
					Values.push_back(Curve.AtPoses[Pose]);
					if (Pose < Leave.size() && Leave[Pose] >= 0.0)
					{
						Frames.push_back(Leave[Pose]);
						Values.push_back(FMath::Lerp(Curve.AtPoses[Pose], Curve.AtPoses[Pose + 1], Drift));
					}
				}
				Curve.Write(Take, Frames, Values);
			});
			NumControls += bChanged ? 1 : 0;
		}
		Take.Changed();

		int32 NumFeetHeld = 0;
		for (const FBlockControl& Control : Controls)
		{
			if (const TArray<FTransform>* World = FeetInPoses.Find(Control.Name))
			{
				NumFeetHeld += HoldFootBetweenPoses(Take, Control, Poses, *World);
			}
		}
		for (FBlockControl& Control : Controls)
		{
			Control.ForEach([&Take](FBlockCurve& Curve)
			{
				if (!Curve.AtPoses.empty())
				{
					Curve.RestoreOutside(Take);
				}
			});
		}
		Take.Changed();

		TArray<FText> Lines;
		Lines.Add(FText::Format(LOCTEXT("MsgSplined", "Smoothed {0} poses on {1} {1}|plural(one=control,other=controls) and kept {2} {2}|plural(one=hold,other=holds)."), FText::AsNumber(int32(Poses.size())), FText::AsNumber(NumControls), FText::AsNumber(NumHolds)));
		if (NumLinedUp > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgLinedUp", "Lined up {0} {0}|plural(one=pose,other=poses) that had keys one frame apart."), FText::AsNumber(NumLinedUp)));
		}
		if (NumFeetHeld > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgFeetHeld", "Held planted feet still {0} {0}|plural(one=time,other=times) while the character moved over them."), FText::AsNumber(NumFeetHeld)));
		}
		const TArray<FText> LegsInFK = GetLegsInFK(Take);
		if (LegsInFK.Num() > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgFKFeetSlide", "The legs use FK ({0}), so planted feet can slide between poses. Block the legs in IK to keep them still."), FText::Join(FText::AsCultureInvariant(TEXT(", ")), LegsInFK)));
		}
		if (ChangesSpace.Num() > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgChangesSpace", "Left stepped, because they change space: {0}."), FText::Join(FText::AsCultureInvariant(TEXT(", ")), ChangesSpace)));
		}
		OutMessage = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines);
		return EStep::Done;
	}
}

bool UTatoolsLoopLibrary::LockFeet(const FTatoolsFootLockSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	FTake Take;
	return Take.Open(4, OutMessage) && RunAlone(LOCTEXT("LockFeet", "Lock Feet"), OutMessage, [&](FText& Message) { return LockFeetStep(Take, Settings, Message); });
}

bool UTatoolsLoopLibrary::SmoothSequencerKeys(float CutoffHz, FString& OutMessage)
{
	using namespace TatoolsLoop;

	FTake Take;
	return Take.Open(6, OutMessage) && RunAlone(LOCTEXT("SmoothKeys", "Smooth Keys"), OutMessage, [&](FText& Message) { return SmoothStep(Take, CutoffHz, TSet<FName>(Take.Rig.Rig->CurrentControlSelection()), Message); });
}

bool UTatoolsLoopLibrary::ReduceSequencerKeys(float Tolerance, FString& OutMessage)
{
	using namespace TatoolsLoop;

	FTake Take;
	return Take.Open(2, OutMessage) && RunAlone(LOCTEXT("ReduceKeys", "Reduce Keys"), OutMessage, [&](FText& Message) { return ReduceStep(Take, Tolerance, TSet<FName>(Take.Rig.Rig->CurrentControlSelection()), Message); });
}

bool UTatoolsLoopLibrary::BlockingToSpline(const FTatoolsBlockingSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	FTake Take;
	return Take.Open(2, OutMessage) && RunAlone(LOCTEXT("BlockingToSpline", "Blocking to Spline"), OutMessage, [&](FText& Message) { return BlockingStep(Take, Settings, TSet<FName>(Take.Rig.Rig->CurrentControlSelection()), Message); });
}

bool UTatoolsLoopLibrary::CleanUpTake(const FTatoolsCleanUpSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	FTake Take;
	if (!Take.Open(6, OutMessage))
	{
		return false;
	}
	TArray<FMovieSceneFloatChannel*> Channels;
	int32 NumKeys = 0;
	for (FMovieSceneFloatChannel* Channel : Take.Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>())
	{
		Channels.Add(Channel);
		NumKeys += CountKeys(Channel, Take.First, Take.Last);
	}
	if (NumKeys == 0)
	{
		OutMessage = LOCTEXT("MsgNoKeysInRange", "The rig has no keys in this range.").ToString();
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("CleanUpTake", "Clean Up Take"));
	const FSavedCurves Saved(Channels);
	Take.Modify();

	TArray<FText> Lines;
	bool bChanged = false;
	// Returns false when the step went wrong, after putting every key back.
	auto Run = [&](const FText& Name, TFunctionRef<EStep(FText&)> Step)
	{
		FText Message;
		const EStep Result = Step(Message);
		if (Result == EStep::Failed)
		{
			Saved.Restore();
			Take.Changed();
			Transaction.Cancel();
			OutMessage = FText::Format(LOCTEXT("MsgCleanUpFailed", "Nothing was changed. {0} went wrong: {1}"), Name, Message).ToString();
			return false;
		}
		bChanged |= Result == EStep::Done;
		Lines.Add(FText::Format(Result == EStep::Done ? LOCTEXT("StepDone", "{0}: {1}") : LOCTEXT("StepSkipped", "{0}, skipped: {1}"), Name, Message));
		return true;
	};

	const TSet<FName> Everything;
	if (Settings.bSmooth && !Run(LOCTEXT("StepSmooth", "Smoothing"), [&](FText& Message) { return SmoothStep(Take, Settings.SmoothCutoffHz, Everything, Message); }))
	{
		return false;
	}
	if (Settings.bLockFeet && !Run(LOCTEXT("StepFeet", "Feet"), [&](FText& Message)
	{
		const TArray<FText> LegsInFK = GetLegsInFK(Take);
		if (LegsInFK.Num() > 0)
		{
			Message = FText::Format(LOCTEXT("MsgLegsInFK", "The legs use FK ({0}). Switch them to IK to hold the feet."), FText::Join(FText::AsCultureInvariant(TEXT(", ")), LegsInFK));
			return EStep::Skipped;
		}
		return LockFeetStep(Take, Settings.Feet, Message);
	}))
	{
		return false;
	}
	if (Settings.bReduceKeys && !Run(LOCTEXT("StepKeys", "Keys"), [&](FText& Message) { return ReduceStep(Take, Settings.KeyTolerance, Everything, Message); }))
	{
		return false;
	}

	if (!bChanged)
	{
		Saved.Restore();
		Take.Changed();
		Transaction.Cancel();
	}
	OutMessage = Lines.Num() > 0 ? FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines).ToString() : LOCTEXT("MsgEveryStepIsOff", "Every step is turned off.").ToString();
	return bChanged;
}

TArray<UAnimSequence*> UTatoolsLoopLibrary::ProcessClips(const TArray<UAnimSequence*>& Clips, USkeletalMesh* TargetMesh, const FTatoolsBatchSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	TArray<UAnimSequence*> Results;
	TArray<FString> Problems;
	UIKRetargeter* Retargeter = Settings.Retargeter.LoadSynchronous();
	if (Retargeter && !TargetMesh)
	{
		OutMessage = LOCTEXT("MsgSelectTheCharacterToRetargetTo", "Select the character to retarget to first.").ToString();
		return Results;
	}
	if (!Retargeter && !Settings.bSmooth && !Settings.bLoop)
	{
		OutMessage = LOCTEXT("MsgNothingToDoPickAnIK", "Nothing to do. Pick an IK Retargeter, or turn on Smooth or Loop.").ToString();
		return Results;
	}

	FScopedSlowTask Task(float(Clips.Num()), LOCTEXT("Processing", "Processing clips"));
	Task.MakeDialog(true);
	for (UAnimSequence* Clip : Clips)
	{
		if (Task.ShouldCancel())
		{
			Problems.Add(LOCTEXT("MsgCancelled", "Cancelled.").ToString());
			break;
		}
		Task.EnterProgressFrame(1.f, FText::FromString(GetNameSafe(Clip)));
		if (!Clip || !Clip->GetDataModel())
		{
			continue;
		}
		FString Problem;
		UAnimSequence* Result = nullptr;
		if (Retargeter && Clip->GetSkeleton() != TargetMesh->GetSkeleton())
		{
			USkeletalMesh* SourceMesh = GetSourceMesh(Clip, Problem);
			Result = SourceMesh ? Retarget(Clip, SourceMesh, TargetMesh, Retargeter, Problem) : nullptr;
		}
		else if (Settings.bSmooth || Settings.bLoop)
		{
			Result = CopyClip(Clip, TEXT("_Clean"), Problem);
		}
		else
		{
			continue; // Already for this character.
		}
		if (Result && Settings.bSmooth)
		{
			SmoothInPlace(Result, Settings.SmoothCutoffHz);
		}
		if (Result && Settings.bLoop)
		{
			FLoopRange Range;
			if (FindRange(Result, Settings.Loop, Range, Problem))
			{
				LoopInPlace(Result, Settings.Loop, Range);
			}
		}
		if (Result)
		{
			Results.Add(Result);
		}
		if (!Problem.IsEmpty())
		{
			UE_LOG(LogTatools, Warning, TEXT("%s: %s"), *Clip->GetName(), *Problem);
			Problems.Add(FString::Printf(TEXT("%s: %s"), *Clip->GetName(), *Problem));
		}
	}
	OutMessage = FText::Format(LOCTEXT("MsgMadeClipsFrom", "Made {0} clips from {1}."), FText::AsNumber(Results.Num()), FText::AsNumber(Clips.Num())).ToString();
	if (Problems.Num() > 0)
	{
		OutMessage += FText::Format(LOCTEXT("MsgHadProblemsListedInTheOutput", " {0} had problems, listed in the Output Log. First: {1}"), FText::AsNumber(Problems.Num()), FText::FromString(Problems[0])).ToString();
	}
	return Results;
}

#undef LOCTEXT_NAMESPACE
