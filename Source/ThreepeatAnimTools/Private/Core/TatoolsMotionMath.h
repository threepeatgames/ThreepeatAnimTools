// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

/**
 * Clean-up and pose math: mocap smoothing, foot lock, placing a clip, and mirroring.
 * No Unreal dependencies, like TatoolsLoopMath.h, so Tests/core_tests.cpp can check it in CI.
 */

#include "TatoolsLoopMath.h"

namespace TatoolsCore
{
	// ---------------------------------------------------------------- Smoothing

	/**
	 * Low-pass filter that adds no delay: a second-order Butterworth run forward and then backward.
	 * The usual filter for motion capture. Movement slower than CutoffHz stays, faster shaking goes.
	 */
	inline void SmoothSeries(std::vector<double>& X, double CutoffHz, double FramesPerSecond)
	{
		const int Count = int(X.size());
		if (Count < 4 || CutoffHz <= 0.0 || FramesPerSecond <= 0.0)
		{
			return;
		}
		// Two passes lower the cutoff, so aim higher. Stay below the highest frequency the samples can hold.
		const double Cutoff = CutoffHz / 0.802;
		if (Cutoff >= 0.49 * FramesPerSecond)
		{
			return;
		}
		const double Pi = 3.14159265358979323846;
		const double W = std::tan(Pi * Cutoff / FramesPerSecond);
		const double K = std::sqrt(2.0) * W;
		const double B0 = W * W / (1.0 + K + W * W);
		const double A1 = 2.0 * (W * W - 1.0) / (1.0 + K + W * W);
		const double A2 = (1.0 - K + W * W) / (1.0 + K + W * W);

		// Continue the motion past both ends by point reflection, so the filter settles before the real data.
		const int Pad = std::min(Count - 1, int(std::ceil(3.0 * FramesPerSecond / Cutoff)));
		std::vector<double> Y;
		Y.reserve(size_t(Count + 2 * Pad));
		for (int I = Pad; I > 0; --I) Y.push_back(2.0 * X.front() - X[size_t(I)]);
		Y.insert(Y.end(), X.begin(), X.end());
		for (int I = 1; I <= Pad; ++I) Y.push_back(2.0 * X.back() - X[size_t(Count - 1 - I)]);

		for (int Pass = 0; Pass < 2; ++Pass)
		{
			double X1 = Y[0], X2 = Y[0], Y1 = Y[0], Y2 = Y[0];
			for (double& Value : Y)
			{
				const double In = Value;
				Value = B0 * (In + 2.0 * X1 + X2) - A1 * Y1 - A2 * Y2;
				X2 = X1;
				X1 = In;
				Y2 = Y1;
				Y1 = Value;
			}
			std::reverse(Y.begin(), Y.end());
		}
		std::copy(Y.begin() + Pad, Y.begin() + Pad + Count, X.begin());
	}

	/** Smooths rotations. Works on quaternion components with a consistent sign, then normalizes. */
	inline void SmoothSeries(std::vector<FQuat4>& Q, double CutoffHz, double FramesPerSecond)
	{
		std::vector<double> C[4];
		for (size_t I = 0; I < Q.size(); ++I)
		{
			if (I > 0 && Q[I].X * Q[I - 1].X + Q[I].Y * Q[I - 1].Y + Q[I].Z * Q[I - 1].Z + Q[I].W * Q[I - 1].W < 0.0)
			{
				Q[I] = { -Q[I].X, -Q[I].Y, -Q[I].Z, -Q[I].W };
			}
			C[0].push_back(Q[I].X);
			C[1].push_back(Q[I].Y);
			C[2].push_back(Q[I].Z);
			C[3].push_back(Q[I].W);
		}
		for (std::vector<double>& Component : C)
		{
			SmoothSeries(Component, CutoffHz, FramesPerSecond);
		}
		for (size_t I = 0; I < Q.size(); ++I)
		{
			const double Length = std::sqrt(C[0][I] * C[0][I] + C[1][I] * C[1][I] + C[2][I] * C[2][I] + C[3][I] * C[3][I]);
			if (Length > 1e-6)
			{
				Q[I] = { C[0][I] / Length, C[1][I] / Length, C[2][I] / Length, C[3][I] / Length };
			}
		}
	}

