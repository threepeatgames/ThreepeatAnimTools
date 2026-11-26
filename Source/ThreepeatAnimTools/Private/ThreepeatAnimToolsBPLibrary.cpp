// Copyright Threepeat LLC, 2024. All Rights Reserved.

#include "ThreepeatAnimToolsBPLibrary.h"
#include "ThreepeatAnimTools.h"
#include "TatoolsCompat.h"

#include "CurveEditor.h"
#include "CurveEditorAlignToLastKeyFilter.h"
#include "CurveEditorMakeHoldFilter.h"
#include "CurveEditorShiftKeysFilter.h"
#include "Filters/CurveEditorEulerFilter.h"

#include "Channels/MovieSceneFloatChannel.h"
#include "Editor.h"
#include "ILevelSequenceEditorToolkit.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "MVVM/CurveEditorExtension.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneSlomoSection.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/Package.h"
#include "UnrealClient.h"

#include "HAL/PlatformApplicationMisc.h"

namespace TatoolsPrivate
{
	/** Name returned by IAssetEditorInstance::GetEditorName() for the Level Sequence editor toolkit. */
	static const FName LevelSequenceEditorName(TEXT("LevelSequenceEditor"));

	/**
	 * Calls Func for the Sequencer of every Level Sequence that is currently open in an editor.
	 * Only looks at assets that are already open, so it never loads assets from disk.
	 */
	static void ForEachOpenLevelSequencer(TFunctionRef<void(const TSharedRef<ISequencer>&)> Func)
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

	/** Returns the curve editor hosted by a Sequencer, or null if it has none. */
	static TSharedPtr<FCurveEditor> GetSequencerCurveEditor(const TSharedRef<ISequencer>& Sequencer)
	{
		const TSharedPtr<UE::Sequencer::FSequencerEditorViewModel> SequencerViewModel = Sequencer->GetViewModel();
		if (!SequencerViewModel.IsValid())
		{
			return nullptr;
		}

		const UE::Sequencer::FCurveEditorExtension* CurveEditorExtension = SequencerViewModel->CastDynamic<UE::Sequencer::FCurveEditorExtension>();
		if (!CurveEditorExtension)
		{
			UE_LOG(LogTatools, Warning, TEXT("Sequencer has no curve editor extension; skipping filter."));
			return nullptr;
		}

		return CurveEditorExtension->GetCurveEditor();
	}

	/** Applies Filter to the selected keys in the curve editor of every open Level Sequence. */
	static void ExecuteFilter(UCurveEditorFilterBase* Filter)
	{
		if (!Filter)
		{
			return;
		}

		ForEachOpenLevelSequencer([Filter](const TSharedRef<ISequencer>& Sequencer)
		{
			TSharedPtr<FCurveEditor> CurveEditor = GetSequencerCurveEditor(Sequencer);
			if (!CurveEditor.IsValid())
			{
				return;
			}

			// Copy: applying the filter can change the selection we would otherwise be iterating.
			const TMap<FCurveModelID, FKeyHandleSet> SelectedKeys = CurveEditor->GetSelection().GetAll();

			FText TransactionText = FText::Format(NSLOCTEXT("CurveEditorFilterApply", "Filter Curves", "Filtered {0}|plural(one=Curve, other=Curves)"), CurveEditor->GetSelection().Count());
			FScopedTransaction Transaction(TransactionText);

			Filter->InitializeFilter(CurveEditor.ToSharedRef());

			TMap<FCurveModelID, FKeyHandleSet> OutKeysToSelect;
			Filter->ApplyFilter(CurveEditor.ToSharedRef(), SelectedKeys, OutKeysToSelect);

			// Clear their selection and then set it to the keys the filter thinks you should have selected.
			CurveEditor->GetSelection().Clear();

			for (const TTuple<FCurveModelID, FKeyHandleSet>& OutSet : OutKeysToSelect)
			{
				CurveEditor->GetSelection().Add(OutSet.Key, ECurvePointType::Key, OutSet.Value.AsArray());
			}
		});
	}

