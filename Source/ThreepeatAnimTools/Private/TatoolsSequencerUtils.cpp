// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "TatoolsSequencerUtils.h"
#include "TatoolsCompat.h"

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
#include "Misc/PackageName.h"
#include "Rigs/RigHierarchy.h"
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
		const FString RigName = GetRigName(*RigPtr);
		const AActor* Actor = GetActor();
		return Actor ? FString::Printf(TEXT("%s (%s)"), *Actor->GetActorLabel(), *RigName) : RigName;
	}

	FString GetRigPath(const UControlRig& Rig)
	{
#if TATOOLS_UE_AT_LEAST(5, 8)
		if (Rig.GetClass()->HasAnyClassFlags(CLASS_Native))
		{
			if (const UObject* Asset = Rig.GetGeneratedByAsset().GetObject())
			{
				return Asset->GetPathName();
			}
		}
#endif
		return Rig.GetClass()->GetPathName();
	}

	FString GetRigName(const UControlRig& Rig)
	{
		FString Name = FPackageName::ObjectPathToObjectName(GetRigPath(Rig));
		Name.RemoveFromEnd(TEXT("_C"));
		return Name;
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

	static bool SplitModule(const FName& Name, FString& OutModule, FString& OutShort)
	{
		return Name.ToString().Split(TEXT("/"), &OutModule, &OutShort, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	}

	FName WithoutModule(const FName& Name)
	{
		FString Module, Short;
		return SplitModule(Name, Module, Short) ? FName(*Short) : Name;
	}

	FName FindMirror(const URigHierarchy& Hierarchy, const FName& Name)
	{
		auto Exists = [&Hierarchy](const FName& Control) { return Hierarchy.Contains(FRigElementKey(Control, ERigElementType::Control)); };
		const FName Direct = MirrorName(Name);
		FString Module, Short;
		if ((Direct != Name && Exists(Direct)) || !SplitModule(Name, Module, Short))
		{
			return Direct;
		}
		const TArray<FRigElementKey> Controls = Hierarchy.GetAllKeys(false, ERigElementType::Control);
		auto FindByShortName = [&Controls](const FName& Wanted)
		{
			const FRigElementKey* Found = Controls.FindByPredicate([&Wanted](const FRigElementKey& Key) { return WithoutModule(Key.Name) == Wanted; });
			return Found ? Found->Name : FName();
		};
		const FName OtherShort = MirrorName(FName(*Short));
		if (OtherShort != FName(*Short))
		{
			const FName Found = FindByShortName(OtherShort);
			return Found.IsNone() ? Name : Found;
		}
		// "Arm/Stretch" has no side of its own. Its module does: follow a control in it that has one.
		for (const FRigElementKey& Key : Controls)
		{
			FString KeyModule, KeyShort, OtherModule, Unused;
			if (!SplitModule(Key.Name, KeyModule, KeyShort) || KeyModule != Module || MirrorName(FName(*KeyShort)) == FName(*KeyShort))
			{
				continue;
			}
			const FName Partner = FindByShortName(MirrorName(FName(*KeyShort)));
			if (!Partner.IsNone() && SplitModule(Partner, OtherModule, Unused) && OtherModule != Module)
			{
				const FName Found(*(OtherModule + TEXT("/") + Short));
				return Exists(Found) ? Found : Name;
			}
		}
		return Name;
	}

	FName MirrorName(const FName& Name)
	{
		static const TCHAR* const Pairs[][2] = { { TEXT("_l_"), TEXT("_r_") }, { TEXT("Left"), TEXT("Right") }, { TEXT("left"), TEXT("right") } };
		const FString Text = Name.ToString();
		for (const TCHAR* const (&Pair)[2] : Pairs)
		{
			if (Text.Contains(Pair[0], ESearchCase::CaseSensitive))
			{
				return FName(*Text.Replace(Pair[0], Pair[1], ESearchCase::CaseSensitive));
			}
			if (Text.Contains(Pair[1], ESearchCase::CaseSensitive))
			{
				return FName(*Text.Replace(Pair[1], Pair[0], ESearchCase::CaseSensitive));
			}
		}
		if (Text.EndsWith(TEXT("_l")) || Text.EndsWith(TEXT("_r")))
		{
			const TCHAR Side = Text[Text.Len() - 1];
			return FName(*(Text.LeftChop(1) + (Side == TEXT('l') ? TEXT("r") : Side == TEXT('L') ? TEXT("R") : Side == TEXT('r') ? TEXT("l") : TEXT("L"))));
		}
		return Name;
	}
}
