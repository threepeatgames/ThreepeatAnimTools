// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

/**
 * Finds the steps of a foot at its sole, and holds the sole still, also while the body turns.
 * No Unreal dependencies, like TatoolsMotionMath.h, so Tests/core_tests.cpp can check it in CI.
 */

#include "TatoolsMotionMath.h"

namespace TatoolsCore
{
	/** One foot in the scene at every frame. Without a known ball, Ball and Heel are the control itself. */
	struct FFootMotion
	{
		std::vector<FVec3> Control;
		std::vector<FVec3> Ball;
		std::vector<FVec3> Heel;
		/** Which way the foot points over the ground. Radians, without jumps. */
		std::vector<double> Heading;
	};

	struct FFootStep
	{
		FContact Frames;
		/** The foot turned because the body did, not on its own ball. */
		bool bTurnsWithBody = false;
		/** What holds the foot at each frame. */
		std::vector<bool> OnBall, OnHeel;
		/** How far the planted feet turn with the body at each frame. Radians. */
		std::vector<double> Turn;
	};

	/** What to add to a foot control at each frame. The turn is about the up axis, through the control itself. Radians. */
	struct FFootOffsets
	{
		std::vector<FVec3> Location;
		std::vector<double> Heading;
	};

	/** Adds or takes off full turns so that a heading never jumps. */
	inline void UnwindHeadings(std::vector<double>& Headings)
	{
		const double Turn = 2.0 * 3.14159265358979323846;
		for (size_t I = 1; I < Headings.size(); ++I)
		{
			Headings[I] -= Turn * std::round((Headings[I] - Headings[I - 1]) / Turn);
		}
	}

	inline std::vector<double> HeadingsOf(const std::vector<FVec3>& Heel, const std::vector<FVec3>& Ball)
	{
		std::vector<double> Result;
		for (size_t I = 0; I < Heel.size(); ++I)
		{
			Result.push_back(std::atan2(Ball[I].Y - Heel[I].Y, Ball[I].X - Heel[I].X));
		}
		UnwindHeadings(Result);
		return Result;
	}

	/** The point in the middle of all feet at each frame, for a character whose hips are not known. */
	inline std::vector<FVec3> MiddleOf(const std::vector<FFootMotion>& Feet)
	{
		std::vector<FVec3> Middle(Feet.empty() ? 0 : Feet[0].Control.size());
		for (const FFootMotion& Foot : Feet)
		{
			for (size_t I = 0; I < Middle.size() && I < Foot.Control.size(); ++I)
			{
				Middle[I].X += Foot.Control[I].X / double(Feet.size());
				Middle[I].Y += Foot.Control[I].Y / double(Feet.size());
			}
		}
		return Middle;
	}

	/** How a point moves when it only turns around Center. Turn is in radians per second. */
	inline FVec3 CarriedBy(const FVec3& Point, const FVec3& Center, double Turn)
	{
		return { -Turn * (Point.Y - Center.Y), Turn * (Point.X - Center.X), 0.0 };
	}

	/** One point of a sole: which way it moves over the ground once the known drift is taken out, and if it is low enough to be planted. */
	struct FSolePoint
	{
		FVec3 Place, Velocity;
		bool bLow = false;
		/** A planted point moves slower than this. */
		double Limit = 0.0;
	};

	inline std::vector<FSolePoint> SolePoints(const std::vector<FVec3>& Path, double FramesPerSecond, const FContactOptions& Options, const std::vector<FVec3>& Drift)
	{
		const double Lowest = GetLowest(Path);
		double Highest = Lowest;
		for (const FVec3& Point : Path)
		{
			Highest = std::max(Highest, Point.Z);
		}
		// Retargeted feet that slide often float a little in the middle of a step too.
		const double MaxHeight = Drift.empty() ? Options.MaxHeight : std::max(Options.MaxHeight, 0.4 * (Highest - Lowest));
		std::vector<FSolePoint> Result;
		for (int I = 0; I < int(Path.size()); ++I)
		{
			const FVec3 V = VelocityAt(Path, I, FramesPerSecond), D = Drift.empty() ? FVec3() : Drift[size_t(I)];
			Result.push_back({ Path[size_t(I)], { V.X - D.X, V.Y - D.Y, V.Z }, Path[size_t(I)].Z - Lowest <= MaxHeight, Options.MaxSpeed + 0.5 * Length(D) });
		}
		return Result;
	}

