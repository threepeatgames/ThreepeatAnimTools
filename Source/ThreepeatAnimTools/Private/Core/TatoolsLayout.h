// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

/**
 * Places picker buttons for a rig Tatools has not seen before.
 * No Unreal dependencies, see TatoolsLoopMath.h.
 */

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace TatoolsCore
{
	enum class ESide { Center, Left, Right };

	struct FControlInfo
	{
		ESide Side = ESide::Center;
		/** 0 thumb to 4 pinky, or -1 when the control is not a finger or toe. */
		int Digit = -1;
		/** 0 metacarpal, 1 to 3 the knuckles, 4 anything else (curl, spread). */
		int Segment = 4;
		bool bToe = false;
	};

	/** Lower-case words of a control name: "index_01_l_ctrl" and "Index01_L_CTRL" both give index, 01, l, ctrl. */
	inline std::vector<std::string> SplitName(const std::string& Name)
	{
		std::vector<std::string> Words;
		std::string Word;
		bool bDigits = false;
		for (const char Ch : Name)
		{
			const unsigned char C = static_cast<unsigned char>(Ch);
			const bool bIsDigit = std::isdigit(C) != 0;
			if (!std::isalnum(C) || (!Word.empty() && bIsDigit != bDigits))
			{
				if (!Word.empty())
				{
					Words.push_back(Word);
				}
				Word.clear();
			}
			if (std::isalnum(C))
			{
				Word.push_back(static_cast<char>(std::tolower(C)));
				bDigits = bIsDigit;
			}
		}
		if (!Word.empty())
		{
			Words.push_back(Word);
		}
		return Words;
	}

	inline FControlInfo ClassifyControl(const std::string& Name)
	{
		static const char* const Fingers[5][2] = { { "thumb", "thumb" }, { "index", "index" }, { "middle", "mid" }, { "ring", "ring" }, { "pinky", "little" } };
		static const char* const Toes[5] = { "bigtoe", "indextoe", "middletoe", "ringtoe", "littletoe" };

		FControlInfo Info;
		for (std::string Word : SplitName(Name.substr(Name.rfind('/') + 1))) // Modular rigs put "Arm_1/" first.
		{
			// "LeftHandIndex1" and "RightFoot_heel_ctrl" have the side stuck to the next word.
			const size_t Stuck = Word.rfind("left", 0) == 0 ? 4 : Word.rfind("right", 0) == 0 ? 5 : 0;
			if (Stuck > 0 && Word.size() > Stuck)
			{
				Info.Side = Stuck == 4 ? ESide::Left : ESide::Right;
				Word = Word.substr(Stuck);
				Word = Word.rfind("hand", 0) == 0 && Word.size() > 4 ? Word.substr(4) : Word;
			}
			if (Word == "l" || Word == "left" || Word == "lf" || Word == "lt")
			{
				Info.Side = ESide::Left;
			}
			else if (Word == "r" || Word == "right" || Word == "rt")
			{
				Info.Side = ESide::Right;
			}
			else if (Word == "metacarpal" || Word == "meta")
			{
				Info.Segment = 0;
			}
			else if (!Word.empty() && std::isdigit(static_cast<unsigned char>(Word[0])) && Word.size() <= 3)
			{
				const int Number = std::stoi(Word);
				if (Number >= 1 && Number <= 3)
				{
					Info.Segment = Number;
				}
			}
			for (int D = 0; D < 5; ++D)
			{
				if (Word == Fingers[D][0] || Word == Fingers[D][1])
				{
					Info.Digit = D;
				}
				else if (Word == Toes[D] || (D == 3 && Word == "fourthtoe") || (D == 4 && Word == "pinkytoe"))
				{
					Info.Digit = D;
					Info.bToe = true;
				}
			}
		}
		if (Info.Side == ESide::Center)
		{
			Info.Digit = -1; // Without a side there is no hand to put it on ("ring_ctrl" may be a real ring).
		}
		return Info;
	}

	struct FLayoutBox
	{
		/** Center. */
		double X = 0.0, Y = 0.0;
		double W = 0.0, H = 0.0;
	};

	/** Pushes overlapping boxes apart along the axis that needs the smaller move, staying inside the area. */
	inline void Declutter(std::vector<FLayoutBox>& Boxes, double AreaW, double AreaH, double Gap = 3.0, int Iterations = 400)
	{
		for (int Pass = 0; Pass < Iterations; ++Pass)
		{
			bool bMoved = false;
			for (size_t I = 0; I < Boxes.size(); ++I)
			{
				for (size_t J = I + 1; J < Boxes.size(); ++J)
				{
					FLayoutBox& A = Boxes[I];
					FLayoutBox& B = Boxes[J];
					const double OverX = (A.W + B.W) * 0.5 + Gap - std::fabs(A.X - B.X);
					const double OverY = (A.H + B.H) * 0.5 + Gap - std::fabs(A.Y - B.Y);
					if (OverX <= 0.01 || OverY <= 0.01)
					{
						continue;
					}
					bMoved = true;
					if (OverX < OverY)
					{
						const double Push = OverX * 0.5 * (A.X <= B.X ? 1.0 : -1.0);
						A.X -= Push;
						B.X += Push;
					}
					else
					{
						const double Push = OverY * 0.5 * (A.Y <= B.Y ? 1.0 : -1.0);
						A.Y -= Push;
						B.Y += Push;
					}
				}
			}
			for (FLayoutBox& Box : Boxes)
			{
				Box.X = std::min(std::max(Box.X, Box.W * 0.5), AreaW - Box.W * 0.5);
				Box.Y = std::min(std::max(Box.Y, Box.H * 0.5), AreaH - Box.H * 0.5);
			}
			if (!bMoved)
			{
				return;
			}
		}
	}
}
