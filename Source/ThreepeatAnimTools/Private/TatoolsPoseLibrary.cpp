// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsPoseLibrary.h"
#include "Core/TatoolsMotionMath.h"
#include "TatoolsChannels.h"
#include "TatoolsSequencerUtils.h"
#include "ThreepeatAnimTools.h"

#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "HAL/FileManager.h"
#include "ISequencer.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MovieSceneSection.h"
#include "Rigs/RigHierarchy.h"
#include "ScopedTransaction.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "Units/Execution/RigUnit_InverseExecution.h"

#include <type_traits>

#define LOCTEXT_NAMESPACE "TatoolsPose"

namespace TatoolsPose
{
	using namespace TatoolsLoop;

	/** Everything the functions here need: the rig, the section that holds its keys, and the playhead. */
	struct FContext
	{
		TSharedPtr<ISequencer> Sequencer;
		TatoolsPrivate::FRigInfo Rig;
		UMovieSceneSection* Section = nullptr;
		FFrameNumber Time;
		TSet<FName> Selected;

		bool Init(FString& OutMessage)
		{
			Sequencer = TatoolsPrivate::GetActiveSequencer();
			if (!Sequencer.IsValid())
			{
				OutMessage = LOCTEXT("MsgOpenALevelSequenceFirst", "Open a Level Sequence first.").ToString();
				return false;
			}
			if (!FindRig(Rig, Section, OutMessage))
			{
				return false;
			}
			if (!Rig.Rig->GetHierarchy())
			{
				OutMessage = LOCTEXT("MsgTheControlRigIsNotReady", "The Control Rig is not ready yet.").ToString();
				return false;
			}
			Time = GetPlayhead(*Sequencer);
			Selected = TSet<FName>(Rig.Rig->CurrentControlSelection());
			return true;
		}

		const URigHierarchy& GetHierarchy() const { return *Rig.Rig->GetHierarchy(); }

		void BeginEdit() const
		{
			Section->SetFlags(RF_Transactional);
			Section->Modify();
		}

		void EndEdit() const
		{
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
		}
	};

	static FRigElementKey ControlKey(const FName& Name)
	{
		return FRigElementKey(Name, ERigElementType::Control);
	}

