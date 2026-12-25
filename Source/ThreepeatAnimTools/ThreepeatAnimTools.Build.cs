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
				"EditorSubsystem",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"AssetDefinition",
				"AssetRegistry",
				"AssetTools",
				"Blutility",
				"ClassViewer",
				"ContentBrowser",
				"ControlRig",
				"ControlRigEditor",
				"DesktopPlatform",
				"EditorFramework",
				"IKRig",
				"ImageCore",
				"InputCore",
				"Json",
				"JsonUtilities",
				"Projects",
				"PropertyEditor",
				"PythonScriptPlugin",
				"RenderCore",
				"RHI",
				"RigVM",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UMG",
				"UMGEditor",
				"UnrealEd",
				"WorkspaceMenuStructure",
				"LevelSequence",
				"LevelSequenceEditor",
				"MovieScene",
				"MovieSceneTracks",
				"MovieSceneTools",
				"Sequencer",
				"SequencerCore",
				"SequencerScripting",
				"SequencerWidgets",
				"TimeManagement",
			}
		);
	}
}
