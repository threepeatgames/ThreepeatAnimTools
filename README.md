# Threepeat Anim Tools (TATools)

This repository contains Unreal 5.6+ curve editor filters and a heavily-modified MetaHuman character picker that works for both Metahuman and UE5-Mannequin-based control rigs.

<!--![Picker full view](tatools_fullview.jpg "TATools Full View")-->
<img src="tatools_fullview.jpg" width=400 />

## What's in it

Open everything from **Tools > Tatools** in the level editor.

- **Preset Picker**: a control picker with a preset for each kind of character. See [Docs/Presets.md](Docs/Presets.md).
- **Poses and keys**: copy, mirror and save poses, and switch IK/FK without a pop. See [Docs/PosesAndKeys.md](Docs/PosesAndKeys.md).
- **Blocking to spline**: turn stepped poses into smooth motion that keeps its holds. See [Docs/Blocking.md](Docs/Blocking.md).
- **Seamless loops and mocap clean-up**: see [Docs/LoopsAndMocap.md](Docs/LoopsAndMocap.md).
- **Classic Picker**: the original picker for MetaHuman and Mannequin rigs.
- **Curve Editor filters**: Make Hold, Align to First/Last Key, Shift Keys to Playhead.

## Announcement/Walkthrough Video (click image to go to youtube video): 

[![Tatools Youtube Announcement and Tutorial](https://img.youtube.com/vi/xQKvecYSuEE/0.jpg)](https://www.youtube.com/watch?v=xQKvecYSuEE)



## License

See LICENSE.txt for more license info, but all portions of the picker that came from Epic's Metahuman picker are the sole property of Epic Games and licensed as Unreal-only content by them (not me).  
My modifications are released via the BSD 3-clause license so that you can use this in the Unreal Editor (5.4+) for commercial and noncommercial projects.

Support licenses are available on request, reach out to threepeatgames@gmail.com for more information.

## Background

I'm building and releasing these tools to make animating in Unreal easier and faster for everyone.  My motive is to share what I've learned and build a large YT and discord community dedicated to progressing animation in unreal (animations can be easily used all game engines).  If you like this tool, please head over to https://youtube.com/@threepeatgames and subscribe and check out the videos.

## Installation

See Announcement/Walkthrough Video (above) for detailed step-by-step instructions.

### Recommended: download a release

1. Go to [Releases](https://github.com/threepeatgames/ThreepeatAnimTools/releases) and download `ThreepeatAnimTools-<version>-UE<your engine>-Win64.zip`.
2. In your Unreal project, create a `Plugins` folder next to the `Content` folder if there isn't one.
3. Unzip into `Plugins`, so you have `Plugins/ThreepeatAnimTools/ThreepeatAnimTools.uplugin`.
4. Restart your Unreal project.

**Updating from 2.0.1 or older?** Close Unreal, then copy `Plugins/ThreepeatAnimTools/Content/Picker/DataAssets/DT_ThreepeatPicker2.uasset` somewhere safe before you replace the folder, and put it back in the same place afterwards. The classic picker keeps your selection sets and shot buttons in it. Later updates keep them by themselves.

Tatools is also available on [Fab](https://www.fab.com/listings/576ae5f6-df60-42cc-b0e7-5681beb6d585).

Older engines: UE 5.4 and 5.5 builds are on the 2.0.1 releases (`REL2_0_1_UE54`, `REL2_0_1_UE55`).

### From source (requires Visual Studio)

Cloning the repo gives you source code only, with no compiled binaries. This works only if your project is a C++ project and you have Visual Studio set up for Unreal.

1. In your project's `Plugins` folder, run `git clone https://github.com/threepeatgames/ThreepeatAnimTools`
2. Open the project. Unreal will offer to compile the plugin; click Yes.

## Building and releasing

Maintainers: see [Docs/Releasing.md](Docs/Releasing.md) for adding a new engine version and publishing a release. Changes are listed in [CHANGELOG.md](CHANGELOG.md).

## Supporting the project

If you want to support the project: https://buymeacoffee.com/threepeatgames

## Something's not working, what do I do?

Post an issue here with as much detail as needed to reproduce the issue.  Be descriptive!

## Pronunciation

 TATools sounds like tattoo and rhymes with pools.  Threepeat Anim Tools is also fine.
 
