// Engine-free tests for the Tatools loop math and automatic layout.
//   g++ -std=c++17 -Wall -Wextra -Werror Tests/core_tests.cpp -o core_tests && ./core_tests
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsLayout.h"
#include "../Source/ThreepeatAnimTools/Private/Core/TatoolsLoopMath.h"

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

int main()
{
	TestInertialOffset();
	TestScalarLoop();
	TestTravel();
	TestQuatLoop();
	TestEuler();
	TestFindLoop();
	TestLayout();
	if (Failures) std::printf("%d checks failed\n", Failures); else std::printf("all core tests passed\n");
	return Failures ? 1 : 0;
}
