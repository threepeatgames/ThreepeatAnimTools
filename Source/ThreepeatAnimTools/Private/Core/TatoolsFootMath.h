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

	/** Turning speed at a frame. Radians per second. */
	inline double TurnAt(const std::vector<double>& Headings, int Index, double FramesPerSecond)
	{
		const int From = std::max(0, Index - 1), To = std::min(int(Headings.size()) - 1, Index + 1);
		return To > From ? (Headings[size_t(To)] - Headings[size_t(From)]) * FramesPerSecond / double(To - From) : 0.0;
	}

	/** The point in the middle of all feet at each frame, which the body turns around. */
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

	/**
	 * Finds the steps of every foot. A frame counts when the ball or the heel is low, and moves like a planted one.
	 *
	 * When a finished walk is turned later, every planted foot swings around the body. Its own turning speed and its
	 * distance from the body say how fast that is, so that much is allowed. But when another foot stands still, the
	 * character really turns on that foot, and this one is in the air.
	 */
	inline std::vector<std::vector<FFootStep>> FindSteps(const std::vector<FFootMotion>& Feet, double FramesPerSecond, const FContactOptions& Options, const std::vector<FVec3>& Drift = {})
	{
		std::vector<std::vector<FFootStep>> Result(Feet.size());
		const std::vector<FVec3> Middle = MiddleOf(Feet);
		const int Count = int(Middle.size());
		if (Count < 3)
		{
			return Result;
		}
		std::vector<double> LowestBall, LowestHeel;
		for (const FFootMotion& Foot : Feet)
		{
			if (int(Foot.Control.size()) != Count || int(Foot.Ball.size()) != Count || int(Foot.Heel.size()) != Count || int(Foot.Heading.size()) != Count)
			{
				return Result;
			}
			LowestBall.push_back(GetLowest(Foot.Ball));
			LowestHeel.push_back(GetLowest(Foot.Heel));
		}
		auto DriftAt = [&Drift](int I) { return Drift.empty() ? FVec3() : Drift[size_t(I)]; };
		// How a point moves when it only turns around the body.
		auto Carried = [&Middle](const FVec3& P, int I, double Turn) { return FVec3{ -Turn * (P.Y - Middle[size_t(I)].Y), Turn * (P.X - Middle[size_t(I)].X), 0.0 }; };
		auto Rest = [&](const std::vector<FVec3>& P, int I)
		{
			const FVec3 V = VelocityAt(P, I, FramesPerSecond), D = DriftAt(I);
			return FVec3{ V.X - D.X, V.Y - D.Y, V.Z };
		};

		for (size_t F = 0; F < Feet.size(); ++F)
		{
			const FFootMotion& Foot = Feet[F];
			std::vector<bool> OnBall(static_cast<size_t>(Count)), OnHeel(static_cast<size_t>(Count));
			std::vector<FContact> Contacts;
			for (int I = 0; I < Count; ++I)
			{
				const double Turn = TurnAt(Foot.Heading, I, FramesPerSecond);
				bool bRealTurn = false;
				for (size_t Other = 0; Other < Feet.size() && !bRealTurn; ++Other)
				{
					for (const bool bBall : { true, false })
					{
						const std::vector<FVec3>& P = bBall ? Feet[Other].Ball : Feet[Other].Heel;
						const double Height = P[size_t(I)].Z - (bBall ? LowestBall : LowestHeel)[Other];
						const double Expected = Length(Carried(P[size_t(I)], I, Turn));
						bRealTurn |= Other != F && Height <= Options.MaxHeight && Expected > 10.0 && Length(Rest(P, I)) < 0.5 * Expected;
					}
				}
				auto Planted = [&](const std::vector<FVec3>& P, double Lowest)
				{
					const double Height = P[size_t(I)].Z - Lowest;
					const FVec3 V = Rest(P, I), C = Carried(P[size_t(I)], I, Turn);
					const double Limit = Options.MaxSpeed + 0.5 * Length(DriftAt(I));
					return Height <= Options.MaxHeight
						&& (Length(V) <= Limit || (!bRealTurn && Length({ V.X - C.X, V.Y - C.Y, V.Z }) <= Limit + 0.2 * Length(C)));
				};
				OnBall[size_t(I)] = Planted(Foot.Ball, LowestBall[F]);
				OnHeel[size_t(I)] = Planted(Foot.Heel, LowestHeel[F]);
				if (!OnBall[size_t(I)] && !OnHeel[size_t(I)])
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
				// How much of the motion around the body the foot goes along with: all of it, or none when it turns on its ball.
				double Along = 0.0, Total = 0.0;
				for (int I = Contact.First; I <= Contact.Last; ++I)
				{
					Step.OnBall.push_back(OnBall[size_t(I)]);
					Step.OnHeel.push_back(OnHeel[size_t(I)]);
					const std::vector<FVec3>& P = OnBall[size_t(I)] || !OnHeel[size_t(I)] ? Foot.Ball : Foot.Heel;
					const FVec3 V = Rest(P, I), C = Carried(P[size_t(I)], I, TurnAt(Foot.Heading, I, FramesPerSecond));
					Along += V.X * C.X + V.Y * C.Y;
					Total += C.X * C.X + C.Y * C.Y;
				}
				// Under 5 cm/s there is no turn to speak of.
				Step.bTurnsWithBody = Total > 25.0 * double(Contact.Last - Contact.First + 1) && Along > 0.5 * Total;
				Result[F].push_back(Step);
			}
		}
		return Result;
	}

	/**
	 * Holds the sole still during each step, near its average place, and eases in and out of the hold. The heel holds
	 * the foot while it lands, then the ball does until the toe leaves, so the foot can still roll. With bHoldTurn, a foot
	 * that turns with the body keeps the heading it has in the middle of the step.
	 */
	inline FFootOffsets HoldSteps(const FFootMotion& Foot, const std::vector<FFootStep>& Steps, double BlendFrames, bool bHoldTurn)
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
			if (bHoldTurn && Step.bTurnsWithBody)
			{
				for (int I = First; I <= Last; ++I)
				{
					Offsets[3][size_t(I)] = Foot.Heading[size_t((First + Last) / 2)] - Foot.Heading[size_t(I)];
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
