// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

/**
 * Math that adds anticipation, arcs and overlap to motion that already moves smoothly.
 *
 * Has no Unreal dependencies on purpose, like TatoolsLoopMath.h. Every series has one sample per frame.
 */

#include "TatoolsLoopMath.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace TatoolsCore
{
	/** The motion of one control: location X, Y, Z in centimeters, then roll, pitch, yaw in degrees, without jumps of a full turn. */
	struct FPolishPath
	{
		std::vector<double> Axis[6];

		int Num() const { return int(Axis[0].size()); }

		/** Turning counts as moving something 30 cm away, as in Blocking to spline. */
		static double Scale(int Index) { return Index < 3 ? 1.0 : 30.0 * 3.14159265358979323846 / 180.0; }

		double Distance(int From, int To) const
		{
			double Sum = 0.0;
			for (int Index = 0; Index < 6; ++Index)
			{
				const double Delta = (Axis[Index][size_t(To)] - Axis[Index][size_t(From)]) * Scale(Index);
				Sum += Delta * Delta;
			}
			return std::sqrt(Sum);
		}

		/** 1 when two stretches go the same way, -1 when they go opposite ways. */
		double Alignment(int FromA, int ToA, int FromB, int ToB) const
		{
			double Dot = 0.0;
			for (int Index = 0; Index < 6; ++Index)
			{
				const double Square = Scale(Index) * Scale(Index);
				Dot += Square * (Axis[Index][size_t(ToA)] - Axis[Index][size_t(FromA)]) * (Axis[Index][size_t(ToB)] - Axis[Index][size_t(FromB)]);
			}
			return Dot / std::max(Distance(FromA, ToA) * Distance(FromB, ToB), 1e-9);
		}

		FVec3 Location(int Frame) const
		{
			return { Axis[0][size_t(Frame)], Axis[1][size_t(Frame)], Axis[2][size_t(Frame)] };
		}
	};

	/** One move of a control, from the frame it leaves to the frame it arrives. */
	struct FPolishMove
	{
		int Start = 0;
		int End = 0;
		/** Where it stops or changes direction. Later than End when it passes through other poses on the way. */
		int RunEnd = 0;
		/** How many frames it was still before Start. */
		int Hold = 0;
	};

	/** 0 to 1 with no speed and no acceleration at either end. */
	inline double SmoothStep5(double Alpha)
	{
		const double A = std::min(std::max(Alpha, 0.0), 1.0);
		return A * A * A * (A * (A * 6.0 - 15.0) + 10.0);
	}

	/**
	 * Finds the frames where a control stops, starts or turns, for motion that has a key on nearly every frame.
	 * Both ends of the range are always included.
	 */
	inline std::vector<int> FindTurningFrames(const FPolishPath& Path, double FramesPerSecond)
	{
		const int Last = Path.Num() - 1;
		if (Last < 2)
		{
			return {};
		}
		std::vector<double> Raw, Speed;
		for (int Frame = 0; Frame < Last; ++Frame)
		{
			Raw.push_back(Path.Distance(Frame, Frame + 1));
		}
		double Peak = 0.0;
		for (int Frame = 0; Frame < Last; ++Frame)
		{
			Speed.push_back((Raw[size_t(std::max(Frame - 1, 0))] + 2.0 * Raw[size_t(Frame)] + Raw[size_t(std::min(Frame + 1, Last - 1))]) / 4.0);
			Peak = std::max(Peak, Speed.back());
		}
		// Slower than 4 cm per second counts as still, and less than that when the whole motion is gentle.
		const double Still = std::min(0.05 * Peak, 4.0 / std::max(FramesPerSecond, 1.0));

		std::vector<int> Result = { 0 };
		auto Add = [&Result](int Frame)
		{
			if (Frame - Result.back() >= 2)
			{
				Result.push_back(Frame);
			}
		};
		int Lowest = 0;
		double Highest = 0.0;
		for (int Frame = 0; Frame < Last; ++Frame)
		{
			if (Speed[size_t(Frame)] <= Still)
			{
				int End = Frame;
				while (End < Last && Speed[size_t(End)] <= Still)
				{
					++End;
				}
				if (End - Frame >= 3)
				{
					Add(Frame);
					Add(End);
					Frame = Lowest = End;
					Highest = 0.0;
					if (Frame >= Last)
					{
						break;
					}
				}
			}
			const double Now = Speed[size_t(Frame)];
			if (Now < Speed[size_t(Lowest)])
			{
				Lowest = Frame;
			}
			// It slowed down to less than half and is picking up again: one move ended and the next began.
			if (Highest > 2.0 * Speed[size_t(Lowest)] && Now > 2.0 * Speed[size_t(Lowest)] && Frame > Lowest)
			{
				Add(Lowest);
				Lowest = Frame;
				Highest = 0.0;
			}
			if (Now >= Highest)
			{
				Highest = Now;
				Lowest = Frame;
			}
		}
		if (Result.back() != Last)
		{
			if (Result.size() > 1 && Last - Result.back() < 2)
			{
				Result.pop_back();
			}
			Result.push_back(Last);
		}
		return Result;
	}

	/** Turns the frames between which a control moves, in order, into moves. Stretches where it hardly moves count as holds. */
	inline std::vector<FPolishMove> FindMoves(const FPolishPath& Path, const std::vector<int>& Frames)
	{
		const int Count = int(Frames.size()) - 1;
		auto Size = [&](int Index) { return Path.Distance(Frames[size_t(Index)], Frames[size_t(Index) + 1]); };
		// A held pose may drift a little towards the next one.
		auto IsHold = [&](int Index) { return Size(Index) < std::max(0.5, Index + 1 < Count ? 0.1 * Size(Index + 1) : 0.0); };

		std::vector<FPolishMove> Result;
		int Hold = 0;
		for (int Index = 0; Index < Count; ++Index)
		{
			const int Start = Frames[size_t(Index)], End = Frames[size_t(Index) + 1];
			if (IsHold(Index))
			{
				Hold += End - Start;
				continue;
			}
			FPolishMove Move;
			Move.Start = Start;
			Move.End = Move.RunEnd = End;
			Move.Hold = Hold;
			Hold = 0;
			for (int Next = Index + 1; Next < Count && !IsHold(Next); ++Next)
			{
				if (Path.Alignment(Start, End, Frames[size_t(Next)], Frames[size_t(Next) + 1]) < 0.5)
				{
					break;
				}
				Move.RunEnd = Frames[size_t(Next) + 1];
			}
			Result.push_back(Move);
		}
		return Result;
	}

	/** Whether there is time to wind up before a move. Without a hold, the move before it already does that job. */
	inline bool CanAnticipate(const FPolishMove& Move)
	{
		return Move.Hold >= 2;
	}

	/**
	 * Goes a little the other way before a move. Amount is a share of the move. The wind-up is taken from the hold, so the
	 * pose before it and the frame of arrival stay as they are.
	 */
	inline void AddAnticipation(FPolishPath& InOut, const FPolishPath& Original, const FPolishMove& Move, double Amount, double LengthFrames)
	{
		if (!CanAnticipate(Move) || Amount <= 0.0)
		{
			return;
		}
		const double Length = std::max(LengthFrames, 2.0);
		const double Up = std::min(Length, double(Move.Hold));
		// A shorter wind-up is also a smaller one. The same distance in less time would be a jerk.
		const double Share = Amount * Up / Length;
		const double Travel = Move.End - Move.Start;
		const double Down = std::min(Travel, std::max(0.5 * Travel, 0.6 * Up));
		const int First = std::max(0, int(std::floor(Move.Start - Up)));
		const int Last = std::min(Original.Num() - 1, int(std::ceil(Move.Start + Down)));
		for (int Frame = First; Frame <= Last; ++Frame)
		{
			const double Weight = Frame <= Move.Start ? SmoothStep5((Frame - (Move.Start - Up)) / Up) : 1.0 - SmoothStep5((Frame - Move.Start) / Down);
			for (int Index = 0; Index < 6; ++Index)
			{
				const std::vector<double>& From = Original.Axis[Index];
				InOut.Axis[Index][size_t(Frame)] -= Share * Weight * (From[size_t(Move.RunEnd)] - From[size_t(Move.Start)]);
			}
		}
	}

	/** How far a control is along the straight line of its move, 0 to 1. */
	inline double GetProgress(const FPolishPath& Path, const FPolishMove& Move, int Frame)
	{
		const FVec3 A = Path.Location(Move.Start), B = Path.Location(Move.End), P = Path.Location(Frame);
		const FVec3 Line = { B.X - A.X, B.Y - A.Y, B.Z - A.Z };
		const double Square = Line.X * Line.X + Line.Y * Line.Y + Line.Z * Line.Z;
		const double Dot = (P.X - A.X) * Line.X + (P.Y - A.Y) * Line.Y + (P.Z - A.Z) * Line.Z;
		return Square < 1e-9 ? 0.0 : std::min(std::max(Dot / Square, 0.0), 1.0);
	}

	inline double GetLocationDistance(const FPolishPath& Path, const FPolishMove& Move)
	{
		const FVec3 A = Path.Location(Move.Start), B = Path.Location(Move.End);
		return std::sqrt((B.X - A.X) * (B.X - A.X) + (B.Y - A.Y) * (B.Y - A.Y) + (B.Z - A.Z) * (B.Z - A.Z));
	}

	/** Whether a control stands still, or nearly so, at the start or the end of a move. */
	inline bool IsAtRest(const FPolishPath& Path, const FPolishMove& Move, int Frame)
	{
		const double Average = Path.Distance(Move.Start, Move.End) / std::max(Move.End - Move.Start, 1);
		const double Before = Frame > 0 ? Path.Distance(Frame - 1, Frame) : 0.0;
		const double After = Frame + 1 < Path.Num() ? Path.Distance(Frame, Frame + 1) : 0.0;
		return std::min(Before, After) < 0.5 * Average;
	}

	/**
	 * Swings a move around a pivot, such as the shoulder, instead of cutting straight past it. Pivot has one entry per
	 * frame, in the same space as the path. At Amount 1 the distance to the pivot changes evenly from one pose to the next,
	 * so the limb never has to reach further than in the poses. Returns the largest change in centimeters.
	 */
	inline double AddSwing(FPolishPath& InOut, const FPolishPath& Original, const FPolishMove& Move, const std::vector<FVec3>& Pivot, double Amount)
	{
		auto Arm = [&](int Frame)
		{
			const FVec3 P = Original.Location(Frame), S = Pivot[size_t(Frame)];
			return FVec3{ P.X - S.X, P.Y - S.Y, P.Z - S.Z };
		};
		auto Size = [](const FVec3& V) { return std::sqrt(V.X * V.X + V.Y * V.Y + V.Z * V.Z); };
		const double Distance = GetLocationDistance(Original, Move);
		const double From = Size(Arm(Move.Start)), To = Size(Arm(Move.End));
		// A move that starts or stops here eases into the arc by itself, and fading it as well would be a jerk. One that
		// passes through a pose at speed would turn sharply there without a fade.
		const bool bFadeIn = !IsAtRest(Original, Move, Move.Start), bFadeOut = !IsAtRest(Original, Move, Move.End);
		double Largest = 0.0;
		for (int Frame = Move.Start; Frame <= Move.End; ++Frame)
		{
			const double Progress = GetProgress(Original, Move, Frame);
			const double Fade = (bFadeIn ? SmoothStep5(Progress / 0.5) : 1.0) * (bFadeOut ? SmoothStep5((1.0 - Progress) / 0.5) : 1.0);
			const FVec3 Out = Arm(Frame);
			const double Now = Size(Out);
			const double Missing = From + (To - From) * Progress - Now;
			if (Now < 1.0 || Missing <= 0.0)
			{
				continue; // Already on an arc.
			}
			const double Push = std::min(Amount, 1.0) * std::min(Missing, 0.35 * Distance) * Fade;
			InOut.Axis[0][size_t(Frame)] += Out.X / Now * Push;
			InOut.Axis[1][size_t(Frame)] += Out.Y / Now * Push;
			InOut.Axis[2][size_t(Frame)] += Out.Z / Now * Push;
			Largest = std::max(Largest, Push);
		}
		return Largest;
	}

	/** Bows a move in one direction, by up to a quarter of its length. Direction has one entry per frame, of length 1. */
	inline double AddBow(FPolishPath& InOut, const FPolishPath& Original, const FPolishMove& Move, const std::vector<FVec3>& Direction, double Amount)
	{
		const double Height = 0.25 * std::min(Amount, 1.0) * GetLocationDistance(Original, Move);
		double Largest = 0.0;
		for (int Frame = Move.Start; Frame <= Move.End; ++Frame)
		{
			const double Progress = GetProgress(Original, Move, Frame);
			const double Push = Height * 16.0 * Progress * Progress * (1.0 - Progress) * (1.0 - Progress);
			const FVec3& Way = Direction[size_t(Frame)];
			InOut.Axis[0][size_t(Frame)] += Way.X * Push;
			InOut.Axis[1][size_t(Frame)] += Way.Y * Push;
			InOut.Axis[2][size_t(Frame)] += Way.Z * Push;
			Largest = std::max(Largest, Push);
		}
		return Largest;
	}

	/**
	 * Makes a series trail behind, as if it was pulled along by a spring, so that it arrives late and settles.
	 * FollowThrough 0 settles without swinging past, 1 swings well past. Both ends of the series stay as they are, and in a
	 * long enough hold it comes to rest on the pose.
	 */
	inline void AddDrag(std::vector<double>& InOut, double DelayFrames, double FollowThrough)
	{
		const int Last = int(InOut.size()) - 1;
		if (Last < 3 || DelayFrames < 0.1)
		{
			return;
		}
		const double Damping = 1.0 - 0.65 * std::min(std::max(FollowThrough, 0.0), 1.0);
		const double Rate = (1.0 + Damping) / DelayFrames;
		const int Steps = std::max(8, int(std::ceil(Rate * 8.0)));
		const double Fade = std::max(2.0, std::min(0.25 * Last, 4.0 * DelayFrames));
		std::vector<double> Result = InOut;
		double Value = InOut[0], Speed = InOut[1] - InOut[0];
		for (int Frame = 1; Frame <= Last; ++Frame)
		{
			for (int Step = 1; Step <= Steps; ++Step)
			{
				const double Target = InOut[size_t(Frame - 1)] + (InOut[size_t(Frame)] - InOut[size_t(Frame - 1)]) * Step / Steps;
				Speed += (Rate * Rate * (Target - Value) - 2.0 * Damping * Rate * Speed) / Steps;
				Value += Speed / Steps;
			}
			// Back on the original at the end of the range, where the keys after it take over.
			Result[size_t(Frame)] += (Value - InOut[size_t(Frame)]) * SmoothStep5((Last - Frame) / Fade);
		}
		InOut = Result;
	}
}
