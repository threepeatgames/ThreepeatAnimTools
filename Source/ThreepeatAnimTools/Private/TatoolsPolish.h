// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "Core/TatoolsPolishMath.h"
#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "TatoolsChannels.h"
#include "TatoolsLoopLibrary.h"
#include "TatoolsSequencerUtils.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "Channels/MovieSceneFloatChannel.h"

class UMovieSceneSection;

namespace TatoolsLoop
{
	/** What the last change did, for the text under the sliders. */
	struct FPolishReport
	{
		int32 NumControls = 0;
		/** Frames on which most of what moves off winds up, and on which most of it has no hold to do that in. */
		int32 NumWindUps = 0;
		int32 NumWithoutHold = 0;
		int32 NumArcs = 0;
		double LargestArc = 0.0;
		int32 NumTrailing = 0;
	};

	/**
	 * Adds anticipation, arcs and overlap to the keys of a Control Rig, always starting again from the keys as they were
	 * when it began. That makes it possible to drag a slider back and forth without the changes piling up.
	 *
	 * The first change opens one undo step, and later changes belong to it. Undo at any moment gives the first keys back.
	 */
	class FPolishSession
	{
	public:
		/** Reads the motion over the selection range or the playback range. With controls selected, only those take part. */
		bool Begin(const TArray<FName>& FootControls, FString& OutMessage);

		/** Writes the motion with these settings. Returns false when there was nothing to change. */
		bool Apply(const FTatoolsPolishSettings& Settings);

		/** Shows the keys as they were. The next Apply brings the changes back. */
		void ShowOriginal();

		/** Puts the keys back and leaves no undo step behind, unless something else was changed after it. */
		void Cancel();

		/** False when someone else changed these keys, or undid ours. The session should not touch them then. */
		bool IsCurrent() const;

		const FPolishReport& GetReport() const { return Report; }
		/** Which character, frames and controls take part, and what was left out. */
		FText GetSummary() const { return Summary; }
		double GetFramesPerSecond() const { return FramesPerSecond; }

	private:
		struct FControl
		{
			FName Name;
			/** The six curves as they were. */
			FMovieSceneFloatChannel Original[6];
			bool bCanChange[6] = {};
			FPolishPath Path;
			std::vector<FPolishMove> Moves;
			/** How far out from the hips it is: 0 at the hips, 1 at the furthest tip. */
			double Reach = 0.0;
			/** Where the limb turns around at each frame, and which way is up, in the space of the keys. */
			std::vector<FVec3> Pivot, Up;
			FPolishPath Result;
		};

		void Compute(const FTatoolsPolishSettings& Settings);
		void Write(bool bOriginal);
		void WriteChannel(FMovieSceneFloatChannel& Channel, const FMovieSceneFloatChannel& Original, const std::vector<double>& Offsets) const;
		uint32 HashKeys() const;

		TWeakObjectPtr<UMovieSceneSection> Section;
		TArray<FControl> Controls;
		TArray<FFrameNumber> Times;
		FFrameNumber Step;
		double FramesPerSecond = 30.0;
		FPolishReport Report;
		FText Summary;
		uint32 WrittenHash = 0;
		/** Our undo step. Not valid before the first change. */
		FGuid TransactionId;
	};
}
