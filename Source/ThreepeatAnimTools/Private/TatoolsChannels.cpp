// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsChannels.h"
#include "TatoolsSequencerUtils.h"

#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "Rigs/RigHierarchy.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"

#define LOCTEXT_NAMESPACE "TatoolsChannels"

namespace TatoolsLoop
{
	TMap<FName, FControlChannels> GetControlChannels(UMovieSceneSection* Section, const TSet<FName>& OnlyControls)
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
			if (OnlyControls.Num() > 0 && !OnlyControls.Contains(Control) && !OnlyControls.Contains(TatoolsPrivate::WithoutModule(Control)))
			{
				continue;
			}
			FControlChannels& Entry = Result.FindOrAdd(Control);
			const int32 Axis = Parts.Num() < 3 ? INDEX_NONE : Parts[2] == TEXT("X") || Parts[2] == TEXT("Roll") ? 0
				: Parts[2] == TEXT("Y") || Parts[2] == TEXT("Pitch") ? 1
				: Parts[2] == TEXT("Z") || Parts[2] == TEXT("Yaw") ? 2 : INDEX_NONE; // Rotation-only controls use the names.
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
				Parts.RemoveAt(0);
				Entry.OtherNames.Add(FString::Join(Parts, TEXT(".")));
			}
		}
		return Result;
	}

	TSet<FName> GetFootCarriers(const URigHierarchy& Hierarchy, const TArray<FName>& FootControls)
	{
		TSet<FName> Result;
		for (const FRigElementKey& Key : Hierarchy.GetAllKeys(false, ERigElementType::Control))
		{
			if (!FootControls.Contains(Key.Name) && !FootControls.Contains(TatoolsPrivate::WithoutModule(Key.Name)))
			{
				continue;
			}
			Result.Add(Key.Name);
			TArray<FRigElementKey> Pending = { Key };
			while (Pending.Num() > 0)
			{
				const FRigElementKey Child = Pending.Pop();
				for (const FRigElementKey& Parent : Hierarchy.GetParents(Child, false))
				{
					// Every space a control could switch to is listed as a parent. Those it does not use have no weight.
					if (!Hierarchy.GetParentWeight(Child, Parent).IsAlmostZero() && !Result.Contains(Parent.Name))
					{
						Result.Add(Parent.Name);
						Pending.Add(Parent);
					}
				}
			}
		}
		return Result;
	}

	FFrameNumber Frames(FFrameNumber Step, int32 Count)
	{
		return FFrameNumber(Step.Value * Count);
	}

	double Sample(const FMovieSceneFloatChannel* Channel, FFrameNumber Time)
	{
		float Value = 0.f;
		if (Channel)
		{
			Channel->Evaluate(FFrameTime(Time), Value);
		}
		return Value;
	}

	bool IsAnimated(const FMovieSceneFloatChannel* Channel)
	{
		return Channel && Channel->GetNumKeys() > 0;
	}

	FVec3 Sample3(FMovieSceneFloatChannel* const (&Channels)[3], FFrameNumber Time)
	{
		return { Sample(Channels[0], Time), Sample(Channels[1], Time), Sample(Channels[2], Time) };
	}

	void AddOffset(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, TFunctionRef<double(FFrameNumber)> Offset)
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

	void RebuildKeys(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, double Tolerance)
	{
		// Sample first: replacing keys changes what the channel evaluates to.
		TArray<FFrameNumber> Times;
		TArray<float> Values;
		for (FFrameNumber Time = From; Time < To; Time += Step)
		{
			Times.Add(Time);
		}
		Times.Add(To);
		for (const FFrameNumber Time : Times)
		{
			Values.Add(float(Sample(Channel, Time)));
		}

		TArray<FKeyHandle> OldKeys;
		Channel->GetKeys(TRange<FFrameNumber>(TRangeBound<FFrameNumber>::Inclusive(From), TRangeBound<FFrameNumber>::Inclusive(To)), nullptr, &OldKeys);
		Channel->DeleteKeys(OldKeys);

		const int32 Last = Times.Num() - 1;
		TArray<int32> Keyed;
		for (int32 Index = 0; Index <= Last; ++Index)
		{
			if (Tolerance < 0.0 || Index == 0 || Index == Last)
			{
				Channel->AddCubicKey(Times[Index], Values[Index]);
				Keyed.Add(Index);
			}
		}
		Channel->AutoSetTangents();

		// Add the worst frame of every stretch until the curve itself, tangents included, is close enough everywhere.
		while (Tolerance >= 0.0)
		{
			TArray<int32> Missing;
			for (int32 Stretch = 0; Stretch + 1 < Keyed.Num(); ++Stretch)
			{
				int32 Worst = INDEX_NONE;
				double WorstError = Tolerance;
				for (int32 Index = Keyed[Stretch] + 1; Index < Keyed[Stretch + 1]; ++Index)
				{
					const double Error = FMath::Abs(Sample(Channel, Times[Index]) - Values[Index]);
					if (Error > WorstError)
					{
						WorstError = Error;
						Worst = Index;
					}
				}
				if (Worst != INDEX_NONE)
				{
					Missing.Add(Worst);
				}
			}
			if (Missing.Num() == 0)
			{
				break;
			}
			for (const int32 Index : Missing)
			{
				Channel->AddCubicKey(Times[Index], Values[Index]);
			}
			Keyed.Append(Missing);
			Keyed.Sort();
			Channel->AutoSetTangents();
		}
	}

	int32 CountKeys(const FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To)
	{
		int32 Count = 0;
		for (const FFrameNumber Time : Channel->GetData().GetTimes())
		{
			Count += Time >= From && Time <= To ? 1 : 0;
		}
		return Count;
	}

	int32 ReduceKeys(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, double Tolerance)
	{
		// Between the first and the last key only, so that no keys are added where the curve just holds its value.
		const TArrayView<const FFrameNumber> Times = Channel->GetData().GetTimes();
		const TArrayView<const FMovieSceneFloatValue> Values = Channel->GetData().GetValues();
		TOptional<FFrameNumber> First, Last;
		for (int32 Index = 0; Index < Times.Num(); ++Index)
		{
			if (Times[Index] >= From && Times[Index] <= To)
			{
				if (Values[Index].InterpMode == RCIM_Constant)
				{
					return 0; // Stepped on purpose.
				}
				First = First.IsSet() ? First : Times[Index];
				Last = Times[Index];
			}
		}
		const int32 NumBefore = CountKeys(Channel, From, To);
		if (NumBefore <= 2)
		{
			return 0;
		}
		// Try it on a copy, so a curve without keys to spare is not touched at all.
		FMovieSceneFloatChannel Reduced = *Channel;
		RebuildKeys(&Reduced, *First, *Last, Step, Tolerance);
		const int32 NumRemoved = NumBefore - CountKeys(&Reduced, From, To);
		if (NumRemoved > 0)
		{
			RebuildKeys(Channel, *First, *Last, Step, Tolerance);
			return NumRemoved;
		}
		return 0;
	}

	bool FindRig(TatoolsPrivate::FRigInfo& OutRig, UMovieSceneSection*& OutSection, FString& OutMessage)
	{
		const TArray<TatoolsPrivate::FRigInfo> Rigs = TatoolsPrivate::GetRigs();
		if (Rigs.Num() == 0)
		{
			OutMessage = LOCTEXT("MsgOpenALevelSequenceWithA", "Open a Level Sequence with a Control Rig track first.").ToString();
			return false;
		}
		if (!TatoolsPrivate::GetSelectedRig(Rigs, OutRig))
		{
			if (Rigs.Num() > 1)
			{
				OutMessage = LOCTEXT("MsgThereAreSeveralRigsInThis", "There are several rigs in this sequence. Select the character you want to change.").ToString();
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
			OutMessage = LOCTEXT("MsgTheControlRigTrackHasNo", "The Control Rig track has no section to key.").ToString();
			return false;
		}
		if (OutSection->IsReadOnly() || OutSection->IsLocked())
		{
			OutMessage = LOCTEXT("MsgTheControlRigSectionIsLocked", "The Control Rig section is locked.").ToString();
			return false;
		}
		return true;
	}

	FFrameNumber GetStep(const ISequencer& Sequencer)
	{
		const FFrameNumber Step = FFrameRate::TransformTime(FFrameTime(1), Sequencer.GetFocusedDisplayRate(), Sequencer.GetFocusedTickResolution()).RoundToFrame();
		return FMath::Max(Step, FFrameNumber(1));
	}

	TMap<FName, FMovieSceneBoolChannel*> GetBoolChannels(UMovieSceneSection* Section, const TSet<FName>& OnlyControls)
	{
		TMap<FName, FMovieSceneBoolChannel*> Result;
		const FMovieSceneChannelProxy& Proxy = Section->GetChannelProxy();
		const TArrayView<FMovieSceneBoolChannel*> Channels = Proxy.GetChannels<FMovieSceneBoolChannel>();
		const TArrayView<const FMovieSceneChannelMetaData> MetaData = Proxy.GetMetaData<FMovieSceneBoolChannel>();
		for (int32 Index = 0; Index < Channels.Num(); ++Index)
		{
			if (Channels[Index] && (OnlyControls.Num() == 0 || OnlyControls.Contains(MetaData[Index].Name)))
			{
				Result.Add(MetaData[Index].Name, Channels[Index]);
			}
		}
		return Result;
	}

	void SetKey(FMovieSceneFloatChannel* Channel, FFrameNumber Time, double Value)
	{
		if (!Channel)
		{
			return;
		}
		TMovieSceneChannelData<FMovieSceneFloatValue> Data = Channel->GetData();
		const int32 Existing = Data.FindKey(Time);
		if (Existing != INDEX_NONE)
		{
			Data.GetValues()[Existing].Value = float(Value);
		}
		else
		{
			Channel->AddCubicKey(Time, float(Value));
		}
		Channel->AutoSetTangents();
	}

	void SetKey(FMovieSceneBoolChannel* Channel, FFrameNumber Time, bool bValue)
	{
		if (Channel)
		{
			Channel->GetData().UpdateOrAddKey(Time, bValue);
		}
	}

	FFrameNumber GetPlayhead(const ISequencer& Sequencer)
	{
		const FFrameNumber Step = GetStep(Sequencer);
		const FFrameNumber Playhead = Sequencer.GetLocalTime().Time.RoundToFrame();
		return FFrameNumber(FMath::RoundToInt32(double(Playhead.Value) / Step.Value) * Step.Value);
	}

	bool GetRange(const ISequencer& Sequencer, int32 MinFrames, FFrameNumber& OutFirst, int32& OutNumFrames)
	{
		TRange<FFrameNumber> Range = Sequencer.GetSelectionRange();
		if (Range.IsEmpty() || !Range.HasLowerBound() || !Range.HasUpperBound())
		{
			Range = Sequencer.GetFocusedMovieSceneSequence()->GetMovieScene()->GetPlaybackRange();
		}
		OutFirst = Range.GetLowerBoundValue();
		OutNumFrames = (Range.GetUpperBoundValue() - OutFirst).Value / GetStep(Sequencer).Value;
		return OutNumFrames >= MinFrames;
	}
}

#undef LOCTEXT_NAMESPACE
