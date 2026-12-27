// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "Core/TatoolsLoopMath.h"
#include "CoreMinimal.h"
#include "Misc/FrameNumber.h"
#include "Templates/Function.h"

class ISequencer;
class UMovieSceneSection;
class URigHierarchy;
struct FMovieSceneBoolChannel;
struct FMovieSceneFloatChannel;

namespace TatoolsPrivate
{
	struct FRigInfo;
}

/** Reading and writing the keys of a Control Rig section. */
namespace TatoolsLoop
{
	using namespace TatoolsCore;

	/** The nine float channels of one transform control. Missing ones are null. */
	struct FControlChannels
	{
		FMovieSceneFloatChannel* Location[3] = {};
		FMovieSceneFloatChannel* Rotation[3] = {};
		/** Scale and plain float controls. */
		TArray<FMovieSceneFloatChannel*> Other;
		/** What each entry of Other is: "Scale.X", or empty for a plain float control. */
		TArray<FString> OtherNames;
	};

	/** Groups the section's channels by control. Channel names look like "hand_l_ik_ctrl.Location.X". */
	TMap<FName, FControlChannels> GetControlChannels(UMovieSceneSection* Section, const TSet<FName>& OnlyControls);

	/** The on/off controls, such as IK/FK switches. */
	TMap<FName, FMovieSceneBoolChannel*> GetBoolChannels(UMovieSceneSection* Section, const TSet<FName>& OnlyControls);

	/** The foot controls that this rig has, and every control that carries one. FootControls may leave out the module. */
	TSet<FName> GetFootCarriers(const URigHierarchy& Hierarchy, const TArray<FName>& FootControls);

	/** Count display frames in ticks. FFrameNumber's own operator* goes through float and loses ticks. */
	FFrameNumber Frames(FFrameNumber Step, int32 Count);

	double Sample(const FMovieSceneFloatChannel* Channel, FFrameNumber Time);
	FVec3 Sample3(FMovieSceneFloatChannel* const (&Channels)[3], FFrameNumber Time);
	bool IsAnimated(const FMovieSceneFloatChannel* Channel);

	/** Sets the value at a time. An existing key keeps its tangents and interpolation. */
	void SetKey(FMovieSceneFloatChannel* Channel, FFrameNumber Time, double Value);
	void SetKey(FMovieSceneBoolChannel* Channel, FFrameNumber Time, bool bValue);

	/**
	 * Adds Offset(Time) to a channel between two times, with one key per display frame.
	 * Keys outside the range are not touched.
	 */
	void AddOffset(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, TFunctionRef<double(FFrameNumber)> Offset);

	/**
	 * Replaces every key between two times with one key per display frame, following the curve as it is now, then
	 * leaves out the keys that are not needed to stay within Tolerance of it. A negative Tolerance keeps them all.
	 * The engine's own key reduction compares with the first key of the whole channel when it is given a range.
	 */
	void RebuildKeys(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, double Tolerance);

	/** How many keys a channel has between two times, both included. */
	int32 CountKeys(const FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To);

	/** Like RebuildKeys, but keeps the curve exactly as it was when that would not save any keys. Returns how many went. */
	int32 ReduceKeys(FMovieSceneFloatChannel* Channel, FFrameNumber From, FFrameNumber To, FFrameNumber Step, double Tolerance);

	/** The rig the tools act on: the selected one, or the only one in the sequence. */
	bool FindRig(TatoolsPrivate::FRigInfo& OutRig, UMovieSceneSection*& OutSection, FString& OutMessage);

	/** One display frame in ticks. */
	FFrameNumber GetStep(const ISequencer& Sequencer);

	/** The playhead, moved to a whole display frame. */
	FFrameNumber GetPlayhead(const ISequencer& Sequencer);

	/**
	 * The Sequencer selection range, or the playback range without one, in whole display frames.
	 * Returns false when it is shorter than MinFrames.
	 */
	bool GetRange(const ISequencer& Sequencer, int32 MinFrames, FFrameNumber& OutFirst, int32& OutNumFrames);
}