	// ---------------------------------------------------------------- Foot lock

	struct FContactOptions
	{
		/** A planted foot moves slower than this. Units per second. */
		double MaxSpeed = 20.0;
		/** And is no higher than this above its lowest point. Units. */
		double MaxHeight = 5.0;
		/** Shorter contacts are ignored. */
		int MinFrames = 3;
		/** Interruptions up to this long are bridged. */
		int MaxGap = 2;
	};

	struct FContact
	{
		int First = 0;
		int Last = 0;
	};

	/** Finds when a foot is planted. Z is up. */
	inline std::vector<FContact> FindContacts(const std::vector<FVec3>& P, double FramesPerSecond, const FContactOptions& Options)
	{
		std::vector<FContact> Result;
		const int Count = int(P.size());
		if (Count < 3)
		{
			return Result;
		}
		double Lowest = P[0].Z;
		for (const FVec3& Point : P)
		{
			Lowest = std::min(Lowest, Point.Z);
		}
		for (int I = 0; I < Count; ++I)
		{
			const FVec3& A = P[size_t(std::max(0, I - 1))];
			const FVec3& B = P[size_t(std::min(Count - 1, I + 1))];
			const double Frames = double(std::min(Count - 1, I + 1) - std::max(0, I - 1));
			const double DX = B.X - A.X, DY = B.Y - A.Y, DZ = B.Z - A.Z;
			const double Speed = std::sqrt(DX * DX + DY * DY + DZ * DZ) / Frames * FramesPerSecond;
			if (Speed > Options.MaxSpeed || P[size_t(I)].Z - Lowest > Options.MaxHeight)
			{
				continue;
			}
			if (!Result.empty() && I - Result.back().Last - 1 <= Options.MaxGap)
			{
				Result.back().Last = I;
			}
			else
			{
				Result.push_back({ I, I });
			}
		}
		Result.erase(std::remove_if(Result.begin(), Result.end(), [&Options](const FContact& C) { return C.Last - C.First + 1 < Options.MinFrames; }), Result.end());
		return Result;
	}

	/**
	 * Holds the foot still during each contact, at its average place, and eases in and out of the hold.
	 * Returns what to add to each frame.
	 */
	inline std::vector<FVec3> LockOffsets(const std::vector<FVec3>& P, const std::vector<FContact>& Contacts, double BlendFrames)
	{
		std::vector<FVec3> Offsets(P.size());
		const int Count = int(P.size());
		for (int Axis = 0; Axis < 3; ++Axis)
		{
			auto Get = [&](int I) { const FVec3& V = P[size_t(I)]; return Axis == 0 ? V.X : Axis == 1 ? V.Y : V.Z; };
			auto Add = [&](int I, double Value) { FVec3& V = Offsets[size_t(I)]; (Axis == 0 ? V.X : Axis == 1 ? V.Y : V.Z) += Value; };
			for (size_t C = 0; C < Contacts.size(); ++C)
			{
				const int First = Contacts[C].First, Last = Contacts[C].Last;
				double Held = 0.0;
				for (int I = First; I <= Last; ++I)
				{
					Held += Get(I) / double(Last - First + 1);
				}
				for (int I = First; I <= Last; ++I)
				{
					Add(I, Held - Get(I));
				}
				// Each blend ends before the next contact begins, so holds never disturb one another.
				const int Before = C > 0 ? Contacts[C - 1].Last : -1;
				const int After = C + 1 < Contacts.size() ? Contacts[C + 1].First : Count;
				const double BlendIn = std::min(BlendFrames, double(First - Before));
				const double BlendOut = std::min(BlendFrames, double(After - Last));
				const double SpeedIn = First > 0 ? Get(First) - Get(First - 1) : 0.0;
				const double SpeedOut = Last + 1 < Count ? Get(Last + 1) - Get(Last) : 0.0;
				for (int I = First - 1; I > Before && First - I < BlendIn; --I)
				{
					Add(I, InertialOffset(Held - Get(First), SpeedIn, BlendIn, First - I));
				}
				for (int I = Last + 1; I < After && I - Last < BlendOut; ++I)
				{
					Add(I, InertialOffset(Held - Get(Last), -SpeedOut, BlendOut, I - Last));
				}
			}
		}
		return Offsets;
	}

