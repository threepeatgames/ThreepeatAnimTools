// Engine-free tests for the Tatools loop math and automatic layout.
//   g++ -std=c++17 -Wall -Wextra -Werror Tests/core_tests.cpp -o core_tests && ./core_tests
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsBlockingMath.h"
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsLayout.h"
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsLoopMath.h"
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsMotionMath.h"
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsPolishMath.h"

#include <cstdio>

using namespace TatoolsCore;

static int Failures = 0;
#define CHECK(Cond) do { if (!(Cond)) { std::printf("FAILED line %d: %s\n", __LINE__, #Cond); ++Failures; } } while (0)
#define NEAR(A, B, Tol) do { const double VA = (A), VB = (B); if (!(std::fabs(VA - VB) <= (Tol))) { std::printf("FAILED line %d: %s = %g, expected %g\n", __LINE__, #A, VA, VB); ++Failures; } } while (0)

static const double Pi = 3.14159265358979323846;

static std::vector<double> OpenCurve(int N, double Step = 1.0)
{
	std::vector<double> X(N + 1);
	for (int I = 0; I <= N; ++I) X[I] = 10.0 * std::sin(I * Step * 0.21) + 0.4 * I * Step;
	return X;
}

static void TestInertialOffset()
{
	NEAR(InertialOffset(5.0, 1.0, 10.0, 0.0), 5.0, 1e-9);
	NEAR(InertialOffset(5.0, 1.0, 10.0, 10.0), 0.0, 1e-9);
	NEAR((InertialOffset(5.0, 1.0, 10.0, 1e-5) - 5.0) / 1e-5, 1.0, 1e-3);
	NEAR(InertialOffset(5.0, 1.0, 10.0, 9.99), 0.0, 1e-4);
	CHECK(InertialOffset(5.0, 1.0, 0.0, 0.0) == 0.0);
	for (double T = 0.0; T < 20.0; T += 0.25) CHECK(InertialOffset(5.0, -2.0, 20.0, T) > -1e-9); // never swings past zero
}

static void TestScalarLoop()
{
	for (double Share : { 0.0, 0.3, 0.5, 1.0 })
	{
		const std::vector<double> Before = OpenCurve(60);
		std::vector<double> X = Before;
		FLoopOptions O;
		O.BlendFrames = 15.0;
		O.EndShare = Share;
		MakeLoop(X, O);
		NEAR(X[60], X[0], 1e-9);
		NEAR(X[30], Before[30], 1e-9); // the middle is untouched
		if (Share == 1.0) for (int I = 0; I <= 45; ++I) NEAR(X[I], Before[I], 1e-9);
		if (Share == 0.0) for (int I = 15; I <= 60; ++I) NEAR(X[I], Before[I], 1e-9);

		// Sampled finely, so what is left is the velocity jump and not the curve's own acceleration.
		X = OpenCurve(6000, 0.01);
		const double JumpBefore = std::fabs((X[6000] - X[5999]) - (X[1] - X[0]));
		O.BlendFrames = 1500.0;
		MakeLoop(X, O);
		CHECK(std::fabs((X[6000] - X[5999]) - (X[1] - X[0])) < 0.02 * JumpBefore);
	}
}

static void TestTravel()
{
	std::vector<double> X = OpenCurve(60);
	const double Travel = X[60] - X[0];
	FLoopOptions O;
	O.bKeepTravel = true;
	std::vector<double> Kept = X;
	MakeLoop(Kept, O);
	NEAR(Kept[60] - Kept[0], Travel, 1e-9);
	RemoveTravel(X);
	NEAR(X[60], X[0], 1e-9);

	std::vector<double> Short = { 1.0, 2.0 };
	MakeLoop(Short, O);
	CHECK(Short[1] == 2.0);
	std::vector<double> LongBlend = OpenCurve(10);
	O = FLoopOptions();
	O.BlendFrames = 500.0;
	O.EndShare = 0.5;
	MakeLoop(LongBlend, O);
	NEAR(LongBlend[10], LongBlend[0], 1e-9);
}

static double AngleBetween(const FQuat4& A, const FQuat4& B)
{
	const FVec3 V = ToRotationVector(Mul(A, Inverse(B)));
	return std::sqrt(V.X * V.X + V.Y * V.Y + V.Z * V.Z);
}

static void TestQuatLoop()
{
	for (double Share : { 0.0, 0.5, 1.0 })
	{
		std::vector<FQuat4> Q;
		for (int I = 0; I <= 60; ++I)
		{
			FQuat4 V = Mul(FromRotationVector({ 0.02 * I, 0.3 * std::sin(I * 0.2), 0.0 }), FromRotationVector({ 0.0, 0.0, 0.5 * std::cos(I * 0.13) }));
			if (I % 7 == 0) V = { -V.X, -V.Y, -V.Z, -V.W }; // sign flips must not matter
			Q.push_back(V);
		}
		const std::vector<FQuat4> Before = Q;
		const double SeamBefore = AngleBetween(Q[60], Q[0]);
		FLoopOptions O;
		O.BlendFrames = 15.0;
		O.EndShare = Share;
		MakeLoop(Q, O);
		CHECK(SeamBefore > 0.3);
		NEAR(AngleBetween(Q[60], Q[0]), 0.0, 1e-7);
		NEAR(AngleBetween(Q[30], Before[30]), 0.0, 1e-9);
		const FVec3 In = ToRotationVector(Mul(Q[60], Inverse(Q[59]))), Out = ToRotationVector(Mul(Q[1], Inverse(Q[0])));
		CHECK(std::fabs(In.X - Out.X) + std::fabs(In.Y - Out.Y) + std::fabs(In.Z - Out.Z) < 0.03);
	}
}

