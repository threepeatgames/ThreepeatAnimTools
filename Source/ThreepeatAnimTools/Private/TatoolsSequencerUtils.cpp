// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsSequencerUtils.h"

#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigSequencerEditorLibrary.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "GameFramework/Actor.h"
#include "IControlRigObjectBinding.h"
#include "ILevelSequenceEditorToolkit.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace TatoolsPrivate
{
	/** Name returned by IAssetEditorInstance::GetEditorName() for the Level Sequence editor toolkit. */
	static const FName LevelSequenceEditorName(TEXT("LevelSequenceEditor"));

	void ForEachOpenLevelSequencer(TFunctionRef<void(const TSharedRef<ISequencer>&)> Func)
	{
		if (!GEditor)
		{
			return;
		}

		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		if (!AssetEditorSubsystem)
		{
			return;
		}

		for (UObject* EditedAsset : AssetEditorSubsystem->GetAllEditedAssets())
		{
			ULevelSequence* LevelSeq = Cast<ULevelSequence>(EditedAsset);
			if (!LevelSeq)
			{
				continue;
			}

			IAssetEditorInstance* AssetEditor = AssetEditorSubsystem->FindEditorForAsset(LevelSeq, false);
			if (!AssetEditor || AssetEditor->GetEditorName() != LevelSequenceEditorName)
			{
				continue;
			}

			ILevelSequenceEditorToolkit* LevelSequenceEditor = static_cast<ILevelSequenceEditorToolkit*>(AssetEditor);
			TSharedPtr<ISequencer> Sequencer = LevelSequenceEditor->GetSequencer();
			if (Sequencer.IsValid())
			{
				Func(Sequencer.ToSharedRef());
			}
		}
	}

	TSharedPtr<ISequencer> GetActiveSequencer()
	{
		const ULevelSequence* Focused = ULevelSequenceEditorBlueprintLibrary::GetFocusedLevelSequence();
		TSharedPtr<ISequencer> Result;
		ForEachOpenLevelSequencer([&Result, Focused](const TSharedRef<ISequencer>& Sequencer)
		{
			if (!Result.IsValid() || Sequencer->GetFocusedMovieSceneSequence() == Focused)
			{
				Result = Sequencer;
			}
		});
		return Result;
	}

	AActor* FRigInfo::GetActor() const
	{
		return Mesh.IsValid() ? Mesh->GetOwner() : nullptr;
	}

	FString FRigInfo::GetLabel() const
	{
		const UControlRig* RigPtr = Rig.Get();
		if (!RigPtr)
		{
			return TEXT("No rig");
		}
		FString RigName = RigPtr->GetClass()->GetName();
		RigName.RemoveFromEnd(TEXT("_C"));
		const AActor* Actor = GetActor();
		return Actor ? FString::Printf(TEXT("%s (%s)"), *Actor->GetActorLabel(), *RigName) : RigName;
	}

	TArray<FRigInfo> GetRigs()
	{
		TArray<FRigInfo> Result;
		ULevelSequence* Sequence = ULevelSequenceEditorBlueprintLibrary::GetFocusedLevelSequence();
		if (!Sequence)
		{
			return Result;
		}
		for (const FControlRigSequencerBindingProxy& Proxy : UControlRigSequencerEditorLibrary::GetControlRigs(Sequence))
		{
			UControlRig* Rig = Proxy.ControlRig;
			if (!Rig)
			{
				continue;
			}
			FRigInfo Info;
			Info.Rig = Rig;
			Info.Track = Proxy.Track;
			if (const TSharedPtr<IControlRigObjectBinding> Binding = Rig->GetObjectBinding())
			{
				UObject* Bound = Binding->GetBoundObject();
				Info.Mesh = Cast<USkeletalMeshComponent>(Bound);
				if (!Info.Mesh.IsValid())
				{
					if (const AActor* Actor = Cast<AActor>(Bound))
					{
						Info.Mesh = Actor->FindComponentByClass<USkeletalMeshComponent>();
					}
				}
			}
			Result.Add(Info);
		}
		return Result;
	}

	bool GetSelectedRig(const TArray<FRigInfo>& Rigs, FRigInfo& OutRig)
	{
		TArray<FRigInfo> Found;
		for (const FRigInfo& Info : Rigs)
		{
			if (Info.Rig.IsValid() && Info.Rig->CurrentControlSelection().Num() > 0)
			{
				Found.Add(Info);
			}
		}
		if (Found.Num() == 0 && GEditor)
		{
			for (const FRigInfo& Info : Rigs)
			{
				const AActor* Actor = Info.GetActor();
				if (Actor && GEditor->GetSelectedActors()->IsSelected(Actor))
				{
					Found.Add(Info);
				}
			}
			// A MetaHuman has a body rig and a face rig on one actor. The face mesh is attached to the body,
			// so take the rig on the mesh with the fewest parents.
			if (Found.Num() > 1)
			{
				const AActor* Actor = Found[0].GetActor();
				const bool bSameActor = !Found.ContainsByPredicate([Actor](const FRigInfo& Info) { return Info.GetActor() != Actor; });
				if (bSameActor)
				{
					auto Depth = [](const FRigInfo& Info)
					{
						int32 Count = 0;
						for (const USceneComponent* Parent = Info.Mesh->GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
						{
							++Count;
						}
						return Count;
					};
					Found.StableSort([&Depth](const FRigInfo& A, const FRigInfo& B) { return Depth(A) < Depth(B); });
					if (Depth(Found[0]) < Depth(Found[1]))
					{
						Found.SetNum(1);
					}
				}
			}
		}
		if (Found.Num() != 1)
		{
			return false;
		}
		OutRig = Found[0];
		return true;
	}
}