	/**
	 * Creates a throwaway filter instance. Settings passed from the picker go on this
	 * instance rather than the class default object, so the defaults shown in the
	 * Curve Editor's filter panel are left alone.
	 */
	template<typename FilterType>
	static FilterType* NewTransientFilter()
	{
		return NewObject<FilterType>(GetTransientPackage(), NAME_None, RF_Transient);
	}
}

UThreepeatAnimToolsBPLibrary::UThreepeatAnimToolsBPLibrary(const FObjectInitializer& ObjectInitializer)
: Super(ObjectInitializer)
{

}

#ifdef FUTURE_CLIPBOARD
void UThreepeatAnimToolsBPLibrary::ThreepeatAnimToolsClipboardInsert(FString contentsToPaste)
{
	/*// Get the Sequencer module
	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>("Sequencer");

	// Get the active sequencer (if any)
	TSharedPtr<ISequencer> ActiveSequencer = SequencerModule.FindSequencerForLevelEditor(GEditor->GetEditorWorldContext().World());

	if (ActiveSequencer.IsValid())
	{
		// Get the sequencer widget
		TSharedPtr<SWidget> SequencerWidget = ActiveSequencer->GetSequencerWidget();

		if (SequencerWidget.IsValid())
		{
			// Find the Curve Editor widget (this can vary depending on how the UI is set up)
			TSharedPtr<SWidget> CurveEditorWidget = SequencerWidget->FindWidget("SSequencerCurveEditor");

			if (CurveEditorWidget.IsValid())
			{
				// Bring the Curve Editor widget to the front
				FSlateApplication::Get().SetKeyboardFocus(CurveEditorWidget);
				UE_LOG(LogTemp, Warning, TEXT("Curves Editor brought to the front."));
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Curves Editor widget not found."));
			}
		}
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("No active Sequencer found."));
	}*/

	FPlatformApplicationMisc::ClipboardCopy(*contentsToPaste);
}
#endif

void UThreepeatAnimToolsBPLibrary::ThreepeatAnimToolsViewerSnapshot(FString fname) 
{
	FString fullpath = FPaths::ProjectContentDir() / fname;
	FScreenshotRequest::RequestScreenshot(fullpath, false, false);
}

/*
FString UThreepeatAnimToolsBPLibrary::ThreepeatAnimToolsClipboardThing(float Param)
{
	FString ClipboardContent;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardContent);
	UE_LOG(LogTemp, Warning, TEXT("Clipboard contents: %s"), *ClipboardContent);
	return ClipboardContent;
}*/


static void GetTimeDilationFloatChannels(ISequencer& Sequencer, TArray<FMovieSceneFloatChannel*>& OutChannels)
{
	UMovieSceneSequence* FocusedSequence = Sequencer.GetFocusedMovieSceneSequence();
	UMovieScene* MovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
	if (!MovieScene)
	{
		UE_LOG(LogTatools, Warning, TEXT("Invalid MovieScene"));
		return;
	}

	for (UMovieSceneTrack* Track : MovieScene->GetTracks())
	{
		UE_LOG(LogTatools, Verbose, TEXT("Found track: %s"), *(Track->GetDisplayName().ToString()));
		// Check if the track is a UMovieSceneFloatTrack and potentially represents time dilation
		if (UMovieSceneFloatTrack* FloatTrack = Cast<UMovieSceneFloatTrack>(Track))
		{
			for (UMovieSceneSection* Section : FloatTrack->GetAllSections())
			{
				if (UMovieSceneSlomoSection* SlomoSection = Cast<UMovieSceneSlomoSection>(Section))
				{
					// Point at the section's own channel (not a copy) so edits would land on the asset.
					OutChannels.Add(&SlomoSection->FloatCurve);
				}
			}
		}

		// Add additional checks for other track types that could control time dilation
		// For example, UMovieSceneParameterTrack for custom time dilation parameters
	}
}

