// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsPolish.h"
#include "ThreepeatAnimTools.h"

#include "Algo/BinarySearch.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "Misc/Crc.h"
#include "MovieSceneSection.h"
#include "Rigs/RigHierarchy.h"
#include "ScopedTransaction.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"

#define LOCTEXT_NAMESPACE "TatoolsPolish"

namespace TatoolsLoop
{
	/** The bones of the rig from the hips outwards, in the pose the rig was built in. */
	struct FBodyMap
	{
		struct FBone
		{
			FRigElementKey Key;
			int32 Parent = INDEX_NONE;
			FVector Place = FVector::ZeroVector;
			/** Along the bones, from the hips. Centimeters. */
			double FromHips = 0.0;
			bool bLeg = false;
		};
		/** The hips come first, and every parent comes before its children. */
		TArray<FBone> Bones;
		double Longest = 0.0;

		FBodyMap(URigHierarchy& Hierarchy, const TArray<FName>& FootControls)
		{
			TMap<FRigElementKey, TArray<FRigElementKey>> Children;
			const TArray<FRigElementKey> All = Hierarchy.GetAllKeys(true, ERigElementType::Bone);
			for (const FRigElementKey& Key : All)
			{
				Children.FindOrAdd(Hierarchy.GetFirstParent(Key)).Add(Key);
			}
			const FRigElementKey* Hips = All.FindByPredicate([](const FRigElementKey& Key)
			{
				const FName Name = TatoolsPrivate::WithoutModule(Key.Name);
				return Name == TEXT("pelvis") || Name == TEXT("hips");
			});
			if (!Hips)
			{
				// Rigs with other names: the first bone where the body branches into a spine and legs.
				Hips = All.FindByPredicate([&Children](const FRigElementKey& Key)
				{
					const TArray<FRigElementKey>* Own = Children.Find(Key);
					return Own && Own->Num() >= 3;
				});
			}
			if (!Hips)
			{
				Hips = All.Num() > 0 ? &All[0] : nullptr;
			}
			if (!Hips)
			{
				return;
			}
			Bones.Add({ *Hips, INDEX_NONE, Hierarchy.GetInitialGlobalTransform(*Hips).GetLocation() });
			for (int32 Index = 0; Index < Bones.Num(); ++Index)
			{
				const FBone Bone = Bones[Index];
				if (const TArray<FRigElementKey>* Own = Children.Find(Bone.Key))
				{
					for (const FRigElementKey& Child : *Own)
					{
						const FVector Place = Hierarchy.GetInitialGlobalTransform(Child).GetLocation();
						Bones.Add({ Child, Index, Place, Bone.FromHips + FVector::Dist(Place, Bone.Place) });
						Longest = FMath::Max(Longest, Bones.Last().FromHips);
					}
				}
			}
			for (const FRigElementKey& Key : Hierarchy.GetAllKeys(false, ERigElementType::Control))
			{
				if (FootControls.Contains(Key.Name) || FootControls.Contains(TatoolsPrivate::WithoutModule(Key.Name)))
				{
					double Distance = 0.0;
					int32 Bone = FindNearest(Hierarchy, Key, Distance);
					// A foot far away from every bone would mark the spine or an arm as a leg. The hips are never one.
					while (Distance <= 0.1 * Longest && Bone > 0)
					{
						Bones[Bone].bLeg = true;
						Bone = Bones[Bone].Parent;
					}
				}
			}
			for (FBone& Bone : Bones)
			{
				Bone.bLeg |= Bone.Parent != INDEX_NONE && Bones[Bone.Parent].bLeg;
			}
		}

		int32 FindNearest(URigHierarchy& Hierarchy, const FRigElementKey& Control, double& OutDistance) const
		{
			const FVector Place = Hierarchy.GetInitialGlobalTransform(Control).GetLocation();
			int32 Best = INDEX_NONE;
			OutDistance = UE_BIG_NUMBER;
			for (int32 Index = 0; Index < Bones.Num(); ++Index)
			{
				// Twist bones often sit on the same spot as the limb. The one that comes first is the limb.
				const double Distance = FVector::Dist(Bones[Index].Place, Place);
				if (Distance < OutDistance - 0.1)
				{
					OutDistance = Distance;
					Best = Index;
				}
			}
			return Best;
		}
	};