	/**
	 * How fast the planted feet turn around the body at each frame, in radians per second. When a finished walk is
	 * turned later, every planted foot swings around the body at one shared speed. That speed is the one at which most
	 * low points of the soles, over about half a second, would stand still. A character that really turns does so on
	 * feet that stand still already, which gives 0.
	 */
	inline std::vector<double> SharedTurn(const std::vector<std::vector<FSolePoint>>& Soles, const std::vector<FVec3>& Body, double FramesPerSecond)
	{
		const int Count = int(Body.size()), Reach = std::max(1, int(0.3 * FramesPerSecond));
		const int NumSpeeds = 81; // -200 to 200 degrees per second
		const double Step = 5.0 * 3.14159265358979323846 / 180.0;
		std::vector<std::vector<double>> Fits(size_t(NumSpeeds), std::vector<double>(size_t(Count), 0.0));
		for (int Speed = 0; Speed < NumSpeeds; ++Speed)
		{
			for (const std::vector<FSolePoint>& Sole : Soles)
			{
				for (int I = 0; I < Count; ++I)
				{
					const FSolePoint& Point = Sole[size_t(I)];
					if (Point.bLow)
					{
						const FVec3 C = CarriedBy(Point.Place, Body[size_t(I)], (Speed - NumSpeeds / 2) * Step);
						const double Rest = Length({ Point.Velocity.X - C.X, Point.Velocity.Y - C.Y, Point.Velocity.Z }) / Point.Limit;
						Fits[size_t(Speed)][size_t(I)] += std::max(0.0, 1.0 - Rest * Rest);
					}
				}
			}
		}
		std::vector<double> Result(static_cast<size_t>(Count));
		for (int I = 0; I < Count; ++I)
		{
			auto Total = [&](int Speed)
			{
				double Sum = 0.0;
				for (int Near = std::max(0, I - Reach); Near <= std::min(Count - 1, I + Reach); ++Near)
				{
					Sum += Fits[size_t(Speed)][size_t(Near)];
				}
				return Sum;
			};
			int Best = NumSpeeds / 2;
			// Only a clear gain over standing still counts as a turn.
			double Highest = 1.1 * Total(Best) + 1.0;
			for (int Speed = 0; Speed < NumSpeeds; ++Speed)
			{
				const double Now = Total(Speed);
				if (Now > Highest)
				{
					Highest = Now;
					Best = Speed;
				}
			}
			Result[size_t(I)] = (Best - NumSpeeds / 2) * Step;
		}
		return Result;
	}

