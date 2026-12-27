# Changelog

All notable changes to Tatools are listed here. The section for a version becomes the text of its GitHub Release.
Add a new section with `python Scripts/repo_tools.py bump <version>`.

## [2.1.0] - Unreleased

**Updating from 2.0.1 or older by hand?** The classic picker keeps your selection sets and shot buttons in `Content/Picker/DataAssets/DT_ThreepeatPicker2.uasset` inside the plugin. If you delete the old plugin folder, copy that file first and put it back in the same place. Unzipping over the old folder keeps it. From 2.1.0 on, updates keep them by themselves.

### Added
- **Tatools Preset Picker** (Tools > Tatools): a new picker with one preset per kind of character.
  - Edit layout mode: move, add, recolor and delete buttons and selection sets, with undo.
  - *New from this rig* photographs the character with its skeleton and places a button for every control, so rigs with their own control names work too. Animals and machines are photographed from the side or a corner when the front would hide too much.
  - Backgrounds can be a photo of the character (front, back, side or from a corner), the level viewport, or a picture file.
  - Import and export presets as one `.tatools.json` file with the background included. Project presets are saved in `Config/Tatools/Presets`.
  - Load presets from Data Tables and save them to one. Tables made for the classic picker bring their selection sets along.
  - The matching preset is selected with the character. If several fit equally well, you choose once and Tatools remembers. *Lock* keeps the preset whatever is selected.
  - Drag to select several buttons. Shift adds and Ctrl removes.
- **Helpers** around the character in the new picker, where the classic one has them: pose and key buttons, Align to First/Last, Shift First/Last to Now and Euler, a list of the characters in the shot, and buttons that open your Level Sequences and levels (Ctrl+click to set).
- Selection sets in the new picker are filled with Ctrl+click and renamed with Alt+click.
- The Mannequin and MetaHuman preset has the classic picker's IK/FK switches, toes, weapon and Attach controls, and the Body + IK Feet and Body + IK Hands/Feet sets.
- **Seamless loops**: close a loop with an inertialized blend, on the rig's keys in Sequencer or on a copy of an Anim Sequence. Can find the best loop in a longer clip, and keep or remove travel.
- **Insert animation**: bake a clip, such as a markerless mocap take, onto the current rig at the playhead and blend it with the keys around it. The clip starts where the character is, facing the same way. Clips for another skeleton go through an IK Retargeter.
- **Poses and keys** in the new picker: copy, paste and mirror poses, key the selected controls or the whole rig, and save poses with a picture.
- **Blocking to spline**: turns stepped poses into smooth motion. Poses stay on their frames, holds stay holds, and planted feet stay put.
- **Switch IK/FK** without changing the pose (#11).
- **Clean up**: hold planted feet still, also on retargeted clips where every step slides, remove shaking from keys or clips, and take out keys that are not needed.
- **Clean up take**: one button that smooths the keys, matches the travel to the steps, locks planted feet and reduces keys, with one undo. Also available to Blueprints and Python.
- **Match travel to steps**, an option of *Lock planted feet*: when a retargeted character travels further, or less far, than its legs step, its travel is corrected first, so that holding the feet does not stretch the legs.
- **Hold foot turn**, an option of *Lock planted feet*: feet no longer slide on walks that were turned later. The sole is held instead of the ankle, and real turns on the ball of the foot stay.
- **Process many clips**: retarget, smooth and loop the clips selected in the Content Browser.
- Presets can have several pages, on/off switches and sliders.
- Modular Control Rigs work in all the new tools.
- All text in the new picker can be translated (#7). No translations are included yet.
- Both pickers can be opened from the Tools menu.
- Preset, loop and insert functions are available to Blueprints and Python.
- One release now covers every supported engine, UE 5.6 to 5.9 (see `Scripts/engines.json`), built automatically when a `v*` tag is pushed.
- Make Hold: the overshoot option now works. It springs past the held value using the curve's incoming velocity, then settles (experimental).
- `LogTatools` log category. Run `Log LogTatools Verbose` in the console to see debug output.

### Changed
- Picker buttons only look at Level Sequences that are already open, instead of loading every Level Sequence in the project on each click.
- Make Hold settings renamed: `OvershootSpringConstant`, `OvershootDamping`, `OvershootPrerollHistorySeconds`. Old names are redirected.
- Filters no longer write warnings to the Output Log during normal use.
- Plugin descriptor: correct version, Animation category, editor-only platforms, Default loading phase, docs and support links.
- The build no longer uses the LevelSequenceEditor module's private headers, which makes new engine versions less likely to break it.

### Fixed
- Updating Tatools no longer erases the selection sets and shot buttons saved with the classic picker. Your project keeps a copy in `Config/Tatools/ClassicPicker`.
- The plugin now turns on the plugins the picker depends on (Control Rig, Sequencer Scripting, Python, Editor Scripting Utilities). Without them the classic picker could fail to load.
- Every finger control can be selected in the new picker, including `middle_01_r_ctrl` (#12). In the classic picker, `middle_01_r_ctrl` and `indextoe_02_r_ctrl` select their control again.
- Picker buttons (Align to Key, Shift Keys) no longer change the default settings shown in the Curve Editor's filter panel.
- Shift Keys to Playhead no longer crashes in curve editors without a timeline, and is greyed out there.
- Applying a filter from the picker no longer stops the editor if the Sequencer has no curve editor.
- Scroll Sequencer View now scrolls to the bottom when asked to (it always went to the top).
- Make Hold no longer adds a duplicate key when the hold is shorter than two frames.

## [2.0.1] - 2024-12-01

Released separately for UE 5.4, 5.5 (tags `REL2_0_1_UE54`, `REL2_0_1_UE55`) and UE 5.6 (`REL2_0_1_UE56`, 2025-06-19).