	/** Keys a transform on a control, in the rotation form closest to the curves that are there. */
	static void KeyTransform(FControlChannels& Control, FFrameNumber Time, const FTransform& Value)
	{
		const FVector Location = Value.GetLocation();
		const FVector Scale = Value.GetScale3D();
		const FRotator Rotator = Value.Rotator();
		const FVec3 Rotation = NearestEuler({ Rotator.Roll, Rotator.Pitch, Rotator.Yaw }, Sample3(Control.Rotation, Time));
		const double Angles[3] = { Rotation.X, Rotation.Y, Rotation.Z };
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			SetKey(Control.Location[Axis], Time, Location[Axis]);
			SetKey(Control.Rotation[Axis], Time, Angles[Axis]);
		}
		static const TCHAR* const ScaleNames[3] = { TEXT("Scale.X"), TEXT("Scale.Y"), TEXT("Scale.Z") };
		for (int32 Index = 0; Index < Control.Other.Num(); ++Index)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (Control.OtherNames[Index] == ScaleNames[Axis])
				{
					SetKey(Control.Other[Index], Time, Scale[Axis]);
				}
			}
		}
	}

	static bool HasTransform(const FControlChannels& Control)
	{
		return Control.Location[0] || Control.Rotation[0];
	}

	/** Where a control's zero is, in the character's space, with the rig at rest. */
	static FMat3 GetRestFrame(const URigHierarchy& Hierarchy, const FName& Control)
	{
		const FRigElementKey Key = ControlKey(Control);
		const FTransform Rest = Hierarchy.GetLocalTransform(Key, true).Inverse() * Hierarchy.GetGlobalTransform(Key, true);
		const FVector Sign = Rest.GetScale3D().GetSignVector();
		FMat3 Result;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			FVector Unit = FVector::ZeroVector;
			Unit[Axis] = Sign[Axis]; // Some rigs build one side with negative scale.
			const FVector V = Rest.GetRotation().RotateVector(Unit);
			Result.Axis[Axis] = { V.X, V.Y, V.Z };
		}
		return Result;
	}

	/** The character's left-right axis: the one along which left and right controls are apart. */
	static int32 GetMirrorAxis(const URigHierarchy& Hierarchy, const TArray<FName>& Controls)
	{
		FVector Apart = FVector::ZeroVector;
		for (const FName& Control : Controls)
		{
			const FName Other = TatoolsPrivate::FindMirror(Hierarchy, Control);
			if (Other != Control && Hierarchy.Contains(ControlKey(Other)) && Hierarchy.Contains(ControlKey(Control)))
			{
				Apart += (Hierarchy.GetGlobalTransform(ControlKey(Control), true).GetLocation() - Hierarchy.GetGlobalTransform(ControlKey(Other), true).GetLocation()).GetAbs();
			}
		}
		return Apart.Y > Apart.X && Apart.Y >= Apart.Z ? 1 : Apart.Z > Apart.X ? 2 : 0;
	}

	static FTransform Mirror(const FMirrorMap& Map, const FTransform& Value)
	{
		const FVector L = Value.GetLocation();
		const FQuat Q = Value.GetRotation();
		const FVec3 Location = Map.Vector({ L.X, L.Y, L.Z });
		const FQuat4 Rotation = Map.Rotation({ Q.X, Q.Y, Q.Z, Q.W });
		return FTransform(FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W), FVector(Location.X, Location.Y, Location.Z), Value.GetScale3D());
	}

	/** "arm_l" for any control of the left arm, "leg_r" for the right leg, and so on. Empty for the rest. */
	static FString GetLimb(const FName& Control)
	{
		FString Name = TatoolsPrivate::WithoutModule(Control).ToString().ToLower();
		FString Side = Name.Contains(TEXT("_l_")) ? TEXT("_l") : Name.Contains(TEXT("_r_")) ? TEXT("_r") : TEXT("");
		if (Name.RemoveFromStart(TEXT("left"))) // "LeftForeArm_fk_ctrl"
		{
			Side = TEXT("_l");
		}
		else if (Name.RemoveFromStart(TEXT("right")))
		{
			Side = TEXT("_r");
		}
		if (Side.IsEmpty())
		{
			return FString();
		}
		for (const TCHAR* Part : { TEXT("arm_"), TEXT("upperarm_"), TEXT("lowerarm_"), TEXT("forearm_"), TEXT("hand_") })
		{
			if (Name.StartsWith(Part))
			{
				return TEXT("arm") + Side;
			}
		}
		for (const TCHAR* Part : { TEXT("leg_"), TEXT("thigh_"), TEXT("calf_"), TEXT("shin_"), TEXT("upleg_"), TEXT("foot_"), TEXT("ball_"), TEXT("heel_"), TEXT("tip_") })
		{
			if (Name.StartsWith(Part))
			{
				return TEXT("leg") + Side;
			}
		}
		return FString();
	}

	/** The three bones of an arm or leg. Any bone the rig does not have is an invalid key. */
	struct FLimbBones
	{
		FRigElementKey Upper, Middle, End;
		/** Where the bones are on screen. */
		FTransform Pose[3];

		FLimbBones(const URigHierarchy& Hierarchy, const FString& Limb)
		{
			const FString Side = Limb.Right(2);
			const TCHAR* Part = Limb.StartsWith(TEXT("arm")) ? TEXT("hand") : TEXT("foot");
			End = FRigElementKey(FName(*(Part + Side)), ERigElementType::Bone);
			if (!Hierarchy.Contains(End))
			{
				End.Name = FName(*((Side == TEXT("_l") ? TEXT("Left") : TEXT("Right")) + FString(Part)));
			}
			Middle = Hierarchy.Contains(End) ? Hierarchy.GetFirstParent(End) : FRigElementKey();
			Upper = Middle.Type == ERigElementType::Bone ? Hierarchy.GetFirstParent(Middle) : FRigElementKey();
			if (IsValid())
			{
				Pose[0] = Hierarchy.GetGlobalTransform(Upper);
				Pose[1] = Hierarchy.GetGlobalTransform(Middle);
				Pose[2] = Hierarchy.GetGlobalTransform(End);
			}
		}

		/** True when the rig holds the limb where it was. */
		bool Holds(const URigHierarchy& Hierarchy) const
		{
			const FTransform Now[3] = { Hierarchy.GetGlobalTransform(Upper), Hierarchy.GetGlobalTransform(Middle), Hierarchy.GetGlobalTransform(End) };
			return Now[0].GetLocation().Equals(Pose[0].GetLocation(), 0.05) && Now[1].GetLocation().Equals(Pose[1].GetLocation(), 0.05) && Now[2].GetLocation().Equals(Pose[2].GetLocation(), 0.05);
		}

		/** How far the middle joint is from the line between the ends. */
		FVector Bend() const
		{
			return Pose[1].GetLocation() - FMath::ClosestPointOnInfiniteLine(Pose[0].GetLocation(), Pose[2].GetLocation(), Pose[1].GetLocation());
		}

		bool IsStraight() const { return Bend().Size() < 0.01 * FVector::Distance(Pose[0].GetLocation(), Pose[2].GetLocation()); }

		bool IsValid() const { return Upper.Type == ERigElementType::Bone && Middle.Type == ERigElementType::Bone; }
	};

	static const FName* FindPole(const FString& Limb, const TArray<FName>& Controls)
	{
		return Controls.FindByPredicate([&Limb](const FName& Name)
		{
			return GetLimb(Name) == Limb && Name.ToString().Contains(TEXT("_pv_"));
		});
	}

	/**
	 * A straight limb can still roll about its own length when it switches to IK. The bend cannot say where the target
	 * belongs, so swing it by the roll that is left. Call this with the rig solved the new way.
	 */
	static void UndoRoll(URigHierarchy& Hierarchy, const FString& Limb, const FLimbBones& Bones, const TArray<FName>& Controls)
	{
		const FName* Pole = FindPole(Limb, Controls);
		if (!Pole || !Bones.IsStraight())
		{
			return;
		}
		const FVector Shoulder = Bones.Pose[0].GetLocation();
		const FVector Axis = (Bones.Pose[2].GetLocation() - Shoulder).GetSafeNormal();
		const FQuat Turn = Bones.Pose[0].GetRotation() * Hierarchy.GetGlobalTransform(Bones.Upper).GetRotation().Inverse();
		const FQuat Roll(Axis, Turn.GetTwistAngle(Axis));
		FTransform Target = Hierarchy.GetGlobalTransform(ControlKey(*Pole));
		Target.SetLocation(Shoulder + Roll.RotateVector(Target.GetLocation() - Shoulder));
		Hierarchy.SetGlobalTransform(ControlKey(*Pole), Target);
	}

	/**
	 * Moves the elbow or knee target onto the plane the limb bends in. Some rigs only get close in their Backwards
	 * Solve (6 cm at the elbow on the UE5 Mannequin), which shows as a pop when switching to IK.
	 */
	static void AimPole(URigHierarchy& Hierarchy, const FString& Limb, const FLimbBones& Bones, const TArray<FName>& Controls)
	{
		const FName* Pole = FindPole(Limb, Controls);
		if (!Pole || !Bones.IsValid())
		{
			return;
		}
		const FVector A = Bones.Pose[0].GetLocation();
		const FVector B = Bones.Pose[1].GetLocation();
		const FVector C = Bones.Pose[2].GetLocation();
		FTransform Target = Hierarchy.GetGlobalTransform(ControlKey(*Pole));
		FVector Bend = Bones.Bend();
		if (Bones.IsStraight())
		{
			// Straight, so there is no plane to read. Point the target the way it does at rest, or the limb can roll over.
			const FVector Rest = Hierarchy.GetGlobalTransform(Bones.Upper, true).InverseTransformPosition(Hierarchy.GetGlobalTransform(ControlKey(*Pole), true).GetLocation());
			const FVector Aim = Bones.Pose[0].TransformPosition(Rest);
			Bend = Aim - FMath::ClosestPointOnInfiniteLine(A, C, Aim);
			if (Bend.IsNearlyZero())
			{
				return;
			}
		}
		Target.SetLocation(B + Bend.GetSafeNormal() * FMath::Max(FVector::Distance(Target.GetLocation(), B), 10.0));
		Hierarchy.SetGlobalTransform(ControlKey(*Pole), Target);
	}

	/**
	 * Puts each FK control on the bone it sits on at rest. Some rigs leave FK controls out of their Backwards Solve
	 * (the legs of some modular rigs), and the limb would jump to its rest pose.
	 */
	static void MatchFK(URigHierarchy& Hierarchy, const FString& Limb, const FLimbBones& Bones, const TArray<FName>& Controls)
	{
		if (!Bones.IsValid())
		{
			return;
		}
		// From the shoulder down, because moving a control also moves the ones below it.
		const FRigElementKey Keys[3] = { Bones.Upper, Bones.Middle, Bones.End };
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FTransform BoneRest = Hierarchy.GetGlobalTransform(Keys[Index], true);
			for (const FName& Name : Controls)
			{
				if (GetLimb(Name) != Limb || !Name.ToString().Contains(TEXT("_fk_")) || !Hierarchy.Contains(ControlKey(Name)))
				{
					continue;
				}
				const FTransform ControlRest = Hierarchy.GetGlobalTransform(ControlKey(Name), true);
				if (ControlRest.GetLocation().Equals(BoneRest.GetLocation(), 0.1))
				{
					Hierarchy.SetGlobalTransform(ControlKey(Name), ControlRest.GetRelativeTransform(BoneRest) * Bones.Pose[Index]);
				}
			}
		}
	}

	static FString GetFolder()
	{
		return FPaths::ProjectConfigDir() / TEXT("Tatools") / TEXT("Poses");
	}

	static FString GetFile(const FString& Name)
	{
		return GetFolder() / FPaths::MakeValidFileName(Name, TEXT('_')) + TEXT(".tatools-pose.json");
	}
}

