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

	/** The letters in a name that say left or right. */
	struct FSideMark
	{
		size_t Start = 0;
		size_t Length = 0;
		ESide Side = ESide::Center;
	};

	/**
	 * Finds "foot_l_ctrl", "L_Foot", "Arm_L_Fk1", "LeftFoot", "footL" and "LFoot". When a name has none of those, "leg_fl"
	 * and "leg_br" count too, with bOutGuess set: "hatch_fr" can also mean the front one.
	 */
	inline std::vector<FSideMark> FindSideMarks(const std::string& Name, bool* bOutGuess = nullptr)
	{
		auto IsLetter = [&Name](size_t I) { return I < Name.size() && std::isalpha(static_cast<unsigned char>(Name[I])) != 0; };
		auto IsUpper = [&Name](size_t I) { return I < Name.size() && std::isupper(static_cast<unsigned char>(Name[I])) != 0; };
		auto IsLower = [&Name](size_t I) { return I < Name.size() && std::islower(static_cast<unsigned char>(Name[I])) != 0; };
		std::vector<FSideMark> Marks, Guesses;
		for (size_t Start = 0; Start < Name.size(); ++Start)
		{
			if (!IsLetter(Start) || (Start > 0 && IsLetter(Start - 1)))
			{
				continue;
			}
			size_t End = Start;
			std::string Word;
			for (; IsLetter(End); ++End)
			{
				Word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(Name[End]))));
			}
			auto Add = [&](std::vector<FSideMark>& To, size_t At, size_t Length)
			{
				To.push_back({ Start + At, Length, Word[At] == 'l' ? ESide::Left : ESide::Right });
			};
			bool bFound = false;
			for (const std::string Side : { "left", "right" })
			{
				for (size_t At = Word.find(Side); !bFound && At != std::string::npos; At = Word.find(Side, At + 1))
				{
					if (At == 0 || IsUpper(Start + At)) // Not "bright" or "upright".
					{
						Add(Marks, At, Side.size());
						bFound = true;
					}
				}
			}
			if (bFound)
			{
				continue;
			}
			const size_t Last = Word.size() - 1;
			const bool bFirst = Word[0] == 'l' || Word[0] == 'r', bLast = Word[Last] == 'l' || Word[Last] == 'r';
			if (Word == "l" || Word == "r" || Word == "lf" || Word == "rf" || Word == "lt" || Word == "rt")
			{
				Add(Marks, 0, 1);
			}
			else if (Last > 0 && bLast && IsUpper(End - 1) && IsLower(End - 2)) // "footL"
			{
				Add(Marks, Last, 1);
			}
			else if (Last > 1 && bFirst && IsUpper(Start + 1) && IsLower(Start + 2)) // "LFoot"
			{
				Add(Marks, 0, 1);
			}
			else if (Last == 1 && bLast && std::string("fbhr").find(Word[0]) != std::string::npos) // Front, back, hind and rear.
			{
				Add(Guesses, 1, 1);
			}
		}
		if (bOutGuess)
		{
			*bOutGuess = Marks.empty() && !Guesses.empty();
		}
		return Marks.empty() ? Guesses : Marks;
	}

	/** "hand_l_ctrl" to "hand_r_ctrl" and back. Returns the same name when it has no side. */
	inline std::string MirrorSide(const std::string& Name, bool* bOutGuess = nullptr)
	{
		const std::vector<FSideMark> Marks = FindSideMarks(Name, bOutGuess);
		std::string Result = Name;
		for (size_t Index = Marks.size(); Index-- > 0;) // From the end, because "left" and "right" differ in length.
		{
			const FSideMark& Mark = Marks[Index];
			if (Mark.Side != Marks[0].Side)
			{
				continue;
			}
			std::string Other = Mark.Length == 1 ? (Mark.Side == ESide::Left ? "r" : "l") : (Mark.Side == ESide::Left ? "right" : "left");
			for (size_t I = 0; I < Other.size(); ++I)
			{
				if (std::isupper(static_cast<unsigned char>(Name[Mark.Start + (I > 0 ? 1 : 0)])))
				{
					Other[I] = static_cast<char>(std::toupper(static_cast<unsigned char>(Other[I])));
				}
			}
			Result.replace(Mark.Start, Mark.Length, Other);
		}
		return Result;
	}

	inline FControlInfo ClassifyControl(const std::string& Name)
	{
		static const char* const Fingers[5][2] = { { "thumb", "thumb" }, { "index", "index" }, { "middle", "mid" }, { "ring", "ring" }, { "pinky", "little" } };
		static const char* const Toes[5] = { "bigtoe", "indextoe", "middletoe", "ringtoe", "littletoe" };

		FControlInfo Info;
		const std::string Short = Name.substr(Name.rfind('/') + 1); // Modular rigs put "Arm_1/" first.
		std::vector<FSideMark> Marks = FindSideMarks(Short);
		if (Marks.empty())
		{
			Marks = FindSideMarks(Name); // "L Arm/IK" has its side in the module's name.
		}
		Info.Side = Marks.empty() ? ESide::Center : Marks[0].Side;
		for (std::string Word : SplitName(Short))
		{
			// "LeftHandIndex1" and "RightFoot_heel_ctrl" have the side stuck to the next word.
			const size_t Stuck = Word.rfind("left", 0) == 0 ? 4 : Word.rfind("right", 0) == 0 ? 5 : 0;
			if (Stuck > 0 && Word.size() > Stuck)
			{
				Word = Word.substr(Stuck);
				Word = Word.rfind("hand", 0) == 0 && Word.size() > 4 ? Word.substr(4) : Word;
			}
			if (Word == "metacarpal" || Word == "meta")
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
		const size_t Slash = Name.rfind('/');
		if (Info.Digit < 0 && Slash != std::string::npos && Slash > 0)
		{
			// "L Index/FK 0" has its finger in the module's name, and counts the knuckles from 0.
			const FControlInfo Module = ClassifyControl(Name.substr(0, Slash));
			const std::vector<std::string> Words = SplitName(Short);
			if (Module.Digit >= 0 && Words.size() == 2 && Words[0] == "fk" && Words[1].size() == 1 && Words[1][0] <= '3')
			{
				Info.Digit = Module.Digit;
				Info.bToe = Module.bToe;
				Info.Segment = Words[1][0] - '0';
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

	/** How many pairs of buttons cover each other. */
	inline int CountOverlaps(const std::vector<FLayoutBox>& Boxes)
	{
		int Count = 0;
		for (size_t I = 0; I < Boxes.size(); ++I)
		{
			for (size_t J = I + 1; J < Boxes.size(); ++J)
			{
				const FLayoutBox& A = Boxes[I];
				const FLayoutBox& B = Boxes[J];
				Count += std::fabs(A.X - B.X) < (A.W + B.W) * 0.5 && std::fabs(A.Y - B.Y) < (A.H + B.H) * 0.5;
			}
		}
		return Count;
	}

	/**
	 * Picks the view that shows the controls best, given the overlaps in each. The first is the one people expect, so
	 * another one must be much clearer. Only a character that is longer than it is wide never gets the first: it hides
	 * its body, tail and back legs behind its head.
	 */
	inline size_t PickView(const std::vector<int>& Overlaps, double Width, double Length)
	{
		size_t Best = 0;
		for (size_t Index = 1; Index < Overlaps.size(); ++Index)
		{
			const double Limit = Best > 0 ? double(Overlaps[Best]) : Length > 1.3 * Width ? double(Overlaps[Index]) + 1.0 : 0.6 * Overlaps[0] - 10.0;
			Best = Overlaps[Index] < Limit ? Index : Best;
		}
		return Best;
	}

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
