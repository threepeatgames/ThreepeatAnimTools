// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsLoopLibrary.h"
#include "Core/TatoolsLoopMath.h"
#include "TatoolsSequencerUtils.h"
#include "ThreepeatAnimTools.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetData.h"
#include "AssetToolsModule.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "IPythonScriptPlugin.h"
#include "ISequencer.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "ReferenceSkeleton.h"
#include "Retargeter/IKRetargeter.h"
#include "ScopedTransaction.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"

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

	/** The nine float channels of one transform control. Missing ones are null. */
	struct FControlChannels
	{
		FMovieSceneFloatChannel* Location[3] = {};
		FMovieSceneFloatChannel* Rotation[3] = {};
		/** Scale and plain float controls. */
		TArray<FMovieSceneFloatChannel*> Other;
	};

	/** Groups the section's channels by control. Channel names look like "hand_l_ik_ctrl.Location.X". */
	static TMap<FName, FControlChannels> GetControlChannels(UMovieSceneSection* Section, const TSet<FName>& OnlyControls)
	{
		TMap<FName, FControlChannels> Result;
		const FMovieSceneChannelProxy& Proxy = Section->GetChannelProxy();
		const TArrayView<FMovieSceneFloatChannel*> Channels = Proxy.GetChannels<FMovieSceneFloatChannel>();
		const TArrayView<const FMovieSceneChannelMetaData> MetaData = Proxy.GetMetaData<FMovieSceneFloatChannel>();
		for (int32 Index = 0; Index < Channels.Num(); ++Index)
		{
			TArray<FString> Parts;
			MetaData[Index].Name.ToString().ParseIntoArray(Parts, TEXT("."));
			// The section's own blend weight sits in the same list. It has no control, so leave it alone.
			if (Parts.Num() == 0 || !Channels[Index] || (Parts.Num() == 1 && Parts[0] == TEXT("Weight")))
			{
				continue;
			}
			const FName Control(*Parts[0]);
			if (OnlyControls.Num() > 0 && !OnlyControls.Contains(Control))
			{
				continue;
			}
			FControlChannels& Entry = Result.FindOrAdd(Control);
			const int32 Axis = Parts.Num() < 3 ? INDEX_NONE : Parts[2] == TEXT("X") ? 0 : Parts[2] == TEXT("Y") ? 1 : Parts[2] == TEXT("Z") ? 2 : INDEX_NONE;
			if (Axis != INDEX_NONE && Parts[1] == TEXT("Location"))
			{
				Entry.Location[Axis] = Channels[Index];
			}
			else if (Axis != INDEX_NONE && Parts[1] == TEXT("Rotation"))
			{
				Entry.Rotation[Axis] = Channels[Index];
			}
			else
			{
				Entry.Other.Add(Channels[Index]);
			}
		}
		return Result;
	}

	/** Count display frames in ticks. FFrameNumber's own operator* goes through float and loses ticks. */
	static FFrameNumber Frames(FFrameNumber Step, int32 Count)
	{
		return FFrameNumber(Step.Value * Count);
	}

	static double Sample(const FMovieSceneFloatChannel* Channel, FFrameNumber Time)
	{
		float Value = 0.f;
		if (Channel)
		{
			Channel->Evaluate(FFrameTime(Time), Value);
		}
		return Value;
	}

	static bool IsAnimated(const FMovieSceneFloatChannel* Channel)
	{
		return Channel && Channel->GetNumKeys() > 0;
	}

	static FVec3 Sample3(FMovieSceneFloatChannel* const (&Channels)[3], FFrameNumber Time)
	{
		return { Sample(Channels[0], Time), Sample(Channels[1], Time), Sample(Channels[2], Time) };
	}

	/**
	 * Adds Offset(Time) to a channel between two times, with one key per display frame.
	 * Keys outside the range are not touched.
	 */
	static void AddOffset(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, TFunctionRef<double(FFrameNumber)> Offset)
	{
		// Sample first: replacing keys changes what the channel evaluates to.
		TArray<TPair<FFrameNumber, float>> NewKeys;
		for (FFrameNumber Time = From; Time < To; Time += Step)
		{
			NewKeys.Emplace(Time, float(Sample(Channel, Time) + Offset(Time)));
		}
		NewKeys.Emplace(To, float(Sample(Channel, To) + Offset(To)));

		TMovieSceneChannelData<FMovieSceneFloatValue> Data = Channel->GetData();
		for (int32 Index = Data.GetTimes().Num() - 1; Index >= 0; --Index)
		{
			const FFrameNumber Time = Data.GetTimes()[Index];
			if (Time >= From && Time <= To)
			{
				Data.RemoveKey(Index);
			}
		}
		for (const TPair<FFrameNumber, float>& Key : NewKeys)
		{
			Channel->AddCubicKey(Key.Key, Key.Value);
		}
		Channel->AutoSetTangents();
	}

	/**
	 * Value of every animated channel at a moment and one frame on, so a later change can be blended to match.
	 * Stored by control name, because baking an animation can replace the channels themselves.
	 */
	struct FSnapshot
	{
		/** Per control: three location, three rotation, then the other channels. X is the value, Y the next one. */
		TMap<FName, TArray<TOptional<FVector2D>>> Values;

		static FSnapshot Take(const TMap<FName, FControlChannels>& Controls, FFrameNumber Time, FFrameNumber NextTime)
		{
			FSnapshot Result;
			for (const TPair<FName, FControlChannels>& Pair : Controls)
			{
				TArray<TOptional<FVector2D>>& Out = Result.Values.Add(Pair.Key);
				auto Add = [&](const FMovieSceneFloatChannel* Channel)
				{
					Out.Add(IsAnimated(Channel) ? TOptional<FVector2D>(FVector2D(Sample(Channel, Time), Sample(Channel, NextTime))) : TOptional<FVector2D>());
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

	/** The rig the tools act on: the selected one, or the only one in the sequence. */
	static bool FindRig(TatoolsPrivate::FRigInfo& OutRig, UMovieSceneSection*& OutSection, FString& OutMessage)
	{
		const TArray<TatoolsPrivate::FRigInfo> Rigs = TatoolsPrivate::GetRigs();
		if (Rigs.Num() == 0)
		{
			OutMessage = TEXT("Open a Level Sequence with a Control Rig track first.");
			return false;
		}
		if (!TatoolsPrivate::GetSelectedRig(Rigs, OutRig))
		{
			if (Rigs.Num() > 1)
			{
				OutMessage = TEXT("There are several rigs in this sequence. Select the character you want to change.");
				return false;
			}
			OutRig = Rigs[0];
		}
		UMovieSceneControlRigParameterTrack* Track = OutRig.Track.Get();
		OutSection = Track ? Track->GetSectionToKey() : nullptr;
		if (!OutSection && Track && Track->GetAllSections().Num() > 0)
		{
			OutSection = Track->GetAllSections()[0];
		}
		if (!OutSection)
		{
			OutMessage = TEXT("The Control Rig track has no section to key.");
			return false;
		}
		if (OutSection->IsReadOnly() || OutSection->IsLocked())
		{
			OutMessage = TEXT("The Control Rig section is locked.");
			return false;
		}
		return true;
	}

	/** One display frame in ticks. */
	static FFrameNumber GetStep(const ISequencer& Sequencer)
	{
		const FFrameNumber Step = FFrameRate::TransformTime(FFrameTime(1), Sequencer.GetFocusedDisplayRate(), Sequencer.GetFocusedTickResolution()).RoundToFrame();
		return FMath::Max(Step, FFrameNumber(1));
	}
}

UAnimSequence* UTatoolsLoopLibrary::MakeLoopingAnimSequence(UAnimSequence* Source, const FTatoolsLoopSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	const IAnimationDataModel* SourceModel = Source ? Source->GetDataModel() : nullptr;
	if (!SourceModel)
	{
		OutMessage = TEXT("Pick an Anim Sequence first.");
		return nullptr;
	}
	if (SourceModel->GetNumberOfKeys() < 4)
	{
		OutMessage = TEXT("The clip is too short to loop.");
		return nullptr;
	}

	// Look for the range before making a copy, so a failed search leaves nothing behind.
	const double FramesPerSecond = SourceModel->GetFrameRate().AsDecimal();
	FLoopRange Range;
	if (Settings.bFindBestRange)
	{
		TArray<FName> Names;
		SourceModel->GetBoneTrackNames(Names);
		TMap<FName, TArray<FTransform>> Tracks;
		for (const FName& Name : Names)
		{
			SourceModel->GetBoneTrackTransforms(Name, Tracks.Add(Name));
		}
		const int32 NumKeys = SourceModel->GetNumberOfKeys();
		// The search compares every pair of frames. Past this many it would look like a hang.
		if (NumKeys > 6000)
		{
			OutMessage = TEXT("The clip has more than 6000 frames. Trim it to the part you want, then find the loop in that.");
			return nullptr;
		}
		Range = FindBestLoop(GetPoseFeatures(Source, Tracks, NumKeys), FMath::RoundToInt32(Settings.MinLoopSeconds * FramesPerSecond), NumKeys - 1);
		if (!Range.IsValid())
		{
			OutMessage = TEXT("No loop found. Try a shorter minimum length, or turn off Find Best Range.");
			return nullptr;
		}
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	FString PackageName, AssetName;
	AssetTools.CreateUniqueAssetName(Source->GetOutermost()->GetName(), TEXT("_Loop"), PackageName, AssetName);
	UAnimSequence* Result = Cast<UAnimSequence>(AssetTools.DuplicateAsset(AssetName, FPackageName::GetLongPackagePath(PackageName), Source));
	if (!Result)
	{
		OutMessage = TEXT("Could not make a copy of the clip.");
		return nullptr;
	}

	IAnimationDataController& Controller = Result->GetController();
	const IAnimationDataModel* Model = Result->GetDataModel();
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
		for (const FTransform& Key : Keys)
		{
			const FQuat Rotation = Key.GetRotation();
			Positions.Add(Key.GetLocation());
			Scales.Add(Key.GetScale3D());
			Rotations.push_back({ Rotation.X, Rotation.Y, Rotation.Z, Rotation.W });
		}

		LoopVectors(Positions, Options, Name == TravelBone, Settings.Travel);
		LoopVectors(Scales, Options, false, Settings.Travel);
		MakeLoop(Rotations, Options);

		TArray<FQuat> NewRotations;
		for (const FQuat4& Rotation : Rotations)
		{
			NewRotations.Add(FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W).GetNormalized());
		}
		Controller.SetBoneTrackKeys(Name, Positions, NewRotations, Scales, false);
	}

	Controller.CloseBracket(false);
	Result->bLoop = true;
	Result->MarkPackageDirty();

	OutMessage = FString::Printf(TEXT("Made %s (%.2f s)."), *Result->GetName(), Result->GetPlayLength());
	if (Range.IsValid())
	{
		OutMessage += FString::Printf(TEXT(" Used frames %d to %d of the original."), Range.First, Range.Last);
		if (Range.Mismatch > 3.0)
		{
			OutMessage += TEXT(" The best match was not close, so check the blend for sliding feet.");
		}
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
		OutMessage = OutMessage.IsEmpty() ? FString(TEXT("Open a Level Sequence first.")) : OutMessage;
		return false;
	}

	TRange<FFrameNumber> Range = Sequencer->GetSelectionRange();
	if (Range.IsEmpty() || !Range.HasLowerBound() || !Range.HasUpperBound())
	{
		Range = Sequencer->GetFocusedMovieSceneSequence()->GetMovieScene()->GetPlaybackRange();
	}
	const FFrameNumber Step = GetStep(*Sequencer);
	const FFrameNumber First = Range.GetLowerBoundValue();
	const int32 NumFrames = (Range.GetUpperBoundValue() - First).Value / Step.Value;
	if (NumFrames < 4)
	{
		OutMessage = TEXT("The range is too short to loop. Set a selection range in Sequencer (I and O keys).");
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
		if (const FControlChannels* Control = AllControls.Find(Name))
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
		const bool bTravels = Settings.TravelNames.Contains(Pair.Key)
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
		OutMessage = Selected.Num() > 0 ? TEXT("The selected controls have no keys.") : TEXT("The rig has no keys to loop.");
		return false;
	}
	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	OutMessage = FString::Printf(TEXT("%s now loops over %d frames (%s)."), *Rig.GetLabel(), NumFrames,
		Selected.Num() > 0 ? *FString::Printf(TEXT("%d selected controls"), Selected.Num()) : TEXT("all controls"));
	return true;
}

namespace TatoolsLoop
{
	/**
	 * Retargets through Python. The C++ batch function changed its parameters between 5.6 and 5.8, while the
	 * Python call has taken these same arguments in all of them.
	 */
	static UAnimSequence* Retarget(UAnimSequence* Clip, USkeletalMesh* SourceMesh, USkeletalMesh* TargetMesh, UObject* Retargeter, FString& OutMessage)
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (!Python || !Python->IsPythonAvailable())
		{
			OutMessage = TEXT("Turn on the Python Editor Script Plugin to retarget from here.");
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
		OutMessage = TEXT("Retargeting failed. The Output Log has the details.");
		return nullptr;
	}
}

bool UTatoolsLoopLibrary::InsertAnimation(UAnimSequence* Clip, const FTatoolsInsertSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	if (!Clip)
	{
		OutMessage = TEXT("Pick an Anim Sequence first.");
		return false;
	}
	const TSharedPtr<ISequencer> Sequencer = TatoolsPrivate::GetActiveSequencer();
	TatoolsPrivate::FRigInfo Rig;
	UMovieSceneSection* Section = nullptr;
	if (!Sequencer.IsValid() || !FindRig(Rig, Section, OutMessage))
	{
		OutMessage = OutMessage.IsEmpty() ? FString(TEXT("Open a Level Sequence first.")) : OutMessage;
		return false;
	}
	USkeletalMeshComponent* MeshComponent = Rig.Mesh.Get();
	USkeletalMesh* Mesh = MeshComponent ? MeshComponent->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh || !Mesh->GetSkeleton())
	{
		OutMessage = TEXT("The rig is not bound to a character with a skeletal mesh.");
		return false;
	}

	const USkeleton* ClipSkeleton = Clip->GetSkeleton();
	if (ClipSkeleton != Mesh->GetSkeleton() && !(ClipSkeleton && Mesh->GetSkeleton()->IsCompatibleForEditor(ClipSkeleton)))
	{
		UIKRetargeter* Retargeter = Settings.Retargeter.LoadSynchronous();
		if (!Retargeter)
		{
			OutMessage = FString::Printf(TEXT("%s is for the skeleton %s, but the character uses %s. Pick an IK Retargeter and try again."),
				*Clip->GetName(), *GetNameSafe(ClipSkeleton), *Mesh->GetSkeleton()->GetName());
			return false;
		}
		USkeletalMesh* SourceMesh = Clip->GetPreviewMesh();
		if (!SourceMesh && ClipSkeleton)
		{
			SourceMesh = ClipSkeleton->GetPreviewMesh();
		}
		if (!SourceMesh)
		{
			OutMessage = FString::Printf(TEXT("Set a preview mesh on %s so Tatools knows which character it was made on."), *Clip->GetName());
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
	// Snap to a whole display frame, or every baked key would sit between frames.
	const FFrameNumber Playhead = Sequencer->GetLocalTime().Time.RoundToFrame();
	const FFrameNumber Start = FFrameNumber(FMath::RoundToInt32(double(Playhead.Value) / Step.Value) * Step.Value);
	const int32 NumFrames = FMath::RoundToInt32(TickResolution.AsFrameNumber(Clip->GetPlayLength()).Value / double(Step.Value));
	const FFrameNumber End = Start + Frames(Step, NumFrames);
	if (NumFrames < 2)
	{
		OutMessage = TEXT("The clip is too short.");
		return false;
	}

	const FScopedTransaction Transaction(LOCTEXT("InsertAnimation", "Insert Animation On Rig"));
	Section->SetFlags(RF_Transactional);
	Section->Modify();

	// Remember how the old animation enters and leaves the range the clip will replace.
	TMap<FName, FControlChannels> Controls = GetControlChannels(Section, TSet<FName>());
	const FSnapshot Before = FSnapshot::Take(Controls, Start, Start + Step);
	const FSnapshot After = FSnapshot::Take(Controls, End, End - Step);
	bool bKeysBefore = false, bKeysAfter = false;
	for (const FMovieSceneFloatChannel* Channel : Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>())
	{
		for (const FFrameNumber Time : Channel->GetData().GetTimes())
		{
			bKeysBefore |= Time < Start;
			bKeysAfter |= Time > End;
		}
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS // Replaced by ...WithRange in newer engines; this one exists in all we support.
	const bool bLoaded = UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSection(Section, Clip, MeshComponent, Start,
		EMovieSceneTimeUnit::TickResolution, Settings.bReduceKeys, Settings.KeyTolerance, EMovieSceneKeyInterpolation::SmartAuto, true);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	if (!bLoaded)
	{
		OutMessage = TEXT("Unreal could not bake the clip onto this rig. The rig needs a Backwards Solve.");
		return false;
	}

	const int32 BlendFrames = FMath::Min(FMath::RoundToInt32(Settings.BlendSeconds * Sequencer->GetFocusedDisplayRate().AsDecimal()), NumFrames / 2);
	Controls = GetControlChannels(Section, TSet<FName>()); // Baking can rebuild the channels.
	if (BlendFrames > 0 && bKeysBefore)
	{
		BlendSeam(Controls, Before, Start, 1, Step, BlendFrames);
	}
	if (BlendFrames > 0 && bKeysAfter)
	{
		BlendSeam(Controls, After, End, -1, Step, BlendFrames);
	}

	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	OutMessage = FString::Printf(TEXT("Put %s on %s: %d frames from the playhead%s."), *Clip->GetName(), *Rig.GetLabel(), NumFrames,
		BlendFrames > 0 && (bKeysBefore || bKeysAfter) ? TEXT(", blended with the keys around it") : TEXT(""));
	return true;
}

#undef LOCTEXT_NAMESPACE