static FQuat4 EulerToQuat(const FVec3& E)
{
	const double D = Pi / 180.0;
	return Mul(Mul(FromRotationVector({ 0, 0, E.Z * D }), FromRotationVector({ 0, E.Y * D, 0 })), FromRotationVector({ E.X * D, 0, 0 }));
}

static void TestEuler()
{
	NEAR(NearestTurn(359.0, 1.0), -1.0, 1e-9);
	NEAR(NearestTurn(-719.0, 0.0), 1.0, 1e-9);
	bool bFlipped = false;
	const FVec3 A = { 170.0, 95.0, -178.0 }, Ref = { -8.0, 84.0, 4.0 };
	const FVec3 R = NearestEuler(A, Ref, &bFlipped);
	CHECK(bFlipped);
	NEAR(AngleBetween(EulerToQuat(A), EulerToQuat(R)), 0.0, 1e-7);
	CHECK(std::fabs(R.X - Ref.X) + std::fabs(R.Y - Ref.Y) + std::fabs(R.Z - Ref.Z) < 10.0);
	NearestEuler({ 1, 2, 3 }, { 0, 0, 0 }, &bFlipped);
	CHECK(!bFlipped);
}

static void TestFindLoop()
{
	// 20 still frames, then a 32-frame walk cycle for about four cycles.
	std::vector<std::vector<double>> F;
	for (int I = 0; I < 150; ++I)
	{
		const double P = I < 20 ? 0.0 : (I - 20) * 2.0 * Pi / 32.0;
		F.push_back({ 30 * std::sin(P), 30 * std::cos(P), -30 * std::sin(P), 8 * std::sin(2 * P), 0.02 * std::sin(I * 12.9) });
	}
	const FLoopRange R = FindBestLoop(F, 10, 140);
	CHECK(R.IsValid());
	CHECK(R.Last - R.First == 32);
	CHECK(R.First >= 19);
	CHECK(R.Mismatch < 0.5);
	CHECK(!FindBestLoop({ { 0.0 }, { 0.0 }, { 0.0 }, { 0.0 }, { 0.0 }, { 0.0 } }, 3, 5).IsValid());
	CHECK(!FindBestLoop({}, 3, 5).IsValid());
}