	/** The slope of a curve on one side of a time, in value per tick, as tangents are stored. */
	static double GetSlope(const FMovieSceneFloatChannel& Channel, FFrameNumber Time, int32 Ticks)
	{
		const double A = Sample(&Channel, Time), B = Sample(&Channel, Time + FFrameNumber(Ticks)), C = Sample(&Channel, Time + FFrameNumber(2 * Ticks));
		return (-3.0 * A + 4.0 * B - C) / (2.0 * Ticks);
	}

	bool FPolishSession::Begin(const TArray<FName>& FootControls, FString& OutMessage)
	{
		*this = FPolishSession();

		const TSharedPtr<ISequencer> Sequencer = TatoolsPrivate::GetActiveSequencer();
		TatoolsPrivate::FRigInfo RigInfo;
		UMovieSceneSection* FoundSection = nullptr;
		if (!Sequencer.IsValid() || !FindRig(RigInfo, FoundSection, OutMessage))
		{
			OutMessage = OutMessage.IsEmpty() ? LOCTEXT("MsgOpenFirst", "Open a Level Sequence first.").ToString() : OutMessage;
			return false;
		}
		FFrameNumber First;
		int32 NumFrames = 0;
		if (!GetRange(*Sequencer, 6, First, NumFrames))
		{
			OutMessage = LOCTEXT("MsgTooShort", "The range is too short. Set a selection range in Sequencer (I and O keys).").ToString();
			return false;
		}
		Step = GetStep(*Sequencer);
		FramesPerSecond = Sequencer->GetFocusedDisplayRate().AsDecimal();
		for (int32 Index = 0; Index <= NumFrames; ++Index)
		{
			Times.Add(First + Frames(Step, Index));
		}
		const FFrameNumber Last = Times.Last();

		UControlRig* Rig = RigInfo.Rig.Get();
		URigHierarchy* Hierarchy = Rig->GetHierarchy();
		ULevelSequence* LevelSequence = FoundSection->GetTypedOuter<ULevelSequence>();
		UMovieSceneControlRigParameterSection* RigSection = Cast<UMovieSceneControlRigParameterSection>(FoundSection);
		const TSet<FName> Only(Rig->CurrentControlSelection());
		const TSet<FName> Carriers = GetFootCarriers(*Hierarchy, FootControls);
		const FBodyMap Body(*Hierarchy, FootControls);

		int32 NumStepped = 0, NumLegs = 0;
		TArray<FText> ChangesSpace, SpinsAround;
		TMap<int32, TArray<FTransform>> PivotPaths;
		for (const TPair<FName, FControlChannels>& Pair : GetControlChannels(FoundSection, Only))
		{
			FControl Control;
			Control.Name = Pair.Key;
			std::vector<int> KeyFrames = { 0, NumFrames };
			bool bVaries = false, bStepped = false;
			for (int32 Axis = 0; Axis < 6; ++Axis)
			{
				const FMovieSceneFloatChannel* Channel = Axis < 3 ? Pair.Value.Location[Axis] : Pair.Value.Rotation[Axis - 3];
				std::vector<double>& Values = Control.Path.Axis[Axis];
				for (const FFrameNumber Time : Times)
				{
					Values.push_back(Sample(Channel, Time));
					bVaries |= std::fabs(Values.back() - Values[0]) > 1e-3;
				}
				if (!IsAnimated(Channel))
				{
					continue;
				}
				Control.Original[Axis] = *Channel;
				Control.bCanChange[Axis] = true;
				const TArrayView<const FFrameNumber> KeyTimes = Channel->GetData().GetTimes();
				for (int32 Index = 0; Index < KeyTimes.Num(); ++Index)
				{
					if (KeyTimes[Index] >= First && KeyTimes[Index] <= Last)
					{
						KeyFrames.push_back(FMath::RoundToInt32(double((KeyTimes[Index] - First).Value) / Step.Value));
					}
					// From the key that leads into the range up to the last one that leads to another key.
					bStepped |= Index + 1 < KeyTimes.Num() && KeyTimes[Index + 1] > First && KeyTimes[Index] < Last
						&& Channel->GetData().GetValues()[Index].InterpMode == RCIM_Constant;
				}
			}
			if (!bVaries)
			{
				continue;
			}

			const FRigElementKey Key(Pair.Key, ERigElementType::Control);
			double Distance = 0.0;
			const int32 Bone = Body.FindNearest(*Hierarchy, Key, Distance);
			// Controls far from the body, such as a face board or a camera, have no place in the chain. Lip sync must not trail.
			if (Bone == INDEX_NONE || (Only.Num() == 0 && Distance > 0.1 * FMath::Max(Body.Longest, 1.0) && !Carriers.Contains(Pair.Key)))
			{
				continue;
			}
			if (Carriers.Contains(Pair.Key) || Body.Bones[Bone].bLeg)
			{
				++NumLegs; // Any of these changes would make a planted foot slide.
				continue;
			}
			if (bStepped)
			{
				++NumStepped;
				continue;
			}
			const FSpaceControlNameAndChannel* Space = RigSection ? RigSection->GetSpaceChannel(Pair.Key) : nullptr;
			if (Space && Space->SpaceCurve.GetNumKeys() > 1)
			{
				ChangesSpace.Add(FText::FromName(Pair.Key));
				continue;
			}

			// Where the written angles jump by a turn, the keys in between cannot be bent.
			bool bSpins = false;
			for (size_t Index = 1; Index < Control.Path.Axis[3].size(); ++Index)
			{
				std::vector<double>* Turn = &Control.Path.Axis[3];
				const FVec3 Now = { Turn[0][Index], Turn[1][Index], Turn[2][Index] };
				const FVec3 Near = NearestEuler(Now, { Turn[0][Index - 1], Turn[1][Index - 1], Turn[2][Index - 1] });
				bSpins |= std::fabs(Now.X - Near.X) + std::fabs(Now.Y - Near.Y) + std::fabs(Now.Z - Near.Z) > 1.0;
				Turn[0][Index] = Near.X;
				Turn[1][Index] = Near.Y;
				Turn[2][Index] = Near.Z;
			}
			if (bSpins)
			{
				SpinsAround.Add(FText::FromName(Pair.Key));
				Control.bCanChange[3] = Control.bCanChange[4] = Control.bCanChange[5] = false;
			}

			// With only a few keys, the keys are the poses. With one on nearly every frame, look at the motion itself.
			std::sort(KeyFrames.begin(), KeyFrames.end());
			KeyFrames.erase(std::unique(KeyFrames.begin(), KeyFrames.end()), KeyFrames.end());
			Control.Moves = FindMoves(Control.Path, int32(KeyFrames.size()) <= NumFrames / 3 + 2 ? KeyFrames : FindTurningFrames(Control.Path, FramesPerSecond));
			Control.Reach = Body.Bones[Bone].FromHips / FMath::Max(Body.Longest, 1.0);

			const bool bTravels = Control.Moves.size() > 0 && std::any_of(Control.Moves.begin(), Control.Moves.end(), [&Control](const FPolishMove& Move) { return GetLocationDistance(Control.Path, Move) > 2.0; });
			if (bTravels)
			{
				const TArray<FTransform> World = UControlRigSequencerEditorLibrary::GetControlRigWorldTransforms(LevelSequence, Rig, Pair.Key, Times, EMovieSceneTimeUnit::TickResolution);
				// A hand turns around the shoulder, two bones up. The spine and the hips have no such joint.
				const int32 Elbow = Body.Bones[Bone].Parent;
				const int32 Shoulder = Elbow > 0 ? Body.Bones[Elbow].Parent : INDEX_NONE;
				const TArray<FTransform>* ShoulderPath = nullptr;
				// An elbow target or a prop is near a bone, not on it. It does not hang on that joint.
				if (Shoulder > 0 && Distance < 5.0 && RigInfo.Mesh.IsValid())
				{
					ShoulderPath = PivotPaths.Find(Shoulder);
					if (!ShoulderPath)
					{
						ShoulderPath = &PivotPaths.Add(Shoulder, UControlRigSequencerEditorLibrary::GetSkeletalMeshComponentWorldTransforms(LevelSequence, RigInfo.Mesh.Get(), Times, EMovieSceneTimeUnit::TickResolution, TatoolsPrivate::WithoutModule(Body.Bones[Shoulder].Key.Name)));
					}
				}
				for (int32 Index = 0; World.Num() == Times.Num() && Index < Times.Num(); ++Index)
				{
					const std::vector<double>* Axis = Control.Path.Axis;
					const size_t At = size_t(Index);
					const FTransform Local(FRotator(Axis[4][At], Axis[5][At], Axis[3][At]), FVector(Axis[0][At], Axis[1][At], Axis[2][At]));
					const FTransform Parent = Local.Inverse() * World[Index];
					const FVector Up = Parent.InverseTransformVector(FVector::UpVector).GetSafeNormal();
					Control.Up.push_back({ Up.X, Up.Y, Up.Z });
					if (ShoulderPath && ShoulderPath->Num() == Times.Num())
					{
						const FVector Pivot = Parent.InverseTransformPosition((*ShoulderPath)[Index].GetLocation());
						Control.Pivot.push_back({ Pivot.X, Pivot.Y, Pivot.Z });
					}
				}
			}
			Controls.Add(MoveTemp(Control));
		}

		if (Controls.Num() == 0)
		{
			OutMessage = (NumStepped > 0 ? LOCTEXT("MsgStillStepped", "The keys are still stepped. Run Blocking to spline first, or set them to Cubic.")
				: NumLegs > 0 ? LOCTEXT("MsgOnlyLegs", "Only the legs, or the controls that carry them, move here. Those are left alone so that the feet do not slide.")
				: Only.Num() > 0 ? LOCTEXT("MsgSelectedStill", "The selected controls do not move in this range.")
				: LOCTEXT("MsgNothingMoves", "Nothing moves in this range.")).ToString();
			return false;
		}
		Section = FoundSection;
		WrittenHash = HashKeys();

		TArray<FText> Lines;
		Lines.Add(FText::Format(LOCTEXT("MsgWorkingOn", "{0}, {1} frames, {2} {2}|plural(one=control,other=controls) that {2}|plural(one=moves,other=move){3}."),
			FText::FromString(RigInfo.GetLabel()), FText::AsNumber(NumFrames), FText::AsNumber(Controls.Num()),
			Only.Num() > 0 ? LOCTEXT("MsgOfSelected", " in your selection") : FText::GetEmpty()));
		if (NumLegs > 0)
		{
			Lines.Add(LOCTEXT("MsgLegsLeft", "The legs, and what carries them, stay as they are so that the feet do not slide."));
		}
		if (Carriers.Num() == 0)
		{
			Lines.Add(LOCTEXT("MsgNoFeet", "This rig has none of the foot controls it looked for, so planted feet may slide. Fill in the names of your foot controls."));
		}
		if (NumStepped > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgSteppedLeft", "Left out {0} {0}|plural(one=control,other=controls) with stepped keys."), FText::AsNumber(NumStepped)));
		}
		const FText Comma = FText::AsCultureInvariant(TEXT(", "));
		if (ChangesSpace.Num() > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgSpaceLeft", "Left out, because they change space: {0}."), FText::Join(Comma, ChangesSpace)));
		}
		if (SpinsAround.Num() > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("MsgSpinLeft", "The rotation of these jumps by a full turn and stays as it is: {0}."), FText::Join(Comma, SpinsAround)));
		}
		Summary = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines);
		return true;
	}

	void FPolishSession::Compute(const FTatoolsPolishSettings& Settings)
	{
		Report = FPolishReport();
		// Per frame where something leaves: how many controls have a hold there, less how many do not.
		TMap<int32, int32> HoldsByStart;
		for (FControl& Control : Controls)
		{
			Control.Result = Control.Path;
			for (const FPolishMove& Move : Control.Moves)
			{
				HoldsByStart.FindOrAdd(Move.Start) += CanAnticipate(Move) ? 1 : -1;
				AddAnticipation(Control.Result, Control.Path, Move, Settings.Anticipation, Settings.AnticipationTime * FramesPerSecond);

				if (Settings.Arcs <= 0.f || Control.Up.empty() || GetLocationDistance(Control.Path, Move) <= 2.0)
				{
					continue;
				}
				double Size = 0.0;
				if (Settings.ArcDirection == ETatoolsArcDirection::AroundShoulder)
				{
					Size = Control.Pivot.empty() ? 0.0 : AddSwing(Control.Result, Control.Path, Move, Control.Pivot, Settings.Arcs);
				}
				else
				{
					std::vector<FVec3> Way = Control.Up;
					if (Settings.ArcDirection == ETatoolsArcDirection::Down)
					{
						for (FVec3& Direction : Way)
						{
							Direction = { -Direction.X, -Direction.Y, -Direction.Z };
						}
					}
					Size = AddBow(Control.Result, Control.Path, Move, Way, Settings.Arcs);
				}
				if (Size > 0.1)
				{
					++Report.NumArcs;
					UE_LOG(LogTatools, Verbose, TEXT("Arc: %s bends %.1f cm between frames %d and %d of the range."), *Control.Name.ToString(), Size, Move.Start, Move.End);
				}
				Report.LargestArc = FMath::Max(Report.LargestArc, Size);
			}
			const double Delay = Settings.Overlap * FramesPerSecond * Control.Reach;
			if (Delay >= 0.1)
			{
				for (std::vector<double>& Axis : Control.Result.Axis)
				{
					AddDrag(Axis, Delay, Settings.FollowThrough);
				}
				++Report.NumTrailing;
			}
		}
		// A finger that happens to be still does not make it a move with a wind-up when the body has none.
		for (const TPair<int32, int32>& Move : HoldsByStart)
		{
			++(Move.Value >= 0 ? Report.NumWindUps : Report.NumWithoutHold);
		}
	}

	bool FPolishSession::Apply(const FTatoolsPolishSettings& Settings)
	{
		if (!Section.IsValid())
		{
			return false;
		}
		Compute(Settings);
		for (const FControl& Control : Controls)
		{
			bool bChanged = false;
			for (int32 Axis = 0; Axis < 6; ++Axis)
			{
				for (size_t Index = 0; Control.bCanChange[Axis] && Index < Control.Path.Axis[Axis].size(); ++Index)
				{
					bChanged |= std::fabs(Control.Result.Axis[Axis][Index] - Control.Path.Axis[Axis][Index]) > 1e-3;
				}
			}
			Report.NumControls += bChanged ? 1 : 0;
		}
		if (Report.NumControls == 0 && !TransactionId.IsValid())
		{
			return false;
		}
		Write(false);
		return Report.NumControls > 0;
	}

	void FPolishSession::ShowOriginal()
	{
		if (Section.IsValid() && TransactionId.IsValid())
		{
			Write(true);
		}
	}

	void FPolishSession::Cancel()
	{
		if (Section.IsValid() && TransactionId.IsValid() && GEditor && GEditor->Trans)
		{
			if (GEditor->Trans->GetUndoContext(false).TransactionId == TransactionId)
			{
				GEditor->UndoTransaction(false);
			}
			else
			{
				const FScopedTransaction Transaction(LOCTEXT("CancelPolish", "Cancel Anticipation, Arcs and Overlap"));
				Section->Modify();
				Write(true);
			}
		}
		*this = FPolishSession();
	}

	bool FPolishSession::IsCurrent() const
	{
		return Section.IsValid() && HashKeys() == WrittenHash;
	}

	uint32 FPolishSession::HashKeys() const
	{
		uint32 Hash = 0;
		TSet<FName> Names;
		for (const FControl& Control : Controls)
		{
			Names.Add(Control.Name);
		}
		const TMap<FName, FControlChannels> Channels = GetControlChannels(Section.Get(), Names);
		for (const FControl& Control : Controls)
		{
			const FControlChannels* Found = Channels.Find(Control.Name);
			for (int32 Axis = 0; Found && Axis < 6; ++Axis)
			{
				if (const FMovieSceneFloatChannel* Channel = Axis < 3 ? Found->Location[Axis] : Found->Rotation[Axis - 3])
				{
					const TArrayView<const FFrameNumber> KeyTimes = Channel->GetData().GetTimes();
					const TArrayView<const FMovieSceneFloatValue> Values = Channel->GetData().GetValues();
					for (int32 Index = 0; Index < KeyTimes.Num(); ++Index)
					{
						Hash = FCrc::MemCrc32(&KeyTimes[Index].Value, sizeof(int32), Hash);
						Hash = FCrc::MemCrc32(&Values[Index].Value, sizeof(float), Hash);
					}
				}
			}
		}
		return Hash;
	}

	void FPolishSession::Write(bool bOriginal)
	{
		TOptional<FScopedTransaction> Transaction;
		if (!TransactionId.IsValid())
		{
			Transaction.Emplace(LOCTEXT("Polish", "Anticipation, Arcs and Overlap"));
			Section->SetFlags(RF_Transactional);
			Section->Modify();
		}
		TSet<FName> Names;
		for (const FControl& Control : Controls)
		{
			Names.Add(Control.Name);
		}
		// Undo and changes to the track can move the curves in memory, so look them up each time.
		const TMap<FName, FControlChannels> Channels = GetControlChannels(Section.Get(), Names);
		for (const FControl& Control : Controls)
		{
			const FControlChannels* Found = Channels.Find(Control.Name);
			for (int32 Axis = 0; Found && Axis < 6; ++Axis)
			{
				FMovieSceneFloatChannel* Channel = Axis < 3 ? Found->Location[Axis] : Found->Rotation[Axis - 3];
				if (!Channel || !Control.bCanChange[Axis])
				{
					continue;
				}
				*Channel = Control.Original[Axis];
				if (!bOriginal)
				{
					std::vector<double> Offsets = Control.Result.Axis[Axis];
					for (size_t Index = 0; Index < Offsets.size(); ++Index)
					{
						Offsets[Index] -= Control.Path.Axis[Axis][Index];
					}
					WriteChannel(*Channel, Control.Original[Axis], Offsets);
				}
			}
		}
		Section->MarkAsChanged();
		if (const TSharedPtr<ISequencer> Sequencer = TatoolsPrivate::GetActiveSequencer())
		{
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
		}
		WrittenHash = HashKeys();
		if (Transaction.IsSet())
		{
			// Without an undo step of our own, the last one belongs to something else, and Cancel must not undo that.
			const bool bRecorded = Transaction->IsOutstanding();
			Transaction.Reset();
			TransactionId = bRecorded && GEditor && GEditor->Trans ? GEditor->Trans->GetUndoContext(false).TransactionId : FGuid::NewGuid();
		}
	}

	void FPolishSession::WriteChannel(FMovieSceneFloatChannel& Channel, const FMovieSceneFloatChannel& Original, const std::vector<double>& Offsets) const
	{
		int32 From = 0, To = int32(Offsets.size()) - 1;
		while (From <= To && std::fabs(Offsets[size_t(From)]) < 1e-3)
		{
			++From;
		}
		while (To >= From && std::fabs(Offsets[size_t(To)]) < 1e-3)
		{
			--To;
		}
		if (From > To)
		{
			return;
		}

		// Start and end on keys the animator made where possible, within the range.
		FFrameNumber Start = Times[FMath::Max(From - 1, 0)], End = Times[FMath::Min(To + 1, Times.Num() - 1)];
		const TArrayView<const FFrameNumber> OldTimes = Original.GetData().GetTimes();
		const TArrayView<const FMovieSceneFloatValue> OldValues = Original.GetData().GetValues();
		{
			FFrameNumber Before = Times[0], After = Times.Last();
			for (const FFrameNumber Time : OldTimes)
			{
				Before = Time <= Start ? FMath::Max(Before, Time) : Before;
				After = Time >= End ? FMath::Min(After, Time) : After;
			}
			Start = Before;
			End = After;
		}
		auto Wanted = [&](FFrameNumber Time)
		{
			const double At = double((Time - Times[0]).Value) / Step.Value;
			const int32 Index = FMath::Clamp(FMath::FloorToInt32(At), 0, Times.Num() - 2);
			return Sample(&Original, Time) + FMath::Lerp(Offsets[size_t(Index)], Offsets[size_t(Index) + 1], At - Index);
		};
		auto Put = [&](FFrameNumber Time)
		{
			FMovieSceneFloatValue Key(static_cast<float>(Wanted(Time)));
			Key.InterpMode = RCIM_Cubic;
			// Never swings past a key, also after the animator has moved some.
			Key.TangentMode = RCTM_SmartAuto;
			if (const int32 Old = Time == End ? Algo::BinarySearch(OldTimes, Time) : INDEX_NONE; Old != INDEX_NONE)
			{
				Key.InterpMode = OldValues[Old].InterpMode; // It leads to the keys after the range.
			}
			Channel.GetData().UpdateOrAddKey(Time, Key);
		};

		TArray<FFrameNumber> Keyed = { Start, End };
		for (const FFrameNumber Time : OldTimes)
		{
			if (Time > Start && Time < End)
			{
				Keyed.Add(Time);
			}
		}
		for (const FFrameNumber Time : Keyed)
		{
			Put(Time);
		}
		Keyed.Sort();
		Channel.AutoSetTangents();

		// Add the worst frame of every stretch until the curve, tangents included, is close enough everywhere.
		for (bool bAdded = true; bAdded;)
		{
			TArray<FFrameNumber> Missing;
			for (int32 Stretch = 0; Stretch + 1 < Keyed.Num(); ++Stretch)
			{
				double WorstError = 0.05;
				TOptional<FFrameNumber> Worst;
				const int32 FirstFrame = FMath::Max((Keyed[Stretch] - Times[0]).Value / Step.Value, 0);
				for (int32 Index = FirstFrame; Index < Times.Num() && Times[Index] < Keyed[Stretch + 1]; ++Index)
				{
					const double Error = Times[Index] > Keyed[Stretch] ? FMath::Abs(Sample(&Channel, Times[Index]) - Wanted(Times[Index])) : 0.0;
					if (Error > WorstError)
					{
						WorstError = Error;
						Worst = Times[Index];
					}
				}
				if (Worst.IsSet())
				{
					Missing.Add(*Worst);
				}
			}
			for (const FFrameNumber Time : Missing)
			{
				Put(Time);
			}
			bAdded = Missing.Num() > 0;
			Keyed.Append(Missing);
			Keyed.Sort();
			Channel.AutoSetTangents();
		}

		// Automatic tangents depend on the keys next to them, so the curve outside may have bent too. Put it back.
		const TArrayView<const FFrameNumber> NewTimes = Channel.GetData().GetTimes();
		const TArrayView<FMovieSceneFloatValue> NewValues = Channel.GetData().GetValues();
		for (int32 Index = 0; Index < OldTimes.Num(); ++Index)
		{
			if (OldTimes[Index] < Start || OldTimes[Index] > End)
			{
				const int32 Now = Algo::BinarySearch(NewTimes, OldTimes[Index]);
				if (Now != INDEX_NONE)
				{
					NewValues[Now] = OldValues[Index];
				}
			}
		}
		auto KeepOutside = [&](FFrameNumber Edge, bool bLeaving)
		{
			const int32 Now = Algo::BinarySearch(NewTimes, Edge);
			if (Now == INDEX_NONE || !NewTimes.IsValidIndex(bLeaving ? Now + 1 : Now - 1) || NewValues[Now].InterpMode != RCIM_Cubic)
			{
				return;
			}
			const int32 Ticks = FMath::Max(Step.Value / 8, 1);
			const double Slope = bLeaving ? GetSlope(Original, Edge, Ticks) : GetSlope(Original, Edge, -Ticks);
			FMovieSceneTangentData& Tangent = NewValues[Now].Tangent;
			float& Side = bLeaving ? Tangent.LeaveTangent : Tangent.ArriveTangent;
			if (FMath::Abs(Slope - Side) * Step.Value > 0.01)
			{
				NewValues[Now].TangentMode = RCTM_Break;
				Side = float(Slope);
			}
		};
		KeepOutside(Start, false);
		KeepOutside(End, true);
	}
}

bool UTatoolsLoopLibrary::AddPolish(const FTatoolsPolishSettings& Settings, FString& OutMessage)
{
	using namespace TatoolsLoop;

	FPolishSession Session;
	if (!Session.Begin(Settings.FootControls, OutMessage))
	{
		return false;
	}
	if (!Session.Apply(Settings))
	{
		OutMessage = LOCTEXT("MsgNothingToAdd", "These settings do not change this motion.").ToString();
		return false;
	}
	const FPolishReport& Report = Session.GetReport();
	OutMessage = FText::Format(LOCTEXT("MsgPolished", "Changed {0} {0}|plural(one=control,other=controls).\n{1}"), FText::AsNumber(Report.NumControls), Session.GetSummary()).ToString();
	return true;
}

#undef LOCTEXT_NAMESPACE