	/**
	 * Finds the steps of every foot. A frame counts when the ball or the heel is low and stands still, or only moves
	 * along with the turn that the planted feet share. Body is where the hips are.
	 */
	inline std::vector<std::vector<FFootStep>> FindSteps(const std::vector<FFootMotion>& Feet, const std::vector<FVec3>& Body, double FramesPerSecond, const FContactOptions& Options, const std::vector<FVec3>& Drift = {})
	{
		std::vector<std::vector<FFootStep>> Result(Feet.size());
		const int Count = int(Body.size());
		std::vector<std::vector<FSolePoint>> Soles;
		for (const FFootMotion& Foot : Feet)
		{
			if (Count < 3 || int(Foot.Control.size()) != Count || int(Foot.Ball.size()) != Count || int(Foot.Heel.size()) != Count)
			{
				return Result;
			}
			Soles.push_back(SolePoints(Foot.Ball, FramesPerSecond, Options, Drift));
			Soles.push_back(SolePoints(Foot.Heel, FramesPerSecond, Options, Drift));
		}
		const std::vector<double> Turn = SharedTurn(Soles, Body, FramesPerSecond);

		for (size_t F = 0; F < Feet.size(); ++F)
		{
			std::vector<bool> On[2];
			std::vector<FContact> Contacts;
			for (int I = 0; I < Count; ++I)
			{
				for (size_t Part = 0; Part < 2; ++Part)
				{
					const FSolePoint& Point = Soles[2 * F + Part][size_t(I)];
					const FVec3& V = Point.Velocity;
					const FVec3 C = CarriedBy(Point.Place, Body[size_t(I)], Turn[size_t(I)]);
					On[Part].push_back(Point.bLow && (Length(V) <= Point.Limit || Length({ V.X - C.X, V.Y - C.Y, V.Z }) <= Point.Limit + 0.2 * Length(C)));
				}
				if (!On[0].back() && !On[1].back())
				{
					continue;
				}
				if (!Contacts.empty() && I - Contacts.back().Last - 1 <= Options.MaxGap)
				{
					Contacts.back().Last = I;
				}
				else
				{
					Contacts.push_back({ I, I });
				}
			}
			for (const FContact& Contact : Contacts)
			{
				if (Contact.Last - Contact.First + 1 < Options.MinFrames)
				{
					continue;
				}
				FFootStep Step;
				Step.Frames = Contact;
				// How much of the shared turn this foot goes along with: all of it, or none when it stands still or turns on its ball.
				double Along = 0.0, Total = 0.0;
				for (int I = Contact.First; I <= Contact.Last; ++I)
				{
					Step.OnBall.push_back(On[0][size_t(I)]);
					Step.OnHeel.push_back(On[1][size_t(I)]);
					Step.Turn.push_back(Turn[size_t(I)] / FramesPerSecond);
					const FSolePoint& Point = Soles[2 * F + (On[0][size_t(I)] || !On[1][size_t(I)] ? 0 : 1)][size_t(I)];
					const FVec3 C = CarriedBy(Point.Place, Body[size_t(I)], Turn[size_t(I)]);
					Along += Point.Velocity.X * C.X + Point.Velocity.Y * C.Y;
					Total += C.X * C.X + C.Y * C.Y;
				}
				Step.bTurnsWithBody = Total > 0.0 && Along > 0.5 * Total;
				Result[F].push_back(Step);
			}
		}
		return Result;
	}