static void TestLayout()
{
	FControlInfo C = ClassifyControl("index_metacarpal_l_ctrl");
	CHECK(C.Side == ESide::Left && C.Digit == 1 && C.Segment == 0 && !C.bToe);
	C = ClassifyControl("middle_01_r_ctrl");
	CHECK(C.Side == ESide::Right && C.Digit == 2 && C.Segment == 1);
	C = ClassifyControl("Pinky03_L");
	CHECK(C.Side == ESide::Left && C.Digit == 4 && C.Segment == 3);
	C = ClassifyControl("fourthtoe_02_l_ctrl");
	CHECK(C.bToe && C.Digit == 3 && C.Segment == 2);
	CHECK(ClassifyControl("spine_01_ctrl").Digit == -1);
	CHECK(ClassifyControl("ring_ctrl").Digit == -1);
	CHECK(ClassifyControl("foot_r_ik_ctrl").Side == ESide::Right);
	CHECK(ClassifyControl("Foot_1/LeftFoot_heel_ctrl").Side == ESide::Left);
	C = ClassifyControl("L Index/FK 0");
	CHECK(C.Side == ESide::Left && C.Digit == 1 && C.Segment == 0);
	CHECK(ClassifyControl("L Arm/FK 1").Digit == -1 && ClassifyControl("Spine/FK 1").Digit == -1);
	CHECK(ClassifyControl("L Arm/IK").Side == ESide::Left && MirrorSide("L Arm/IK") == "R Arm/IK");
	CHECK(ClassifyControl("Arm_1/hand_r_ctrl").Side == ESide::Right);
	C = ClassifyControl("RightHandIndex2");
	CHECK(C.Side == ESide::Right && C.Digit == 1 && C.Segment == 2);

	// Rigs name their sides in many ways.
	const char* const Pairs[][2] = { { "hand_l_ik_ctrl", "hand_r_ik_ctrl" }, { "L_Thigh_FK_ctrl", "R_Thigh_FK_ctrl" }, { "Arm_L_Fk1_Ctl", "Arm_R_Fk1_Ctl" },
		{ "LeftHandIndex1", "RightHandIndex1" }, { "FrontLeftFoot", "FrontRightFoot" }, { "leg_bk_04_l_pv_ctrl", "leg_bk_04_r_pv_ctrl" }, { "footL", "footR" },
		{ "LFoot_ctrl", "RFoot_ctrl" }, { "foot_l", "foot_r" }, { "Arm.L", "Arm.R" }, { "leg_fl_ctrl", "leg_fr_ctrl" }, { "LEFT_ARM", "RIGHT_ARM" }, { "toe_fr_01_l_ctrl", "toe_fr_01_r_ctrl" } };
	for (const char* const (&Pair)[2] : Pairs)
	{
		CHECK(MirrorSide(Pair[0]) == Pair[1] && MirrorSide(Pair[1]) == Pair[0]);
		CHECK(ClassifyControl(Pair[0]).Side == ESide::Left && ClassifyControl(Pair[1]).Side == ESide::Right);
	}
	for (const char* const Name : { "spine_01_ctrl", "root_ctrl", "tail_ctrl", "bright_ctrl", "upright_ctrl", "head_global_ctrl", "Pelvis_ctrl", "LOD0", "ctrl_FK" })
	{
		CHECK(MirrorSide(Name) == Name && ClassifyControl(Name).Side == ESide::Center);
	}
	bool bGuess = false;
	MirrorSide("hatch_fr_ctrl", &bGuess);
	CHECK(bGuess);
	MirrorSide("hatch_fr_l_ctrl", &bGuess);
	CHECK(!bGuess);

	// The front unless another view is much clearer.
	CHECK(CountOverlaps({ { 0, 0, 22, 22 }, { 10, 10, 22, 22 }, { 40, 0, 22, 22 } }) == 1);
	CHECK(PickView({ 100, 80, 70 }, 180, 40) == 0);
	CHECK(PickView({ 0, 0, 0 }, 180, 40) == 0);
	CHECK(PickView({ 300, 120, 60 }, 90, 80) == 2);
	CHECK(PickView({ 300, 60, 120 }, 90, 80) == 1);
	// But never the front of something long, however the buttons fall.
	CHECK(PickView({ 330, 1180, 700 }, 200, 1760) == 2);
	CHECK(PickView({ 0, 0, 0 }, 100, 200) == 1);

	// 30 controls on top of each other must separate and stay on the canvas.
	std::vector<FLayoutBox> B(30, FLayoutBox{ 500, 400, 26, 26 });
	for (int I = 0; I < 30; ++I) { B[I].X += I % 5; B[I].Y += I % 7; }
	Declutter(B, 1000, 900);
	int Overlaps = 0;
	for (size_t I = 0; I < B.size(); ++I)
	{
		CHECK(B[I].X >= 13 && B[I].X <= 987 && B[I].Y >= 13 && B[I].Y <= 887);
		for (size_t J = I + 1; J < B.size(); ++J)
			Overlaps += std::fabs(B[I].X - B[J].X) < 26 && std::fabs(B[I].Y - B[J].Y) < 26;
	}
	CHECK(Overlaps == 0);
}

static void TestSmooth()
{
	// A 1 Hz movement with 14 Hz shaking at 60 fps, filtered at 6 Hz.
	std::vector<double> X, Clean;
	for (int I = 0; I <= 180; ++I)
	{
		const double T = I / 60.0;
		Clean.push_back(20.0 * std::sin(2.0 * Pi * T) + 15.0 * T);
		X.push_back(Clean.back() + 1.0 * std::sin(2.0 * Pi * 14.0 * T));
	}
	std::vector<double> Y = X;
	SmoothSeries(Y, 6.0, 60.0);
	double ErrorBefore = 0.0, ErrorAfter = 0.0;
	for (size_t I = 0; I < X.size(); ++I)
	{
		ErrorBefore += std::fabs(X[I] - Clean[I]);
		ErrorAfter += std::fabs(Y[I] - Clean[I]);
	}
	CHECK(ErrorAfter < 0.15 * ErrorBefore); // the shaking goes, and the movement is neither delayed nor flattened
	NEAR(Y.front(), X.front(), 0.3);
	NEAR(Y.back(), X.back(), 0.3);

	std::vector<double> Line;
	for (int I = 0; I < 40; ++I) Line.push_back(3.0 * I + 7.0);
	const std::vector<double> LineBefore = Line;
	SmoothSeries(Line, 5.0, 30.0);
	for (size_t I = 0; I < Line.size(); ++I) NEAR(Line[I], LineBefore[I], 0.05);
	SmoothSeries(Line, 100.0, 30.0); // above what the samples hold: no change and no blow-up
	NEAR(Line[20], LineBefore[20], 0.05);

	std::vector<FQuat4> Q;
	for (int I = 0; I < 90; ++I)
	{
		FQuat4 R = FromRotationVector({ 0.0, 0.0, I * 0.05 + 0.02 * ((I % 2) ? 1.0 : -1.0) });
		if (I % 3 == 0) R = { -R.X, -R.Y, -R.Z, -R.W }; // the same rotation with the other sign
		Q.push_back(R);
	}
	SmoothSeries(Q, 4.0, 30.0);
	for (int I = 10; I < 80; ++I) NEAR(ToRotationVector(Mul(Q[size_t(I)], Inverse(Q[size_t(I - 1)]))).Z, 0.05, 0.005);
}

