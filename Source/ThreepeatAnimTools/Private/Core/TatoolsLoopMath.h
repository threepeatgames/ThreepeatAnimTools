// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

/**
 * Loop and blend math used by the Tatools loop tools.
 *
 * This header has no Unreal dependencies on purpose: Tests/core_tests.cpp compiles it with a
 * plain C++ compiler, so CI can check the math without an engine install.
 *
 * All series are sampled at a fixed step and times are counted in samples ("frames").
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace TatoolsCore
{
	/**
	 * Inertialization offset. Starts at Offset with speed Velocity, and reaches zero offset, zero
	 * velocity and zero acceleration at Duration (quintic). Same method as "Inertialization:
	 * High-Performance Animation Transitions in Gears of War" (Bollo, GDC 2018).
	 */
	inline double InertialOffset(double Offset, double Velocity, double Duration, double Time)
	{
		if (Time >= Duration || Duration <= 0.0)
		{
			return 0.0;
		}
		// When the offset is already heading for zero, a long blend would swing past it. Shorten the
		// blend, but not so far that the correction itself turns into a pop.
		double Acceleration = 0.0;
		if (Offset * Velocity < 0.0)
		{
			Duration = std::min(Duration, std::max(-5.0 * Offset / Velocity, Duration * 0.35));
			if (Time >= Duration)
			{
				return 0.0;
			}
			// Brake early enough to land on zero. Only ever pushes against the current velocity.
			Acceleration = (-8.0 * Velocity * Duration - 20.0 * Offset) / (Duration * Duration);
			if (Acceleration * Offset < 0.0)
			{
				Acceleration = 0.0;
			}
		}
		const double S = std::max(0.0, Time) / Duration;
		const double S2 = S * S, S3 = S2 * S, S4 = S3 * S, S5 = S4 * S;
		return Offset * (1.0 - 10.0 * S3 + 15.0 * S4 - 6.0 * S5)
			+ Velocity * Duration * (S - 6.0 * S3 + 8.0 * S4 - 3.0 * S5)
			+ 0.5 * Acceleration * Duration * Duration * (S2 - 3.0 * S3 + 3.0 * S4 - S5);
	}

	/** The mismatch at a seam: how far off the pose is, and how fast that is changing per frame. */
	struct FSeam
	{
		double Offset = 0.0;
		double Velocity = 0.0;
	};

	/** Seam between a wanted continuation (Target0 now, Target1 one frame on) and the actual values. */
	inline FSeam MakeSeam(double Target0, double Target1, double Actual0, double Actual1)
	{
		FSeam Seam;
		Seam.Offset = Target0 - Actual0;
		Seam.Velocity = (Target1 - Actual1) - Seam.Offset;
		return Seam;
	}

	struct FLoopOptions
	{
		/** Length of the blend in frames. */
		double BlendFrames = 8.0;
		/** 1 = only change the end of the loop, 0 = only change the start, 0.5 = share it. */
		double EndShare = 1.0;
		/** Keep the distance covered per cycle (root travel) and only smooth the speed at the seam. */
		bool bKeepTravel = false;
	};

	/** Longest usable blend: the start and end blends must not overlap. */
	inline double ClampBlend(double BlendFrames, double LastFrame, double EndShare)
	{
		const bool bBothSides = EndShare > 0.0 && EndShare < 1.0;
		return std::max(0.0, std::min(BlendFrames, bBothSides ? LastFrame * 0.5 : LastFrame));
	}

	/**
	 * Offset to add at Frame so that the last frame meets the first in value and velocity.
	 * StartSeam is measured at frame 0 going forward, EndSeam at the last frame going backward.
	 */
	inline double LoopOffset(const FSeam& StartSeam, const FSeam& EndSeam, double Frame, double LastFrame, double Blend, double EndShare)
	{
		return (1.0 - EndShare) * InertialOffset(StartSeam.Offset, StartSeam.Velocity, Blend, Frame)
			+ EndShare * InertialOffset(EndSeam.Offset, EndSeam.Velocity, Blend, LastFrame - Frame);
	}

	/** Makes a scalar series loop in place. The last sample ends up equal to the first (plus travel, if kept). */
	inline void MakeLoop(std::vector<double>& X, const FLoopOptions& Options)
	{
		if (X.size() < 3)
		{
			return;
		}
		const size_t N = X.size() - 1;
		const double Travel = Options.bKeepTravel ? X[N] - X[0] : 0.0;
		const FSeam Start = MakeSeam(X[N] - Travel, X[N] - Travel + (X[N] - X[N - 1]), X[0], X[1]);
		const FSeam End = MakeSeam(X[0] + Travel, X[0] + Travel - (X[1] - X[0]), X[N], X[N - 1]);
		const double Blend = ClampBlend(Options.BlendFrames, double(N), Options.EndShare);
		for (size_t I = 0; I <= N; ++I)
		{
			X[I] += LoopOffset(Start, End, double(I), double(N), Blend, Options.EndShare);
		}
	}

	/** Removes steady travel so the motion stays in place. The first sample is unchanged. */
	inline void RemoveTravel(std::vector<double>& X)
	{
		if (X.size() < 2)
		{
			return;
		}
		const double PerFrame = (X.back() - X.front()) / double(X.size() - 1);
		for (size_t I = 0; I < X.size(); ++I)
		{
			X[I] -= PerFrame * double(I);
		}
	}

	struct FVec3
	{
		double X = 0.0, Y = 0.0, Z = 0.0;
	};

	struct FQuat4
	{
		double X = 0.0, Y = 0.0, Z = 0.0, W = 1.0;
	};

	inline FQuat4 Mul(const FQuat4& A, const FQuat4& B)
	{
		return {
			A.W * B.X + A.X * B.W + A.Y * B.Z - A.Z * B.Y,
			A.W * B.Y - A.X * B.Z + A.Y * B.W + A.Z * B.X,
			A.W * B.Z + A.X * B.Y - A.Y * B.X + A.Z * B.W,
			A.W * B.W - A.X * B.X - A.Y * B.Y - A.Z * B.Z };
	}

	inline FQuat4 Inverse(const FQuat4& Q)
	{
		return { -Q.X, -Q.Y, -Q.Z, Q.W };
	}

	/** Shortest rotation vector (axis * angle, radians). */
	inline FVec3 ToRotationVector(FQuat4 Q)
	{
		if (Q.W < 0.0)
		{
			Q = { -Q.X, -Q.Y, -Q.Z, -Q.W };
		}
		const double Len = std::sqrt(Q.X * Q.X + Q.Y * Q.Y + Q.Z * Q.Z);
		const double Scale = Len < 1e-9 ? 2.0 : 2.0 * std::atan2(Len, Q.W) / Len;
		return { Q.X * Scale, Q.Y * Scale, Q.Z * Scale };
	}

	inline FQuat4 FromRotationVector(const FVec3& V)
	{
		const double Angle = std::sqrt(V.X * V.X + V.Y * V.Y + V.Z * V.Z);
		const double Scale = Angle < 1e-9 ? 0.5 : std::sin(Angle * 0.5) / Angle;
		return { V.X * Scale, V.Y * Scale, V.Z * Scale, std::cos(Angle * 0.5) };
	}

	/** Makes a rotation series loop. Offsets are applied on the parent side (Offset * Q). */
	inline void MakeLoop(std::vector<FQuat4>& Q, const FLoopOptions& Options)
	{
		if (Q.size() < 3)
		{
			return;
		}
		const size_t N = Q.size() - 1;
		const FQuat4 StepAtStart = Mul(Q[1], Inverse(Q[0]));
		const FQuat4 StepAtEnd = Mul(Q[N], Inverse(Q[N - 1]));
		// Where the pose would go next if it carried on past the end, or came before the start.
		const FQuat4 AfterEnd = Mul(StepAtEnd, Q[N]);
		const FQuat4 BeforeStart = Mul(Inverse(StepAtStart), Q[0]);

		const FVec3 S0 = ToRotationVector(Mul(Q[N], Inverse(Q[0])));
		const FVec3 S1 = ToRotationVector(Mul(AfterEnd, Inverse(Q[1])));
		const FVec3 E0 = ToRotationVector(Mul(Q[0], Inverse(Q[N])));
		const FVec3 E1 = ToRotationVector(Mul(BeforeStart, Inverse(Q[N - 1])));
		const FSeam Start[3] = { { S0.X, S1.X - S0.X }, { S0.Y, S1.Y - S0.Y }, { S0.Z, S1.Z - S0.Z } };
		const FSeam End[3] = { { E0.X, E1.X - E0.X }, { E0.Y, E1.Y - E0.Y }, { E0.Z, E1.Z - E0.Z } };

		const double Blend = ClampBlend(Options.BlendFrames, double(N), Options.EndShare);
		for (size_t I = 0; I <= N; ++I)
		{
			const FVec3 Offset = {
				LoopOffset(Start[0], End[0], double(I), double(N), Blend, Options.EndShare),
				LoopOffset(Start[1], End[1], double(I), double(N), Blend, Options.EndShare),
				LoopOffset(Start[2], End[2], double(I), double(N), Blend, Options.EndShare) };
			Q[I] = Mul(FromRotationVector(Offset), Q[I]);
		}
	}

	/** Shifts Angle by whole turns so it is within half a turn of Reference. Degrees. */
	inline double NearestTurn(double Angle, double Reference)
	{
		return Angle - 360.0 * std::round((Angle - Reference) / 360.0);
	}

	/**
	 * Euler angles (X roll, Y pitch, Z yaw, degrees) for the same rotation as Angles, written as close
	 * to Reference as possible. Every rotation has two Euler forms; bOutFlipped says the other one won.
	 */
	inline FVec3 NearestEuler(const FVec3& Angles, const FVec3& Reference, bool* bOutFlipped = nullptr)
	{
		const FVec3 A = { NearestTurn(Angles.X, Reference.X), NearestTurn(Angles.Y, Reference.Y), NearestTurn(Angles.Z, Reference.Z) };
		const FVec3 B = { NearestTurn(Angles.X + 180.0, Reference.X), NearestTurn(180.0 - Angles.Y, Reference.Y), NearestTurn(Angles.Z + 180.0, Reference.Z) };
		const double DistA = std::fabs(A.X - Reference.X) + std::fabs(A.Y - Reference.Y) + std::fabs(A.Z - Reference.Z);
		const double DistB = std::fabs(B.X - Reference.X) + std::fabs(B.Y - Reference.Y) + std::fabs(B.Z - Reference.Z);
		const bool bFlipped = DistB + 1e-6 < DistA;
		if (bOutFlipped)
		{
			*bOutFlipped = bFlipped;
		}
		return bFlipped ? B : A;
	}

	struct FLoopRange
	{
		int First = -1;
		int Last = -1;
		/** Pose mismatch between First and Last, in frames of average motion. Below about 1 is a clean loop. */
		double Mismatch = std::numeric_limits<double>::max();
		bool IsValid() const { return First >= 0; }
	};

	/**
	 * Finds the pair of frames that match best in pose and velocity.
	 * Frames[f] holds the features of frame f (for example bone positions relative to the hips).
	 * Among nearly equal matches the shortest is returned, so a walk gives one cycle and not three.
	 */
	inline FLoopRange FindBestLoop(const std::vector<std::vector<double>>& Frames, int MinLength, int MaxLength)
	{
		FLoopRange Best;
		const int Count = int(Frames.size());
		MinLength = std::max(MinLength, 3);
		if (Count < MinLength + 1)
		{
			return Best;
		}

		const size_t Dim = Frames[0].size();
		std::vector<double> Path(Count, 0.0);
		for (int F = 1; F < Count; ++F)
		{
			double Sum = 0.0;
			for (size_t D = 0; D < Dim; ++D)
			{
				const double Delta = Frames[F][D] - Frames[F - 1][D];
				Sum += Delta * Delta;
			}
			Path[F] = Path[F - 1] + std::sqrt(Sum);
		}
		if (Path[Count - 1] <= 1e-9)
		{
			return Best; // Nothing moves.
		}
		// A clip can hold still for a while. Without a floor those stretches would win on noise alone.
		const double MinSpeed = 0.25 * Path[Count - 1] / double(Count - 1);

		auto Score = [&](int A, int B)
		{
			double Pose = 0.0, Speed = 0.0;
			// One-sided differences inside the range: these are the frames the loop will play.
			for (size_t D = 0; D < Dim; ++D)
			{
				const double P = Frames[B][D] - Frames[A][D];
				const double V = (Frames[B][D] - Frames[B - 1][D]) - (Frames[A + 1][D] - Frames[A][D]);
				Pose += P * P;
				Speed += V * V;
			}
			const double AverageSpeed = (Path[B] - Path[A]) / double(B - A);
			if (AverageSpeed < MinSpeed)
			{
				return std::numeric_limits<double>::max();
			}
			return (std::sqrt(Pose) + std::sqrt(Speed)) / AverageSpeed;
		};

		std::vector<FLoopRange> BestPerLength;
		for (int Length = MinLength; Length <= std::min(MaxLength, Count - 1); ++Length)
		{
			FLoopRange Range;
			for (int A = 0; A + Length < Count; ++A)
			{
				const double S = Score(A, A + Length);
				if (S < Range.Mismatch)
				{
					Range.First = A;
					Range.Last = A + Length;
					Range.Mismatch = S;
				}
			}
			if (Range.IsValid())
			{
				BestPerLength.push_back(Range);
				if (Range.Mismatch < Best.Mismatch)
				{
					Best = Range;
				}
			}
		}

		const double Limit = Best.Mismatch * 1.15 + 0.1;
		for (size_t I = 0; I < BestPerLength.size(); ++I)
		{
			if (BestPerLength[I].Mismatch <= Limit)
			{
				// First length that is good enough; keep walking while its neighbours are still better.
				while (I + 1 < BestPerLength.size() && BestPerLength[I + 1].Mismatch < BestPerLength[I].Mismatch)
				{
					++I;
				}
				return BestPerLength[I];
			}
		}
		return Best;
	}
}