	/**
	 * Holds the sole still during each step, near its average place, and eases in and out of the hold. The heel holds
	 * the foot while it lands, then the ball does until the toe leaves, so the foot can still roll. With bHoldTurn, a foot
	 * that turns with the body is turned back to the heading it has in the middle of the step.
	 * Set bKeepFirst or bKeepLast when there are keys before or after these frames. A step that is cut off there is held
	 * where it is at that frame, so that it does not jump.
	 */
	inline FFootOffsets HoldSteps(const FFootMotion& Foot, const std::vector<FFootStep>& Steps, double BlendFrames, bool bHoldTurn, bool bKeepFirst = false, bool bKeepLast = false)
	{
		const int Count = int(Foot.Control.size());
		// X, Y, Z and heading, so that one blend does all four.
		std::vector<double> Offsets[4];
		for (std::vector<double>& Series : Offsets)
		{
			Series.assign(size_t(Count), 0.0);
		}
		for (size_t S = 0; S < Steps.size(); ++S)
		{
			const FFootStep& Step = Steps[S];
			const int First = Step.Frames.First, Last = Step.Frames.Last;
			const bool bFromFirst = bKeepFirst && First == 0, bFromLast = bKeepLast && Last == Count - 1;
			if (bHoldTurn && Step.bTurnsWithBody)
			{
				// Take out only the shared turn, so that the foot can still turn a little of its own while it rolls.
				double Sum = 0.0;
				std::vector<double> Turned(1);
				for (size_t I = 1; I < Step.Turn.size(); ++I)
				{
					Sum += 0.5 * (Step.Turn[I - 1] + Step.Turn[I]);
					Turned.push_back(Sum);
				}
				const size_t Middle = bFromFirst ? 0 : bFromLast ? Turned.size() - 1 : Turned.size() / 2;
				for (int I = First; I <= Last; ++I)
				{
					Offsets[3][size_t(I)] = Turned[Middle] - Turned[size_t(I - First)];
				}
			}
			// Where a point of the sole is when only the heading has changed.
			auto Turned = [&](const std::vector<FVec3>& P, int I)
			{
				const FVec3& C = Foot.Control[size_t(I)];
				const double X = P[size_t(I)].X - C.X, Y = P[size_t(I)].Y - C.Y;
				const double Cos = std::cos(Offsets[3][size_t(I)]), Sin = std::sin(Offsets[3][size_t(I)]);
				return FVec3{ C.X + X * Cos - Y * Sin, C.Y + X * Sin + Y * Cos, P[size_t(I)].Z };
			};
			FVec3 Sum, Mean;
			std::vector<FVec3> Held(1);
			for (int I = First + 1; I <= Last; ++I)
			{
				const size_t Now = size_t(I - First);
				// The point that stays put from the last frame to this one. In a gap, what held the foot before.
				const bool bBall = (Step.OnBall[Now] && Step.OnBall[Now - 1]) || !(Step.OnHeel[Now] && Step.OnHeel[Now - 1]);
				const std::vector<FVec3>& P = bBall ? Foot.Ball : Foot.Heel;
				const FVec3 A = Turned(P, I - 1), B = Turned(P, I);
				Sum = { Sum.X + A.X - B.X, Sum.Y + A.Y - B.Y, Sum.Z + A.Z - B.Z };
				Held.push_back(Sum);
			}
			for (const FVec3& Offset : Held)
			{
				Mean = { Mean.X + Offset.X / double(Held.size()), Mean.Y + Offset.Y / double(Held.size()), Mean.Z + Offset.Z / double(Held.size()) };
			}
			if (bFromFirst || bFromLast)
			{
				Mean = bFromFirst ? Held.front() : Held.back();
			}
			for (int I = First; I <= Last; ++I)
			{
				const FVec3& Offset = Held[size_t(I - First)];
				Offsets[0][size_t(I)] = Offset.X - Mean.X;
				Offsets[1][size_t(I)] = Offset.Y - Mean.Y;
				Offsets[2][size_t(I)] = Offset.Z - Mean.Z;
			}
		}
		for (size_t S = 0; S < Steps.size(); ++S)
		{
			const int First = Steps[S].Frames.First, Last = Steps[S].Frames.Last;
			// Each blend ends before the next step begins, so holds never disturb one another.
			const int Before = S > 0 ? Steps[S - 1].Frames.Last : -1;
			const int After = S + 1 < Steps.size() ? Steps[S + 1].Frames.First : Count;
			const double BlendIn = std::min(BlendFrames, double(First - Before));
			const double BlendOut = std::min(BlendFrames, double(After - Last));
			for (std::vector<double>& Series : Offsets)
			{
				const double AtFirst = Series[size_t(First)], AtLast = Series[size_t(Last)];
				const double SpeedIn = Last > First ? AtFirst - Series[size_t(First) + 1] : 0.0;
				const double SpeedOut = Last > First ? AtLast - Series[size_t(Last) - 1] : 0.0;
				for (int I = First - 1; I > Before && First - I < BlendIn; --I)
				{
					Series[size_t(I)] += InertialOffset(AtFirst, SpeedIn, BlendIn, First - I);
				}
				for (int I = Last + 1; I < After && I - Last < BlendOut; ++I)
				{
					Series[size_t(I)] += InertialOffset(AtLast, SpeedOut, BlendOut, I - Last);
				}
			}
		}
		FFootOffsets Result;
		for (int I = 0; I < Count; ++I)
		{
			Result.Location.push_back({ Offsets[0][size_t(I)], Offsets[1][size_t(I)], Offsets[2][size_t(I)] });
		}
		Result.Heading = Offsets[3];
		return Result;
	}
}