static void TestFootLock()
{
	// Two steps: planted with a slow slide, then a swing.
	std::vector<FVec3> P;
	double X = 0.0;
	for (int Step = 0; Step < 2; ++Step)
	{
		for (int I = 0; I < 15; ++I) { P.push_back({ X, 2.0, 0.1 * (I % 2) }); X += 0.2; }
		for (int I = 0; I < 15; ++I) { const double T = (I + 1) / 16.0; P.push_back({ X + 60.0 * T, 2.0, 15.0 * std::sin(Pi * T) }); }
		X += 60.0;
	}
	const std::vector<FContact> C = FindContacts(P, 30.0, FContactOptions());
	CHECK(C.size() == 2);
	if (C.size() != 2) return;
	CHECK(C[0].First == 0 && C[0].Last >= 12 && C[0].Last <= 15);
	const std::vector<FVec3> O = LockOffsets(P, C, 6.0);
	for (const FContact& Contact : C)
	{
		for (int I = Contact.First; I <= Contact.Last; ++I)
		{
			NEAR(P[size_t(I)].X + O[size_t(I)].X, P[size_t(Contact.First)].X + O[size_t(Contact.First)].X, 1e-9);
		}
	}
	NEAR(O[22].X, 0.0, 1e-9); // the middle of the swing is as animated
	double Worst = 0.0;
	for (size_t I = 1; I < P.size(); ++I)
	{
		Worst = std::max(Worst, std::fabs((O[I].X - O[I - 1].X)));
	}
	CHECK(Worst < 3.0); // no pops where a hold starts or ends
	CHECK(FindContacts({}, 30.0, FContactOptions()).empty());
}

/** Two feet that take turns: half of each cycle planted, half swinging. The body travels at Speed, the legs step at StepSpeed. */
static std::vector<std::vector<FVec3>> MakeWalk(double Speed, double StepSpeed)
{
	std::vector<std::vector<FVec3>> Feet(2);
	const int Half = 15;
	for (int F = 0; F < 2; ++F)
	{
		for (int I = 0; I < 90; ++I)
		{
			const int Phase = (I + F * Half) % (2 * Half);
			const double Reach = StepSpeed * Half / 30.0; // How far the body moves over a planted foot.
			const double T = (Phase - Half) / double(Half);
			const double InBody = Phase < Half ? Reach * (0.5 - Phase / double(Half)) : Reach * (-0.5 + T * T * (3.0 - 2.0 * T));
			Feet[size_t(F)].push_back({ Speed * I / 30.0 + InBody, F * 20.0, Phase < Half ? 0.3 * (I % 2) : 15.0 * std::sin(Pi * T) });
		}
	}
	return Feet;
}

static void TestFitContacts()
{
	// Legs that match the travel: nothing changes. Travel at twice or half the speed of the legs: every step is found.
	for (const double StepSpeed : { 300.0, 150.0, 600.0 })
	{
		const std::vector<std::vector<FVec3>> Feet = MakeWalk(300.0, StepSpeed);
		const FContactFit Fit = FitContacts(Feet, 30.0, FContactOptions());
		NEAR(Fit.Slide, 1.0 - StepSpeed / 300.0, 0.08);
		CHECK(Fit.Drift.empty() == (StepSpeed == 300.0));
		for (int F = 0; F < 2; ++F)
		{
			const std::vector<FVec3>& P = Feet[size_t(F)];
			const std::vector<FContact> C = FindContacts(P, 30.0, Fit.Options, Fit.Drift);
			CHECK(C.size() >= 3);
			CHECK(StepSpeed == 300.0 || FindContacts(P, 30.0, FContactOptions()).empty());
			const std::vector<FVec3> O = LockOffsets(P, C, 4.5);
			for (const FContact& Contact : C)
			{
				CHECK(Contact.Last - Contact.First >= 9 || Contact.First == 0 || Contact.Last == 89);
				for (int I = Contact.First; I <= Contact.Last; ++I)
				{
					CHECK((I + F * 15) % 30 <= 16 || (I + F * 15) % 30 >= 29); // only planted frames, give or take one
					NEAR(P[size_t(I)].X + O[size_t(I)].X, P[size_t(Contact.First)].X + O[size_t(Contact.First)].X, 1e-9);
				}
			}
		}
	}
	// The slide is measured, not rounded to the nearest guess, or the travel comes out too short.
	for (const double Slide : { 0.27, 0.33, 0.41, 0.48 })
	{
		NEAR(FitContacts(MakeWalk(300.0, 300.0 * (1.0 - Slide)), 30.0, FContactOptions()).Slide, Slide, 0.01);
	}
	// A walk on the spot has no planted feet, and standing still has no slide.
	const std::vector<std::vector<FVec3>> InPlace = MakeWalk(0.0, 300.0);
	const FContactFit Fit = FitContacts(InPlace, 30.0, FContactOptions());
	CHECK(Fit.Drift.empty() && FindContacts(InPlace[0], 30.0, Fit.Options, Fit.Drift).empty());
	const std::vector<std::vector<FVec3>> Still(2, std::vector<FVec3>(40, FVec3{ 5.0, 0.0, 2.0 }));
	CHECK(FitContacts(Still, 30.0, FContactOptions()).Drift.empty());
	CHECK(FindContacts(Still[0], 30.0, FContactOptions()).size() == 1);
	CHECK(FitContacts({}, 30.0, FContactOptions()).Drift.empty());
	CHECK(FitContacts({ Still[0], {} }, 30.0, FContactOptions()).Drift.empty());
}

