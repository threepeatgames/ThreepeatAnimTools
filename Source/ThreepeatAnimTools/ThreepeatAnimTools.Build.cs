// Copyright Threepeat LLC, 2024. All Rights Reserved.

using UnrealBuildTool;

public class ThreepeatAnimTools : ModuleRules
{
	public ThreepeatAnimTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Only public engine headers are used. Do not add other modules' Private folders to the
		// include path: those headers change without notice between engine versions and are the
		// most common reason a plugin stops compiling on a new engine release.

		// Modules whose types appear in this plugin's public headers.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"CurveEditor",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"AssetDefinition",
				"AssetTools",
				"ClassViewer",
				"EditorFramework",
				"InputCore",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"LevelSequence",
				"LevelSequenceEditor",
				"MovieScene",
				"MovieSceneTracks",
				"MovieSceneTools",
				"Sequencer",
				"SequencerCore",
				"SequencerScripting",
				"TimeManagement",
			}
		);
	}
}