bool UTatoolsPoseLibrary::CopyPose(FTatoolsPose& OutPose, FString& OutMessage)
{
	using namespace TatoolsPose;
	FContext Context;
	if (!Context.Init(OutMessage))
	{
		return false;
	}
	OutPose = FTatoolsPose();
	for (const TPair<FName, FControlChannels>& Pair : GetControlChannels(Context.Section, Context.Selected))
	{
		if (HasTransform(Pair.Value) && Context.GetHierarchy().Contains(ControlKey(Pair.Key)))
		{
			FTatoolsControlPose& Control = OutPose.Controls.AddDefaulted_GetRef();
			Control.Control = Pair.Key;
			Control.Transform = Context.GetHierarchy().GetLocalTransform(ControlKey(Pair.Key));
		}
	}
	if (OutPose.Controls.Num() == 0)
	{
		OutMessage = LOCTEXT("MsgThereAreNoControlsToCopy", "There are no controls to copy.").ToString();
		return false;
	}
	OutMessage = FText::Format(LOCTEXT("MsgCopiedControls", "Copied {0} controls."), FText::AsNumber(OutPose.Controls.Num())).ToString();
	return true;
}

bool UTatoolsPoseLibrary::PastePose(const FTatoolsPose& Pose, bool bMirror, FString& OutMessage)
{
	using namespace TatoolsPose;
	FContext Context;
	if (!Context.Init(OutMessage))
	{
		return false;
	}
	if (Pose.Controls.Num() == 0)
	{
		OutMessage = LOCTEXT("MsgCopyAPoseFirst", "Copy a pose first.").ToString();
		return false;
	}
	const URigHierarchy& Hierarchy = Context.GetHierarchy();
	TArray<FName> Names;
	for (const FTatoolsControlPose& Control : Pose.Controls)
	{
		Names.Add(Control.Control);
	}
	const int32 MirrorAxis = bMirror ? GetMirrorAxis(Hierarchy, Names) : 0;

	const FScopedTransaction Transaction(LOCTEXT("PastePose", "Paste Pose"));
	Context.BeginEdit();
	TMap<FName, FControlChannels> Controls = GetControlChannels(Context.Section, Context.Selected);
	int32 NumChanged = 0;
	for (const FTatoolsControlPose& Source : Pose.Controls)
	{
		const FName Target = bMirror ? TatoolsPrivate::FindMirror(Hierarchy, Source.Control) : Source.Control;
		FControlChannels* Channels = Controls.Find(Target);
		if (!Channels || !HasTransform(*Channels) || !Hierarchy.Contains(ControlKey(Target)) || !Hierarchy.Contains(ControlKey(Source.Control)))
		{
			continue;
		}
		const FTransform Value = bMirror
			? Mirror(FMirrorMap::Make(GetRestFrame(Hierarchy, Source.Control), GetRestFrame(Hierarchy, Target), MirrorAxis), Source.Transform)
			: Source.Transform;
		KeyTransform(*Channels, Context.Time, Value);
		++NumChanged;
	}
	if (NumChanged == 0)
	{
		OutMessage = Context.Selected.Num() > 0 ? LOCTEXT("MsgThePoseHasNoneOfThe", "The pose has none of the selected controls.").ToString() : LOCTEXT("MsgThePoseHasNoneOfThis", "The pose has none of this rig's controls.").ToString();
		return false;
	}
	Context.EndEdit();
	OutMessage = FText::Format(LOCTEXT("MsgKeyedControls", "Keyed {0} controls."), FText::AsNumber(NumChanged)).ToString();
	return true;
}