static void TestMatchTravel()
{
	// Travel at twice or half the speed of the legs. Turned: the same walk along a quarter circle.
	for (const double StepSpeed : { 150.0, 600.0 })
	{
		for (const double Turned : { 0.0, 0.5 * Pi })
		{
			std::vector<std::vector<FVec3>> Feet = MakeWalk(300.0, StepSpeed);
			const int Count = int(Feet[0].size());
			std::vector<FVec3> Body(static_cast<size_t>(Count));
			for (int I = 0; I < Count; ++I)
			{
				const double A = Turned * I / double(Count - 1), Along = 300.0 * I / 30.0;
				const double Radius = Turned > 0.0 ? 300.0 * (Count - 1) / 30.0 / Turned : 0.0;
				FVec3& B = Body[size_t(I)];
				B = Turned > 0.0 ? FVec3{ Radius * std::sin(A), Radius * (1.0 - std::cos(A)), 90.0 } : FVec3{ Along, 0.0, 90.0 };
				for (std::vector<FVec3>& Foot : Feet)
				{
					FVec3& P = Foot[size_t(I)];
					const double X = P.X - Along, Y = P.Y - 10.0;
					P = { B.X + X * std::cos(A) - Y * std::sin(A), B.Y + X * std::sin(A) + Y * std::cos(A), P.Z };
				}
			}
			const FContactFit Fit = FitContacts(Feet, 30.0, FContactOptions());
			const std::vector<FVec3> O = MatchTravel(Fit, 30.0);
			CHECK(int(O.size()) == Count);
			if (int(O.size()) != Count) continue;
			NEAR(O[0].X, 0.0, 1e-12); // starts where it did
			NEAR(O[0].Y, 0.0, 1e-12);
			double Before = 0.0, After = 0.0, MovedAlone = 0.0, MovedMatched = 0.0;
			int Frames = 0;
			for (const std::vector<FVec3>& P : Feet)
			{
				std::vector<FVec3> Q = P;
				for (int I = 0; I < Count; ++I)
				{
					NEAR(O[size_t(I)].Z, 0.0, 1e-12); // height is kept
					Q[size_t(I)].X += O[size_t(I)].X;
					Q[size_t(I)].Y += O[size_t(I)].Y;
				}
				const std::vector<FContact> C = FindContacts(P, 30.0, Fit.Options, Fit.Drift);
				for (const FContact& Contact : C)
				{
					for (int I = Contact.First + 2; I <= Contact.Last - 2; ++I)
					{
						Before += Length(VelocityAt(P, I, 30.0));
						After += Length(VelocityAt(Q, I, 30.0));
						++Frames;
					}
				}
				const std::vector<FVec3> Alone = LockOffsets(P, C, 4.5), Matched = LockOffsets(Q, C, 4.5);
				for (int I = 0; I < Count; ++I)
				{
					MovedAlone = std::max(MovedAlone, Length(Alone[size_t(I)]));
					MovedMatched = std::max(MovedMatched, Length(Matched[size_t(I)]));
				}
			}
			CHECK(Frames > 0 && After < 0.2 * Before);
			CHECK(MovedMatched < 0.4 * MovedAlone); // so the legs hardly have to stretch
			// The body carries the travel. A foot on the ground beside the path does not.
			const std::vector<FVec3> Drift = PathOf(Fit.Drift, 30.0);
			NEAR(TravelShare(Body, Drift) * Fit.Slide, 1.0, 0.1);
			NEAR(TravelShare(std::vector<FVec3>(size_t(Count), FVec3{ 7.0, 3.0, 0.0 }), Drift), 0.0, 1e-9);
		}
	}
	// Clean steps, a walk on the spot and nothing at all are left alone.
	CHECK(MatchTravel(FitContacts(MakeWalk(300.0, 300.0), 30.0, FContactOptions()), 30.0).empty());
	CHECK(MatchTravel(FitContacts(MakeWalk(0.0, 300.0), 30.0, FContactOptions()), 30.0).empty());
	CHECK(MatchTravel(FContactFit(), 30.0).empty());
	NEAR(TravelShare({}, {}), 0.0, 1e-12);
	// A full circle ends where it began, and still counts as travel.
	std::vector<FVec3> Circle;
	for (int I = 0; I <= 60; ++I) Circle.push_back({ 100.0 * std::sin(2.0 * Pi * I / 60.0), 100.0 * std::cos(2.0 * Pi * I / 60.0), 0.0 });
	NEAR(TravelShare(Circle, Circle), 1.0, 1e-9);
}

