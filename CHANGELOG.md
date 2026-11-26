# Changelog

All notable changes to Tatools are listed here. The section for a version becomes the text of its GitHub Release.
Add a new section with `python Scripts/repo_tools.py bump <version>`.

## [2.1.0] - Unreleased

### Added
- One release now covers every supported engine (see `Scripts/engines.json`), built automatically when a `v*` tag is pushed.
- Make Hold: the overshoot option now works. It springs past the held value using the curve's incoming velocity, then settles (experimental).
- `LogTatools` log category. Run `Log LogTatools Verbose` in the console to see debug output.

### Changed
- Picker buttons only look at Level Sequences that are already open, instead of loading every Level Sequence in the project on each click.
- Make Hold settings renamed: `OvershootSpringConstant`, `OvershootDamping`, `OvershootPrerollHistorySeconds`. Old names are redirected.
- Filters no longer write warnings to the Output Log during normal use.
- Plugin descriptor: correct version, Animation category, editor-only platforms, Default loading phase, docs and support links.
- The build no longer uses the LevelSequenceEditor module's private headers, which makes new engine versions less likely to break it.

### Fixed
- Picker buttons (Align to Key, Shift Keys) no longer change the default settings shown in the Curve Editor's filter panel.
- Shift Keys to Playhead no longer crashes in curve editors without a timeline, and is greyed out there.
- Applying a filter from the picker no longer stops the editor if the Sequencer has no curve editor.
- Scroll Sequencer View now scrolls to the bottom when asked to (it always went to the top).
- Make Hold no longer adds a duplicate key when the hold is shorter than two frames.

## [2.0.1] - 2024-12-01

Released separately for UE 5.4, 5.5 (tags `REL2_0_1_UE54`, `REL2_0_1_UE55`) and UE 5.6 (`REL2_0_1_UE56`, 2025-06-19).