bool UTatoolsPoseLibrary::KeyControls(bool bSelectedOnly, FString& OutMessage)
{
	using namespace TatoolsPose;
	FContext Context;
	if (!Context.Init(OutMessage))
	{
		return false;
	}
	if (bSelectedOnly && Context.Selected.Num() == 0)
	{
		OutMessage = LOCTEXT("MsgSelectTheControlsToKeyFirst", "Select the controls to key first.").ToString();
		return false;
	}
	const TSet<FName> Only = bSelectedOnly ? Context.Selected : TSet<FName>();
	const FScopedTransaction Transaction(LOCTEXT("KeyControls", "Key Controls"));
	Context.BeginEdit();
	int32 NumKeyed = 0;
	for (TPair<FName, FControlChannels>& Pair : GetControlChannels(Context.Section, Only))
	{
		FControlChannels& Control = Pair.Value;
		if (HasTransform(Control) && Context.GetHierarchy().Contains(ControlKey(Pair.Key)))
		{
			KeyTransform(Control, Context.Time, Context.GetHierarchy().GetLocalTransform(ControlKey(Pair.Key)));
		}
		for (int32 Index = 0; Index < Control.Other.Num(); ++Index)
		{
			if (!Control.OtherNames[Index].StartsWith(TEXT("Scale")))
			{
				SetKey(Control.Other[Index], Context.Time, Sample(Control.Other[Index], Context.Time));
			}
		}
		++NumKeyed;
	}
	for (const TPair<FName, FMovieSceneBoolChannel*>& Pair : GetBoolChannels(Context.Section, Only))
	{
		bool bValue = false;
		Pair.Value->Evaluate(FFrameTime(Context.Time), bValue);
		SetKey(Pair.Value, Context.Time, bValue);
		++NumKeyed;
	}
	if (NumKeyed == 0)
	{
		OutMessage = LOCTEXT("MsgThereIsNothingToKey", "There is nothing to key.").ToString();
		return false;
	}
	Context.EndEdit();
	OutMessage = FText::Format(LOCTEXT("MsgKeyedControls", "Keyed {0} controls."), FText::AsNumber(NumKeyed)).ToString();
	return true;
}