static void TestLineUp()
{
	const FQuat4 Lean = FromRotationVector({ 0.3, 0.1, 0.0 });
	const FQuat4 ClipRot = Mul(FromRotationVector({ 0.0, 0.0, 0.4 }), Lean);
	const FQuat4 Wanted = Mul(FromRotationVector({ 0.0, 0.0, -2.0 }), Lean);
	const FPlacement Place = LineUp({ 120.0, -40.0, 95.0 }, ClipRot, { 10.0, 20.0, 90.0 }, Wanted);
	NEAR(std::cos(Place.Yaw), std::cos(-2.4), 1e-9);
	NEAR(std::sin(Place.Yaw), std::sin(-2.4), 1e-9);
	const FVec3 Hips = Place.Apply({ 120.0, -40.0, 95.0 });
	NEAR(Hips.X, 10.0, 1e-9);
	NEAR(Hips.Y, 20.0, 1e-9);
	NEAR(Hips.Z, 95.0, 1e-9); // height belongs to the clip
}

static FVec3 Turn(const FQuat4& Q, const FVec3& V)
{
	const FQuat4 R = Mul(Mul(Q, { V.X, V.Y, V.Z, 0.0 }), Inverse(Q));
	return { R.X, R.Y, R.Z };
}

static FMat3 ToFrame(const FQuat4& Q, double Sign)
{
	FMat3 M;
	M.Axis[0] = Turn(Q, { Sign, 0, 0 });
	M.Axis[1] = Turn(Q, { 0, Sign, 0 });
	M.Axis[2] = Turn(Q, { 0, 0, Sign });
	return M;
}

static void TestMirror()
{
	// Two rest frames that are not mirror images, the second also with negative scale, as some rigs have.
	const FQuat4 A = FromRotationVector({ 0.3, -0.8, 1.1 }), B = FromRotationVector({ -1.0, 0.2, 0.6 });
	for (double Sign : { 1.0, -1.0 })
	{
		const FMat3 FA = ToFrame(A, 1.0), FB = ToFrame(B, Sign);
		const FMirrorMap Map = FMirrorMap::Make(FA, FB, 0);
		const FMirrorMap Back = FMirrorMap::Make(FB, FA, 0);
		const FQuat4 Q = FromRotationVector({ 0.5, 0.4, -0.7 });
		const FVec3 V = { 3.0, -2.0, 5.0 };

		// The offset, seen in the character's space, must be the mirror image.
		auto ToWorld = [](const FMat3& F, const FVec3& P) { return FVec3{
			F.Axis[0].X * P.X + F.Axis[1].X * P.Y + F.Axis[2].X * P.Z,
			F.Axis[0].Y * P.X + F.Axis[1].Y * P.Y + F.Axis[2].Y * P.Z,
			F.Axis[0].Z * P.X + F.Axis[1].Z * P.Y + F.Axis[2].Z * P.Z }; };
		const FVec3 W = ToWorld(FA, V), WM = ToWorld(FB, Map.Vector(V));
		NEAR(WM.X, -W.X, 1e-9);
		NEAR(WM.Y, W.Y, 1e-9);
		NEAR(WM.Z, W.Z, 1e-9);

		// Rotating then mirroring equals mirroring then rotating.
		const FVec3 R1 = Map.Vector(Turn(Q, V)), R2 = Turn(Map.Rotation(Q), Map.Vector(V));
		NEAR(R1.X, R2.X, 1e-9);
		NEAR(R1.Y, R2.Y, 1e-9);
		NEAR(R1.Z, R2.Z, 1e-9);

		// Twice is the original.
		NEAR(Back.Vector(Map.Vector(V)).Y, V.Y, 1e-9);
		NEAR(Back.Rotation(Map.Rotation(Q)).Z, Q.Z, 1e-9);
	}
}

static void TestBlocking()
{
	// The hand was keyed a frame late on the second pose, and not at all on the third.
	std::vector<FBlockPose> Poses = FindPoses({ { 0, 12, 24 }, { 0, 12, 24 }, { 0, 13 } });
	CHECK(Poses.size() == 3);
	NEAR(Poses[1].Frame, 12.0, 0.0);
	NEAR(Poses[1].Last, 13.0, 0.0);
	const std::vector<double> Hand = ValuesAtPoses({ 0, 13 }, { 5, 7 }, 5, Poses);
	NEAR(Hand[0], 5.0, 0.0);
	NEAR(Hand[1], 7.0, 0.0);
	NEAR(Hand[2], 7.0, 0.0); // still held
	NEAR(ValuesAtPoses({ 12 }, { 3 }, 9, Poses)[0], 9.0, 0.0); // before its first key
	CHECK(FindPoses({ { 4, 5, 6 }, { 4, 5, 6 } }).size() == 3); // frame by frame on purpose
	CHECK(FindPoses({}).empty());


	CHECK(MoveFrames(100, 24, 1) > MoveFrames(10, 24, 1));
	NEAR(MoveFrames(50, 24, 2), 0.5 * MoveFrames(50, 24, 1), 1e-9);
	NEAR(LeaveFrame(0, 24, 9.5, 3), 14.0, 1e-9);
	CHECK(LeaveFrame(0, 10, 9.5, 3) < 0.0);
	CHECK(LeaveFrame(0, 8, 20, 3) < 0.0);
}