float UThreepeatAnimToolsBPLibrary::ApplyTimeDilationToSelection()
{
	UE_LOG(LogTatools, Verbose, TEXT("ApplyTimeDilationToSelection Called!"));

	TatoolsPrivate::ForEachOpenLevelSequencer([](const TSharedRef<ISequencer>& Sequencer)
	{
		TArray<FMovieSceneFloatChannel*> Channels;
		GetTimeDilationFloatChannels(*Sequencer, Channels);
		UE_LOG(LogTatools, Verbose, TEXT("Found %d dilation channels"), Channels.Num());
	});

	return -1;
}

float UThreepeatAnimToolsBPLibrary::ThreepeatExecuteEulerFilter()
{
	TatoolsPrivate::ExecuteFilter(TatoolsPrivate::NewTransientFilter<UCurveEditorEulerFilter>());
	return -1;
}

/*
---,profileName,selectionSets,levelFavorite1,levelFavorite2,sequenceFavorite1,sequenceFavorite2
NewRow,"Default","((selectedControls=(""head_ctrl"",""body_ctrl""),name=""0r""),(selectedControls=,name=""1""),(selectedControls=,name=""2""),(selectedControls=,name=""3""),(selectedControls=,name=""4""),(selectedControls=,name=""5""))","","","/Script/LevelSequence.LevelSequence'/Game/WEEK8/BlankDoubleManny.BlankDoubleManny'","None"
*/

FString UThreepeatAnimToolsBPLibrary::SelectionSetToString(const TArray<FName>& Controls, const FString& SetName)
{
	FString retval = TEXT("(selectedControls=");

	if (Controls.Num() > 0) {
		retval += TEXT("(");
	}

	bool isFirst = true;
	for (const FName& ctrl : Controls) {
		if (!isFirst) {
			retval += TEXT(",");
		}
		retval += TEXT("\"\"") + ctrl.ToString() + TEXT("\"\"");
		isFirst = false;
	}

	if (Controls.Num() > 0) {
		retval += TEXT(")");
	}

	retval += TEXT(",name=\"\"") + SetName;
	
	retval += TEXT("\"\")");
	return retval;
}

float UThreepeatAnimToolsBPLibrary::ThreepeatExecuteAlignToKeyFilter(bool bAlignToFirst)
{
	UCurveEditorAlignToLastKeyFilter* CurveFilter = TatoolsPrivate::NewTransientFilter<UCurveEditorAlignToLastKeyFilter>();
	CurveFilter->bAlignToFirst = bAlignToFirst;
	TatoolsPrivate::ExecuteFilter(CurveFilter);
	return -1;
}

float UThreepeatAnimToolsBPLibrary::ThreepeatExecuteShiftKeysFilter(bool bAlignFirst)
{
	UCurveEditorShiftKeysFilter* CurveFilter = TatoolsPrivate::NewTransientFilter<UCurveEditorShiftKeysFilter>();
	CurveFilter->bAlignFirstKeyToPlayhead = bAlignFirst;
	TatoolsPrivate::ExecuteFilter(CurveFilter);
	return -1;
}

void UThreepeatAnimToolsBPLibrary::ThreepeatScrollSequencerToTopOrBottom(bool bScrollToTop)
{
	TatoolsPrivate::ForEachOpenLevelSequencer([bScrollToTop](const TSharedRef<ISequencer>& Sequencer)
	{
		UMovieSceneSequence* RootSequence = Sequencer->GetRootMovieSceneSequence();
		UMovieScene* MovieScene = RootSequence ? RootSequence->GetMovieScene() : nullptr;
		if (!MovieScene)
		{
			return;
		}

		const TArray<UMovieSceneTrack*>& RootTracks = MovieScene->GetTracks();
		if (RootTracks.Num() > 0)
		{
			Sequencer->SelectTrack(bScrollToTop ? RootTracks[0] : RootTracks.Last());
		}
	});
}