bool UTatoolsPoseLibrary::SwitchIKFK(FString& OutMessage)
{
	using namespace TatoolsPose;
	FContext Context;
	if (!Context.Init(OutMessage))
	{
		return false;
	}
	TSet<FString> Limbs;
	for (const FName& Control : Context.Selected)
	{
		const FString Limb = GetLimb(Control);
		if (!Limb.IsEmpty())
		{
			Limbs.Add(Limb);
		}
	}
	if (Limbs.Num() == 0)
	{
		OutMessage = LOCTEXT("MsgSelectAControlOnTheArm", "Select a control on the arm or leg to switch.").ToString();
		return false;
	}
	UControlRig* Rig = Context.Rig.Rig.Get();
	if (!Rig->SupportsEvent(FRigUnit_InverseExecution::EventName))
	{
		OutMessage = LOCTEXT("MsgThisRigHasNoBackwardsSolve", "This rig has no Backwards Solve, so Tatools can't work out where the other controls belong.").ToString();
		return false;
	}
	/** Rigs use either an on/off control or a 0 to 1 number. */
	struct FSwitch
	{
		FName Control;
		FMovieSceneBoolChannel* Bool = nullptr;
		FMovieSceneFloatChannel* Float = nullptr;
	};
	auto FindLimb = [&Limbs](const FName& Control)
	{
		const FString Name = TatoolsPrivate::WithoutModule(Control).ToString().ToLower();
		for (const FString& Limb : Limbs)
		{
			if (Name.StartsWith(Limb + TEXT("_")) && (Name.Contains(TEXT("fk_ik")) || Name.Contains(TEXT("ik_fk"))))
			{
				return Limb;
			}
		}
		return FString();
	};
	TMap<FName, FControlChannels> Controls = GetControlChannels(Context.Section, TSet<FName>());
	TMap<FString, FSwitch> Switches;
	for (const TPair<FName, FMovieSceneBoolChannel*>& Pair : GetBoolChannels(Context.Section, TSet<FName>()))
	{
		const FString Limb = FindLimb(Pair.Key);
		if (!Limb.IsEmpty())
		{
			FSwitch& Switch = Switches.Add(Limb);
			Switch.Control = Pair.Key;
			Switch.Bool = Pair.Value;
		}
	}
	for (const TPair<FName, FControlChannels>& Pair : Controls)
	{
		const FString Limb = FindLimb(Pair.Key);
		if (!Limb.IsEmpty() && !HasTransform(Pair.Value) && Pair.Value.Other.Num() == 1)
		{
			FSwitch& Switch = Switches.Add(Limb);
			Switch.Control = Pair.Key;
			Switch.Float = Pair.Value.Other[0];
		}
	}
	if (Switches.Num() == 0)
	{
		OutMessage = LOCTEXT("MsgNoIKFKSwitchWasFound", "No IK/FK switch was found for this limb. It should be an on/off or 0 to 1 control with a name like arm_l_fk_ik_switch.").ToString();
		return false;
	}

	// The bones hold the pose on screen. The rig's own Backwards Solve moves every control to fit them, and is
	// the only thing that knows how this rig was built. Read the result, then put the controls back: only the
	// limbs that switch get keys.
	URigHierarchy* Hierarchy = Rig->GetHierarchy();
	const FRigPose Before = Hierarchy->GetPose();
	Rig->Execute(FRigUnit_BeginExecution::EventName); // After an undo the bones can still be where they were.
	TMap<FString, FLimbBones> Bones;
	for (const TPair<FString, FSwitch>& Pair : Switches)
	{
		Bones.Add(Pair.Key, FLimbBones(*Hierarchy, Pair.Key));
	}
	Rig->Execute(FRigUnit_InverseExecution::EventName);
	TArray<FName> ControlNames;
	Controls.GetKeys(ControlNames);
	for (const TPair<FString, FSwitch>& Pair : Switches)
	{
		AimPole(*Hierarchy, Pair.Key, Bones[Pair.Key], ControlNames);
		MatchFK(*Hierarchy, Pair.Key, Bones[Pair.Key], ControlNames);
	}
	TMap<FName, FTransform> Solved;
	auto ReadSolved = [&](const FString& Limb)
	{
		for (const TPair<FName, FControlChannels>& Pair : Controls)
		{
			if (HasTransform(Pair.Value) && GetLimb(Pair.Key) == Limb && Hierarchy->Contains(ControlKey(Pair.Key)))
			{
				Solved.Add(Pair.Key, Hierarchy->GetLocalTransform(ControlKey(Pair.Key)));
			}
		}
	};
	for (const TPair<FString, FSwitch>& Pair : Switches)
	{
		ReadSolved(Pair.Key);
	}

	// Try the switch before keying it. Some rigs move the parents of the FK controls only while the limb is in FK.
	auto SetSwitches = [&](bool bFlipped)
	{
		for (const TPair<FString, FSwitch>& Pair : Switches)
		{
			if (Pair.Value.Bool)
			{
				bool bValue = false;
				Pair.Value.Bool->Evaluate(FFrameTime(Context.Time), bValue);
				Rig->SetControlValue<bool>(Pair.Value.Control, bValue != bFlipped, false, FRigControlModifiedContext(), false);
			}
			else
			{
				const double Value = Sample(Pair.Value.Float, Context.Time);
				Rig->SetControlValue<float>(Pair.Value.Control, float(bFlipped ? (Value > 0.5 ? 0.0 : 1.0) : Value), false, FRigControlModifiedContext(), false);
			}
		}
	};
	Hierarchy->SetPose(Before);
	SetSwitches(true);
	for (const TPair<FName, FTransform>& Pair : Solved)
	{
		Hierarchy->SetLocalTransform(ControlKey(Pair.Key), Pair.Value);
	}
	Rig->Execute(FRigUnit_BeginExecution::EventName);
	for (const TPair<FString, FSwitch>& Pair : Switches)
	{
		const FLimbBones& Limb = Bones[Pair.Key];
		if (Limb.IsValid())
		{
			UndoRoll(*Hierarchy, Pair.Key, Limb, ControlNames);
			if (!Limb.Holds(*Hierarchy))
			{
				MatchFK(*Hierarchy, Pair.Key, Limb, ControlNames);
			}
			ReadSolved(Pair.Key);
		}
	}
	SetSwitches(false);
	Hierarchy->SetPose(Before);

	const FScopedTransaction Transaction(LOCTEXT("SwitchIKFK", "Switch IK/FK"));
	Context.BeginEdit();
	const FFrameNumber Previous = Context.Time - GetStep(*Context.Sequencer);
	for (const TPair<FName, FTransform>& Pair : Solved)
	{
		// Both the IK and the FK set are keyed. They describe the same pose, so either may be the one in use.
		KeyTransform(Controls[Pair.Key], Context.Time, Pair.Value);
	}
	auto Flip = [&](auto* Channel, auto Value, auto Flipped)
	{
		bool bKeyBefore = false;
		for (const FFrameNumber Time : Channel->GetData().GetTimes())
		{
			bKeyBefore |= Time < Context.Time;
		}
		constexpr bool bNumber = std::is_same_v<decltype(Value), double>;
		if (!bKeyBefore || bNumber)
		{
			// Without this, the switch would also apply to everything before, or a number would drift towards it.
			SetKey(Channel, Previous, Value);
		}
		SetKey(Channel, Context.Time, Flipped);
	};
	for (const TPair<FString, FSwitch>& Pair : Switches)
	{
		if (Pair.Value.Bool)
		{
			bool bValue = false;
			Pair.Value.Bool->Evaluate(FFrameTime(Context.Time), bValue);
			Flip(Pair.Value.Bool, bValue, !bValue);
		}
		else
		{
			double Value = Sample(Pair.Value.Float, Context.Time);
			Flip(Pair.Value.Float, Value, Value > 0.5 ? 0.0 : 1.0);
		}
	}
	Context.EndEdit();
	TArray<FString> Names;
	Switches.GenerateKeyArray(Names);
	OutMessage = FText::Format(LOCTEXT("MsgSwitchedAtThePlayhead", "Switched {0} at the playhead."), FText::FromString(FString::Join(Names, TEXT(", ")))).ToString();
	return true;
}