/** Holds at 0, moves to 100 between two frames, and holds there. */
static FPolishPath OneMove(int Leave, int Arrive, int Last)
{
	FPolishPath Path;
	for (std::vector<double>& Axis : Path.Axis) Axis.assign(size_t(Last + 1), 0.0);
	for (int F = 0; F <= Last; ++F) Path.Axis[0][F] = 100.0 * SmoothStep5(double(F - Leave) / (Arrive - Leave));
	return Path;
}

static double BiggestJolt(const std::vector<double>& X)
{
	double Result = 0.0;
	for (size_t I = 2; I < X.size(); ++I) Result = std::max(Result, std::fabs(X[I] - 2.0 * X[I - 1] + X[I - 2]));
	return Result;
}

static void TestMoves()
{
	// The keys that Blocking to spline leaves behind: pose, leave, pose, end. The hold drifts 3%.
	FPolishPath Path = OneMove(20, 32, 60);
	for (int F = 0; F <= 20; ++F) Path.Axis[0][F] = 3.0 * F / 20.0;
	std::vector<FPolishMove> Moves = FindMoves(Path, { 0, 20, 32, 60 });
	CHECK(Moves.size() == 1 && Moves[0].Start == 20 && Moves[0].End == 32 && Moves[0].Hold == 20);

	// The same motion with a key on every frame finds about the same move.
	Path = OneMove(20, 32, 60);
	Moves = FindMoves(Path, FindTurningFrames(Path, 30.0));
	CHECK(Moves.size() == 1);
	if (Moves.size() == 1)
	{
		NEAR(Moves[0].Start, 20, 2);
		NEAR(Moves[0].End, 32, 2);
		CHECK(CanAnticipate(Moves[0]));
	}

	// A swing back and forth has no holds, so nothing to wind up in. It turns at every quarter wave.
	for (int F = 0; F <= 60; ++F) Path.Axis[0][F] = 50.0 * std::cos(Pi * F / 15.0);
	const std::vector<int> Turns = FindTurningFrames(Path, 30.0);
	Moves = FindMoves(Path, Turns);
	CHECK(Moves.size() == 4);
	for (const FPolishMove& Move : Moves)
	{
		CHECK(!CanAnticipate(Move));
		NEAR(Move.Start % 15, Move.Start % 15 > 7 ? 14 : 0, 1);
		CHECK(Move.RunEnd == Move.End);
	}

	// Passing through a pose on the way counts as one long run.
	Path = OneMove(10, 30, 40);
	Moves = FindMoves(Path, { 0, 10, 20, 30, 40 });
	CHECK(Moves.size() == 2 && Moves[0].RunEnd == 30 && Moves[1].Hold == 0);

	// Nothing moves.
	Path = OneMove(10, 30, 40);
	Path.Axis[0].assign(41, 7.0);
	CHECK(FindMoves(Path, FindTurningFrames(Path, 30.0)).empty());
}

static void TestAnticipation()
{
	const FPolishPath Path = OneMove(20, 32, 60);
	FPolishMove Move;
	Move.Start = 20;
	Move.End = Move.RunEnd = 32;
	Move.Hold = 20;
	FPolishPath Out = Path;
	AddAnticipation(Out, Path, Move, 0.2, 6.0);
	for (int F = 0; F <= 14; ++F) NEAR(Out.Axis[0][F], 0.0, 1e-9);
	NEAR(Out.Axis[0][20], -20.0, 1e-9);
	for (int F = 32; F <= 60; ++F) NEAR(Out.Axis[0][F], 100.0, 1e-9); // arrives on the same frame

	Move.Hold = 3; // half the time, so half the size
	Out = Path;
	AddAnticipation(Out, Path, Move, 0.2, 6.0);
	NEAR(Out.Axis[0][17], 0.0, 1e-9);
	NEAR(Out.Axis[0][20], -10.0, 1e-9);

	Move.Hold = 0;
	Out = Path;
	AddAnticipation(Out, Path, Move, 0.2, 6.0);
	for (int F = 0; F <= 60; ++F) NEAR(Out.Axis[0][F], Path.Axis[0][F], 0.0);
}

