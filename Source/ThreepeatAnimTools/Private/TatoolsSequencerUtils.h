// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class ISequencer;
class UControlRig;
class URigHierarchy;
class UMovieSceneControlRigParameterTrack;
class USkeletalMeshComponent;

namespace TatoolsPrivate
{
	/**
	 * Calls Func for the Sequencer of every Level Sequence that is currently open in an editor.
	 * Only looks at assets that are already open, so it never loads assets from disk.
	 */
	void ForEachOpenLevelSequencer(TFunctionRef<void(const TSharedRef<ISequencer>&)> Func);

	/** The Sequencer showing the Level Sequence the user is working in, or null. */
	TSharedPtr<ISequencer> GetActiveSequencer();

	/** A Control Rig in the open Level Sequence and the character it drives. */
	struct FRigInfo
	{
		TWeakObjectPtr<UControlRig> Rig;
		TWeakObjectPtr<UMovieSceneControlRigParameterTrack> Track;
		TWeakObjectPtr<USkeletalMeshComponent> Mesh;

		bool IsValid() const { return Rig.IsValid(); }
		AActor* GetActor() const;
		/** Character name, plus the rig name when it helps. */
		FString GetLabel() const;
	};

	/**
	 * What tells one kind of rig from another. The class for rigs made as Blueprints. Rigs saved as the asset type
	 * of 5.8 and later all share one class, so for those it is the asset.
	 */
	FString GetRigPath(const UControlRig& Rig);

	/** The rig's name as the Content Browser shows it. */
	FString GetRigName(const UControlRig& Rig);

	/** Every Control Rig in the open Level Sequence. */
	TArray<FRigInfo> GetRigs();

	/**
	 * The rig the user is working on: the one with selected controls, else the one on the selected actor.
	 * Returns false when the selection does not point at exactly one rig, so callers can keep what they have.
	 */
	bool GetSelectedRig(const TArray<FRigInfo>& Rigs, FRigInfo& OutRig);

	/** "hand_l_ik_ctrl" to "hand_r_ik_ctrl" and back. Returns the same name when it has no side. */
	FName MirrorName(const FName& Name);

	/**
	 * The same control on the other side of this rig, or the same name when there is none. Modular rigs put the module
	 * first and give each side its own, so "Arm/hand_l_ctrl" pairs with "Arm_1/hand_r_ctrl".
	 */
	FName FindMirror(const URigHierarchy& Hierarchy, const FName& Name);

	/** "Arm_1/hand_r_ctrl" to "hand_r_ctrl". Names in rigs without modules stay as they are. */
	FName WithoutModule(const FName& Name);
}