TArray<FTatoolsPose> UTatoolsPoseLibrary::LoadPoses()
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(TatoolsPose::GetFolder() / TEXT("*.tatools-pose.json")), true, false);
	Files.Sort();
	TArray<FTatoolsPose> Result;
	for (const FString& File : Files)
	{
		FString Json;
		FTatoolsPose Pose;
		if (FFileHelper::LoadFileToString(Json, *(TatoolsPose::GetFolder() / File)) && FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Pose) && Pose.Controls.Num() > 0)
		{
			Result.Add(MoveTemp(Pose));
		}
		else
		{
			UE_LOG(LogTatools, Warning, TEXT("Skipped %s: it is not a Tatools pose."), *File);
		}
	}
	return Result;
}

bool UTatoolsPoseLibrary::SavePose(FTatoolsPose Pose, FString& OutMessage)
{
	using namespace TatoolsPose;
	if (Pose.Controls.Num() == 0)
	{
		OutMessage = LOCTEXT("MsgThePoseIsEmpty", "The pose is empty.").ToString();
		return false;
	}
	const FString Base = Pose.Name.IsEmpty() ? FString(TEXT("Pose")) : Pose.Name;
	Pose.Name = Pose.Name.IsEmpty() ? FString(TEXT("Pose 1")) : Base;
	for (int32 Number = 2; FPaths::FileExists(GetFile(Pose.Name)); ++Number)
	{
		Pose.Name = FString::Printf(TEXT("%s %d"), *Base, Number);
	}
	FString Json;
	if (!FJsonObjectConverter::UStructToJsonObjectString(Pose, Json)
		|| !FFileHelper::SaveStringToFile(Json, *GetFile(Pose.Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutMessage = FText::Format(LOCTEXT("MsgCouldNotWrite", "Could not write {0}."), FText::FromString(GetFile(Pose.Name))).ToString();
		return false;
	}
	OutMessage = FText::Format(LOCTEXT("MsgSaved", "Saved {0}."), FText::FromString(Pose.Name)).ToString();
	return true;
}

bool UTatoolsPoseLibrary::DeletePose(const FString& Name, FString& OutMessage)
{
	const bool bDeleted = IFileManager::Get().Delete(*TatoolsPose::GetFile(Name));
	OutMessage = FText::Format(bDeleted ? LOCTEXT("DeletedPose", "Deleted {0}.") : LOCTEXT("PoseNotDeleted", "Could not delete {0}."), FText::FromString(Name)).ToString();
	return bDeleted;
}

#undef LOCTEXT_NAMESPACE