static void TestArcs()
{
	// From (50, -50) to (50, 50) around a shoulder at the origin: a quarter circle with radius 70.7.
	FPolishPath Path = OneMove(0, 20, 20);
	for (int F = 0; F <= 20; ++F)
	{
		Path.Axis[1][F] = Path.Axis[0][F] - 50.0;
		Path.Axis[0][F] = 50.0;
	}
	FPolishMove Move;
	Move.End = Move.RunEnd = 20;
	const std::vector<FVec3> Shoulder(21);
	FPolishPath Out = Path;
	AddSwing(Out, Path, Move, Shoulder, 1.0);
	for (int F = 0; F <= 20; ++F) CHECK(std::hypot(Out.Axis[0][F], Out.Axis[1][F]) <= std::hypot(50.0, 50.0) + 1e-9); // never out of reach
	NEAR(Out.Axis[0][10], std::hypot(50.0, 50.0), 1e-6);
	NEAR(Out.Axis[0][0], 50.0, 1e-9);
	NEAR(Out.Axis[1][20], 50.0, 1e-9);
	CHECK(BiggestJolt(Out.Axis[0]) < 1.8 * BiggestJolt(Path.Axis[1])); // eases in and out with the move

	// Passing through both poses at full speed: the arc may not turn sharply in the pose.
	FPolishPath Through = Path;
	for (int F = 0; F <= 20; ++F) Through.Axis[1][F] = -50.0 + 5.0 * F;
	for (std::vector<double>& Axis : Through.Axis) Axis.insert(Axis.begin(), 5, Axis.front()), Axis.insert(Axis.end(), 5, Axis.back());
	for (int F = 0; F <= 30; ++F) Through.Axis[1][F] = -75.0 + 5.0 * F;
	FPolishMove Middle;
	Middle.Start = 5;
	Middle.End = Middle.RunEnd = 25;
	CHECK(!IsAtRest(Through, Middle, 5) && !IsAtRest(Through, Middle, 25) && IsAtRest(Path, Move, 0));
	FPolishPath Bent = Through;
	AddSwing(Bent, Through, Middle, std::vector<FVec3>(31), 1.0);
	NEAR(Bent.Axis[0][6], 50.0, 0.2);
	NEAR(Bent.Axis[0][24], 50.0, 0.2);
	CHECK(Bent.Axis[0][15] > 70.0);

	// A punch away from the shoulder stays straight, and so does something that swings already.
	for (int F = 0; F <= 20; ++F) Path.Axis[1][F] = 0.0, Path.Axis[0][F] = 20.0 + 2.0 * F;
	Out = Path;
	NEAR(AddSwing(Out, Path, Move, Shoulder, 1.0), 0.0, 1e-9);
	for (int F = 0; F <= 20; ++F) Path.Axis[0][F] = 60.0 * std::cos(0.05 * F), Path.Axis[1][F] = 60.0 * std::sin(0.05 * F);
	Out = Path;
	NEAR(AddSwing(Out, Path, Move, Shoulder, 1.0), 0.0, 1e-9);

	const FPolishPath Line = OneMove(0, 20, 20);
	Out = Line;
	NEAR(AddBow(Out, Line, Move, std::vector<FVec3>(21, FVec3{ 0.0, 0.0, -1.0 }), 0.4), 10.0, 1e-6);
	NEAR(Out.Axis[2][10], -10.0, 1e-6);
	NEAR(Out.Axis[2][20], 0.0, 1e-9);
}

static void TestOverlap()
{
	const std::vector<double> X = OneMove(10, 22, 80).Axis[0];
	auto Halfway = [](const std::vector<double>& V) { size_t I = 0; while (V[I] < 50.0) ++I; return double(I) - (V[I] - 50.0) / (V[I] - V[I - 1]); };
	auto Highest = [](const std::vector<double>& V) { return *std::max_element(V.begin(), V.end()); };
	std::vector<double> Tight = X, Loose = X, Late = X;
	AddDrag(Tight, 3.0, 0.0);
	AddDrag(Loose, 3.0, 1.0);
	AddDrag(Late, 6.0, 0.0);
	NEAR(Halfway(Tight) - Halfway(X), 3.0, 0.75);
	CHECK(Halfway(Late) > Halfway(Tight) + 2.0);
	CHECK(Highest(Tight) < 100.5);
	CHECK(Highest(Loose) > 104.0 && Highest(Loose) < 125.0);
	for (const std::vector<double>* V : { &Tight, &Loose, &Late })
	{
		NEAR((*V)[0], 0.0, 1e-9);
		NEAR((*V)[60], 100.0, 0.5); // settled on the pose
		NEAR(V->back(), X.back(), 1e-9);
		CHECK(BiggestJolt(*V) < 1.5 * BiggestJolt(X));
	}
	std::vector<double> Same = X;
	AddDrag(Same, 0.0, 1.0);
	CHECK(Same == X);

	// Still moving when the range ends: it has to meet the keys after it.
	std::vector<double> Ramp(41);
	for (int F = 0; F <= 40; ++F) Ramp[F] = 5.0 * F;
	std::vector<double> Behind = Ramp;
	AddDrag(Behind, 3.0, 0.5);
	NEAR(Behind[20], 5.0 * 20 - 5.0 * 3.0 * 2.0 * 0.675 / 1.675, 1.0);
	NEAR(Behind[40], 200.0, 1e-9);
	NEAR(Behind[1], 5.0, 2.0); // and it leaves the start without a jump
}

int main()
{
	TestMoves();
	TestAnticipation();
	TestArcs();
	TestOverlap();
	TestBlocking();
	TestInertialOffset();
	TestScalarLoop();
	TestTravel();
	TestQuatLoop();
	TestEuler();
	TestFindLoop();
	TestLayout();
	TestSmooth();
	TestFootLock();
	TestFitContacts();
	TestMatchTravel();
	TestLineUp();
	TestMirror();
	if (Failures) std::printf("%d checks failed\n", Failures); else std::printf("all core tests passed\n");
	return Failures ? 1 : 0;
}
