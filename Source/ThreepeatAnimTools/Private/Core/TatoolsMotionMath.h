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

	/** Velocity at a frame, measured over Reach frames to each side. Units per second. */
	inline FVec3 VelocityAt(const std::vector<FVec3>& P, int Index, double FramesPerSecond, int Reach = 1)
	{
		const int From = std::max(0, Index - Reach), To = std::min(int(P.size()) - 1, Index + Reach);
		if (To <= From)
		{
			return FVec3();
		}
		const FVec3& A = P[size_t(From)];
		const FVec3& B = P[size_t(To)];
		const double Scale = FramesPerSecond / double(To - From);
		return { (B.X - A.X) * Scale, (B.Y - A.Y) * Scale, (B.Z - A.Z) * Scale };
	}

	inline double Length(const FVec3& V)
	{
		return std::sqrt(V.X * V.X + V.Y * V.Y + V.Z * V.Z);
	}

	inline double GetLowest(const std::vector<FVec3>& P)
	{
		double Lowest = P.empty() ? 0.0 : P[0].Z;
		for (const FVec3& Point : P)
		{
			Lowest = std::min(Lowest, Point.Z);
		}
		return Lowest;
	}

	/** True when a foot moves like a planted one: with Drift, give or take the limits. */
	inline bool IsPlanted(const FVec3& Velocity, const FVec3& Drift, double Height, const FContactOptions& Options)
	{
		const FVec3 Rest = { Velocity.X - Drift.X, Velocity.Y - Drift.Y, Velocity.Z - Drift.Z };
		return Length(Rest) <= Options.MaxSpeed + 0.5 * Length(Drift) && Height <= Options.MaxHeight;
	}

	/** Finds when a foot is planted. Z is up. Drift is how a planted foot moves at each frame, empty for not at all. */
	inline std::vector<FContact> FindContacts(const std::vector<FVec3>& P, double FramesPerSecond, const FContactOptions& Options, const std::vector<FVec3>& Drift = {})
	{
		std::vector<FContact> Result;
		const int Count = int(P.size());
		if (Count < 3)
		{
			return Result;
		}
		const double Lowest = GetLowest(P);
		for (int I = 0; I < Count; ++I)
		{
			if (!IsPlanted(VelocityAt(P, I, FramesPerSecond), Drift.empty() ? FVec3() : Drift[size_t(I)], P[size_t(I)].Z - Lowest, Options))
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

	struct FContactFit
	{
		FContactOptions Options;
		/** The part of the character's travel that planted feet slide along with. 0 when the steps are clean. */
		double Slide = 0.0;
		/** How a planted foot moves at each frame. Empty when the steps are clean. */
		std::vector<FVec3> Drift;
	};

	/**
	 * Works out from the clip how planted feet move. A retargeted character often travels further, or less far, than
	 * its legs step. Then every planted foot slides by the same share of the travel, and no speed limit fits both slow
	 * and fast clips. Takes all feet together, all with the same number of frames. Clean clips keep Defaults.
	 */
	inline FContactFit FitContacts(const std::vector<std::vector<FVec3>>& Feet, double FramesPerSecond, const FContactOptions& Defaults)
	{
		FContactFit Result;
		Result.Options = Defaults;
		const int Count = Feet.empty() ? 0 : int(Feet[0].size());
		double Highest = 0.0;
		for (const std::vector<FVec3>& Foot : Feet)
		{
			if (int(Foot.size()) != Count)
			{
				return Result;
			}
			for (const FVec3& Point : Foot)
			{
				Highest = std::max(Highest, Point.Z - GetLowest(Foot));
			}
		}

		// The feet swing in turn, so the point between them travels with the body.
		std::vector<FVec3> Middle(static_cast<size_t>(Count)), Travel(static_cast<size_t>(Count));
		for (const std::vector<FVec3>& Foot : Feet)
		{
			for (int I = 0; I < Count; ++I)
			{
				Middle[size_t(I)].X += Foot[size_t(I)].X / double(Feet.size());
				Middle[size_t(I)].Y += Foot[size_t(I)].Y / double(Feet.size());
			}
		}
		for (int I = 0; I < Count; ++I)
		{
			Travel[size_t(I)] = VelocityAt(Middle, I, FramesPerSecond, std::max(1, int(0.5 * FramesPerSecond)));
		}

		// Lowered feet spend most of their time planted, so the share of the travel that most of them move with is the slide.
		FContactOptions Near = Defaults;
		Near.MaxHeight = std::max(Defaults.MaxHeight, 0.4 * Highest);
		auto CountPlanted = [&](double Slide)
		{
			int Planted = 0;
			for (const std::vector<FVec3>& Foot : Feet)
			{
				const double Lowest = GetLowest(Foot);
				for (int I = 0; I < Count; ++I)
				{
					const FVec3& T = Travel[size_t(I)];
					const FVec3 V = VelocityAt(Foot, I, FramesPerSecond);
					const FVec3 Rest = { V.X - Slide * T.X, V.Y - Slide * T.Y, V.Z };
					// Standing still says nothing about the slide.
					Planted += Length(T) > 50.0 && Length(Rest) < std::max(Defaults.MaxSpeed, 0.15 * Length(T)) && Foot[size_t(I)].Z - Lowest <= Near.MaxHeight;
				}
			}
			return Planted;
		};
		int Best = std::max(CountPlanted(0.0), Defaults.MinFrames);
		std::vector<double> Ties;
		for (int Percent = 5; Percent <= 100; Percent += 5)
		{
			for (const double Slide : { 0.01 * Percent, -0.01 * Percent })
			{
				if (Slide > 0.7)
				{
					continue; // By then it is the swinging foot that keeps up with the body.
				}
				const int Planted = CountPlanted(Slide);
				if (Planted > Best)
				{
					Best = Planted;
					Ties.clear();
				}
				if (Planted == Best && (Ties.empty() ? Planted > CountPlanted(0.0) : Ties.back() * Slide > 0.0))
				{
					Ties.push_back(Slide);
				}
			}
		}
		// Steady steps fit a few values equally well. The middle one is the best guess.
		Result.Slide = Ties.empty() ? 0.0 : Ties[Ties.size() / 2];
		// Feet roll a little even in a clean clip, and the plain limits are made for that.
		if (std::fabs(Result.Slide) < 0.225)
		{
			Result.Slide = 0.0;
			return Result;
		}

		std::vector<double> Heights;
		for (int I = 0; I < Count; ++I)
		{
			Result.Drift.push_back({ Result.Slide * Travel[size_t(I)].X, Result.Slide * Travel[size_t(I)].Y, 0.0 });
		}
		for (const std::vector<FVec3>& Foot : Feet)
		{
			const double Lowest = GetLowest(Foot);
			for (int I = 0; I < Count; ++I)
			{
				if (IsPlanted(VelocityAt(Foot, I, FramesPerSecond), Result.Drift[size_t(I)], Foot[size_t(I)].Z - Lowest, Near))
				{
					Heights.push_back(Foot[size_t(I)].Z - Lowest);
				}
			}
		}
		// These clips often lose some height too, so planted feet float a little.
		std::sort(Heights.begin(), Heights.end());
		if (!Heights.empty())
		{
			Result.Options.MaxHeight = std::max(Defaults.MaxHeight, Heights[size_t(0.95 * double(Heights.size() - 1))]);
		}

		// So far the slide is only good to find the steps. Feet roll as they land and lift, so measure it in the middle of each.
		std::vector<double> Shares;
		for (const std::vector<FVec3>& Foot : Feet)
		{
			for (const FContact& Contact : FindContacts(Foot, FramesPerSecond, Result.Options, Result.Drift))
			{
				const int Edge = (Contact.Last - Contact.First) / 4;
				for (int I = Contact.First + Edge; I <= Contact.Last - Edge; ++I)
				{
					const FVec3& T = Travel[size_t(I)];
					const FVec3 V = VelocityAt(Foot, I, FramesPerSecond);
					if (Length(T) > 50.0)
					{
						Shares.push_back((V.X * T.X + V.Y * T.Y) / (T.X * T.X + T.Y * T.Y));
					}
				}
			}
		}
		if (!Shares.empty())
		{
			std::sort(Shares.begin(), Shares.end());
			const double Measured = Shares[Shares.size() / 2];
			for (FVec3& Drift : Result.Drift)
			{
				Drift = { Drift.X * Measured / Result.Slide, Drift.Y * Measured / Result.Slide, 0.0 };
			}
			Result.Slide = Measured;
		}
		return Result;
	}

	/** The path that a velocity at each frame adds up to. Starts at zero. */
	inline std::vector<FVec3> PathOf(const std::vector<FVec3>& Velocity, double FramesPerSecond)
	{
		std::vector<FVec3> Path(Velocity.size());
		for (size_t I = 1; I < Velocity.size(); ++I)
		{
			const FVec3& A = Velocity[I - 1];
			const FVec3& B = Velocity[I];
			const FVec3& From = Path[I - 1];
			const double Scale = 0.5 / FramesPerSecond;
			Path[I] = { From.X + (A.X + B.X) * Scale, From.Y + (A.Y + B.Y) * Scale, From.Z + (A.Z + B.Z) * Scale };
		}
		return Path;
	}

	/**
	 * What to add to each frame so that the character travels as far as its legs step, and planted feet stay put.
	 * Moves the whole character, so the pose does not change. Starts at zero, and is empty when the steps are clean.
	 */
	inline std::vector<FVec3> MatchTravel(const FContactFit& Fit, double FramesPerSecond)
	{
		std::vector<FVec3> Offsets = PathOf(Fit.Drift, FramesPerSecond);
		for (FVec3& Offset : Offsets)
		{
			Offset = { -Offset.X, -Offset.Y, 0.0 };
		}
		return Offsets;
	}

	/** How much of a path over the ground goes along with Travel: 1 when it keeps up, 0 when it stays behind. */
	inline double TravelShare(const std::vector<FVec3>& Path, const std::vector<FVec3>& Travel)
	{
		const size_t Count = std::min(Path.size(), Travel.size());
		FVec3 PathMean, TravelMean;
		for (size_t I = 0; I < Count; ++I)
		{
			PathMean.X += Path[I].X / double(Count);
			PathMean.Y += Path[I].Y / double(Count);
			TravelMean.X += Travel[I].X / double(Count);
			TravelMean.Y += Travel[I].Y / double(Count);
		}
		// Compares every frame, not only the ends, so a walk in a circle counts too.
		double Along = 0.0, Total = 0.0;
		for (size_t I = 0; I < Count; ++I)
		{
			const double X = Travel[I].X - TravelMean.X, Y = Travel[I].Y - TravelMean.Y;
			Along += (Path[I].X - PathMean.X) * X + (Path[I].Y - PathMean.Y) * Y;
			Total += X * X + Y * Y;
		}
		return Total > 1e-9 ? Along / Total : 0.0;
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
