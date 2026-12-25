// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

/**
 * Math that turns stepped blocking into smooth curves without losing the holds.
 *
 * Has no Unreal dependencies on purpose, like TatoolsLoopMath.h. Times are in frames and may fall between two.
 */

#include "TatoolsLoopMath.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace TatoolsCore
{
	/** A frame on which the character was posed. */
	struct FBlockPose
	{
		double Frame = 0.0;
		/** The keys that belong to this pose lie from First to Last. They differ when some controls were keyed a frame off. */
		double First = 0.0;
		double Last = 0.0;
	};

	/**
	 * Finds the poses from the key times of every channel, each in order. Keys one frame apart count as one pose, unless a
	 * channel has a key on both frames: then it was animated frame by frame. The frame with the most keys wins.
	 */
	inline std::vector<FBlockPose> FindPoses(const std::vector<std::vector<double>>& KeysPerChannel)
	{
		struct FColumn
		{
			double Frame;
			std::vector<size_t> Channels;
		};
		std::vector<std::pair<double, size_t>> Keys;
		for (size_t Channel = 0; Channel < KeysPerChannel.size(); ++Channel)
		{
			for (const double Frame : KeysPerChannel[Channel])
			{
				Keys.emplace_back(Frame, Channel);
			}
		}
		std::sort(Keys.begin(), Keys.end());
		std::vector<FColumn> Columns;
		for (const std::pair<double, size_t>& Key : Keys)
		{
			if (Columns.empty() || Key.first - Columns.back().Frame > 1e-6)
			{
				Columns.push_back({ Key.first, {} });
			}
			Columns.back().Channels.push_back(Key.second); // In order, because the keys are sorted.
		}

		std::vector<FBlockPose> Poses;
		for (size_t Index = 0; Index < Columns.size(); ++Index)
		{
			const FColumn& A = Columns[Index];
			if (Index + 1 < Columns.size() && Columns[Index + 1].Frame - A.Frame <= 1.0 + 1e-6)
			{
				const FColumn& B = Columns[Index + 1];
				std::vector<size_t> Shared;
				std::set_intersection(A.Channels.begin(), A.Channels.end(), B.Channels.begin(), B.Channels.end(), std::back_inserter(Shared));
				if (Shared.empty())
				{
					Poses.push_back({ B.Channels.size() > A.Channels.size() ? B.Frame : A.Frame, A.Frame, B.Frame });
					++Index;
					continue;
				}
			}
			Poses.push_back({ A.Frame, A.Frame, A.Frame });
		}
		return Poses;
	}

	/** The value of a stepped channel at each pose: its own key there, or the one it still holds. Before is what it holds up to its first key. */
	inline std::vector<double> ValuesAtPoses(const std::vector<double>& KeyFrames, const std::vector<double>& KeyValues, double Before, const std::vector<FBlockPose>& Poses)
	{
		std::vector<double> Result;
		size_t Next = 0;
		double Held = Before;
		for (const FBlockPose& Pose : Poses)
		{
			while (Next < KeyFrames.size() && KeyFrames[Next] <= Pose.Last + 1e-6)
			{
				Held = KeyValues[Next++];
			}
			Result.push_back(Held);
		}
		return Result;
	}

	/**
	 * How long a move takes. People take longer over a larger move, but not in proportion: about 0.33 s for 10 cm,
	 * 0.42 s for 30 cm and 0.6 s for 1 m. This is a starting point for the animator, not a law.
	 */
	inline double MoveFrames(double Distance, double FramesPerSecond, double Speed)
	{
		return (0.2 + 0.4 * std::sqrt(std::max(Distance, 0.0) / 100.0)) / std::max(Speed, 0.01) * FramesPerSecond;
	}

	/**
	 * The whole frame on which a pose should be left to reach the next one in time, or a negative number when there is no
	 * time to hold it. Holds under MinHold frames would only add a hitch.
	 */
	inline double LeaveFrame(double From, double To, double Move, double MinHold)
	{
		const double Leave = std::floor(To - std::max(Move, 1.0) + 1e-6);
		return Leave - From >= std::max(MinHold, 1.0) ? Leave : -1.0;
	}

	/**
	 * Slopes (per frame) for a smooth curve through the keys that never goes past them. Flat where the direction turns,
	 * next to a hold, and at both ends. Same method as PCHIP (Fritsch and Butland, 1984).
	 */
	inline std::vector<double> SettledSlopes(const std::vector<double>& Frames, const std::vector<double>& Values)
	{
		std::vector<double> Slopes(Frames.size(), 0.0);
		for (size_t I = 1; I + 1 < Frames.size(); ++I)
		{
			const double H0 = Frames[I] - Frames[I - 1], H1 = Frames[I + 1] - Frames[I];
			const double D0 = (Values[I] - Values[I - 1]) / H0, D1 = (Values[I + 1] - Values[I]) / H1;
			if (D0 * D1 > 0.0)
			{
				const double W0 = 2.0 * H1 + H0, W1 = H1 + 2.0 * H0;
				Slopes[I] = (W0 + W1) / (W0 / D0 + W1 / D1);
			}
		}
		return Slopes;
	}
}