	// ---------------------------------------------------------------- Placing a clip

	/** Turn about the up axis, then a move over the ground. Height never changes. */
	struct FPlacement
	{
		/** Radians. */
		double Yaw = 0.0;
		double X = 0.0, Y = 0.0;

		FVec3 Apply(const FVec3& P) const
		{
			const double C = std::cos(Yaw), S = std::sin(Yaw);
			return { C * P.X - S * P.Y + X, S * P.X + C * P.Y + Y, P.Z };
		}
	};

	/** The placement that brings the hips at the start of a clip to where the character's hips are, facing the same way. */
	inline FPlacement LineUp(const FVec3& ClipHips, const FQuat4& ClipRotation, const FVec3& WantedHips, const FQuat4& WantedRotation)
	{
		// Only the turn about Z counts: how far the character leans is part of the performance.
		const FQuat4 Delta = Mul(WantedRotation, Inverse(ClipRotation));
		FPlacement Result;
		Result.Yaw = std::fabs(Delta.Z) + std::fabs(Delta.W) < 1e-6 ? 0.0 : 2.0 * std::atan2(Delta.Z, Delta.W);
		const FVec3 Turned = Result.Apply(ClipHips);
		Result.X = WantedHips.X - Turned.X;
		Result.Y = WantedHips.Y - Turned.Y;
		return Result;
	}

	// ---------------------------------------------------------------- Mirroring

	struct FMat3
	{
		/** Columns: where the X, Y and Z axes of the frame point. */
		FVec3 Axis[3];
	};

	inline double Dot(const FVec3& A, const FVec3& B)
	{
		return A.X * B.X + A.Y * B.Y + A.Z * B.Z;
	}

	/**
	 * Converts values of a control into values of the control on the other side, so that the result is the
	 * mirror image. Each control's values are relative to its rest frame, and the two frames need not be
	 * mirror images of each other, which is why flipping signs by hand does not work for every rig.
	 */
	struct FMirrorMap
	{
		FMat3 M;
		double Determinant = 1.0;

		/** Frames are the two controls' rest frames in the character's space. MirrorAxis is its left-right axis: 0, 1 or 2. */
		static FMirrorMap Make(const FMat3& From, const FMat3& To, int MirrorAxis)
		{
			FMirrorMap Result;
			for (int Column = 0; Column < 3; ++Column)
			{
				FVec3 V = From.Axis[Column];
				(MirrorAxis == 0 ? V.X : MirrorAxis == 1 ? V.Y : V.Z) *= -1.0;
				Result.M.Axis[Column] = { Dot(To.Axis[0], V), Dot(To.Axis[1], V), Dot(To.Axis[2], V) };
			}
			const FVec3& A = Result.M.Axis[0];
			const FVec3& B = Result.M.Axis[1];
			const FVec3& C = Result.M.Axis[2];
			const double Det = A.X * (B.Y * C.Z - B.Z * C.Y) - B.X * (A.Y * C.Z - A.Z * C.Y) + C.X * (A.Y * B.Z - A.Z * B.Y);
			Result.Determinant = Det < 0.0 ? -1.0 : 1.0;
			return Result;
		}

		FVec3 Vector(const FVec3& V) const
		{
			return {
				M.Axis[0].X * V.X + M.Axis[1].X * V.Y + M.Axis[2].X * V.Z,
				M.Axis[0].Y * V.X + M.Axis[1].Y * V.Y + M.Axis[2].Y * V.Z,
				M.Axis[0].Z * V.X + M.Axis[1].Z * V.Y + M.Axis[2].Z * V.Z };
		}

		FQuat4 Rotation(const FQuat4& Q) const
		{
			// A rotation axis is a pseudovector, so a reflection also flips its direction.
			const FVec3 V = Vector({ Q.X, Q.Y, Q.Z });
			return { V.X * Determinant, V.Y * Determinant, V.Z * Determinant, Q.W };
		}
	};
}
