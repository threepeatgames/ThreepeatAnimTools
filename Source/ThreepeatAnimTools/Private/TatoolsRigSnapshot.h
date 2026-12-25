// Copyright Threepeat LLC, 2024. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TatoolsPickerPreset.h"

namespace TatoolsPrivate
{
	struct FRigInfo;

	enum class ESnapshotView : uint8
	{
		/** The front, or a view from the side or a corner when that shows the controls much better. */
		Automatic,
		Front,
		Back,
		Left,
		Right,
		Corner
	};

	struct FSnapshotOptions
	{
		ESnapshotView View = ESnapshotView::Automatic;
		bool bDrawSkeleton = true;
		/** Also replace the preset's buttons with one per control, placed over the body and in finger grids. */
		bool bPlaceButtons = false;
	};

	/**
	 * Photographs the character of a rig in its reference pose, away from the level, draws its skeleton on top,
	 * and stores the picture in the preset. The preset is only changed on success.
	 */
	bool TakeRigSnapshot(const FRigInfo& Rig, const FSnapshotOptions& Options, FTatoolsPickerPreset& Preset, FString& OutError);

	/** Stores what the level viewport shows as the background. */
	bool TakeViewportSnapshot(FTatoolsPickerPreset& Preset, FString& OutError);

	/** A small picture of the level viewport as base64 PNG. */
	bool TakeThumbnail(FString& OutPng, FString& OutError);

	/** Stores a PNG or JPG file as the background. */
	bool LoadBackgroundFile(const FString& FilePath, FTatoolsPickerPreset& Preset, FString& OutError);
}
