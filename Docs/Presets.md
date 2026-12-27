# Presets

A preset holds everything the picker needs for one kind of character: buttons, selection sets, the background picture, and which rigs it is for.

## Make one for your character

1. Open a Level Sequence with your character's Control Rig and select the character.
2. Open **Tools > Tatools > Tatools Preset Picker**.
3. Choose **Preset > New from this rig**. Tatools photographs the character with its skeleton and places a button for each control. Fingers and toes go in grids underneath. The photo shows the front, or the side or a corner when that shows the controls much better, for example on an animal. Pick a view under **Background** to choose it yourself.
4. Turn on **Edit layout** and tidy up.

In Edit layout: drag to move, Shift+click to pick several, Delete to remove, arrow keys to nudge (Shift for 10 units), Ctrl+Z to undo. *Add button* and *Add selection set* use the controls selected on the rig. Changes are saved as you make them.

The preset that ships with Tatools is never changed. Editing it makes a copy in your project.

## Selection sets and helpers

They sit around the character, in the places they have in the classic picker, and work without Edit layout. When a preset has buttons in those places, the helpers get a column on each side of the character instead.

- **Selection sets**: click to select, Shift+click to add, Ctrl+Shift+click to take out. Ctrl+click fills the set with the controls selected on the rig, Alt+click renames it, and *+* makes a new one.
- **Character**: the first list in the toolbar shows every rig in the open Level Sequence. Pick one to work on it. *Select rig* selects that character in the level and its track in Sequencer. *All* selects every control of the rig, and *Body* leaves out root, global and body offset.
- **Pose, Key and Filter**: see [PosesAndKeys.md](PosesAndKeys.md). The filters work on the keys selected in the Curve Editor.
- **Level Select and Level Sequence Select**: Ctrl+click a button to keep the open Level Sequence or level on it, then click to open it. Alt+click empties it. You are asked about unsaved work before another level opens. These buttons are saved for you and this project, not in the preset.

## Change the background

The **Background** menu can photograph the character again (best view, front, back, side or from a corner, with or without the skeleton), use the level viewport, or load a PNG or JPG. *Photograph character* keeps your buttons. *Photograph and place buttons* replaces the ones on the main page, except switches and sliders.

## Pages, switches and sliders

- **New page** starts an empty page, for example for the face. *Add button* puts new buttons on the page you are on. To move a button or rename a page, change *Page* under *Picked button*. **Show Controls** switches between pages.
- *Pages Below* under *Preset settings* keeps the upper part of the main page in view on every page, so a page only replaces what is below that height. *Main Page Name* is the name of the main page in the list. The Mannequin preset uses both for Fingers and Toes.
- *Kind* makes a button select its controls, turn them on and off, or work as a slider. Sliders run from *Min* to *Max*. *Add button* picks the kind from the control you selected.
- Switches and sliders change the rig the way the viewport does, so they are keyed when Auto Key is on.

## Automatic selection and locking

With **Auto select** on, selecting a character switches to the preset that fits it. Tatools looks for, in order:

1. the preset you last picked for this rig,
2. a preset that lists the Control Rig,
3. a preset that lists the skeleton,
4. a preset whose controls are nearly all on the rig (at least 90%).

If two presets fit equally well, nothing changes and Tatools asks you to pick. It remembers the answer. Rigs and skeletons are listed under *Preset settings* in Edit layout.

**Lock** keeps the current preset whatever you select.

## Share presets

- **Files**: *Preset > Export file* writes one `.tatools.json` with the background inside. *Import file* adds it on another machine. A preset with the same name is never overwritten.
- **Source control**: project presets are in `Config/Tatools/Presets`. Check that folder in to share them with your team.
- **Data Tables**: *Save to Data Table* writes the preset as a row of a table with the `TatoolsPickerPreset` row type. *Load from Data Table* adds every row as a preset, so you can also edit presets as CSV. Classic picker tables work too: their selection sets are added to a copy of the preset you have open.

## Scripting

`TatoolsPresetSubsystem` is an editor subsystem:

```python
import unreal
presets = unreal.get_editor_subsystem(unreal.TatoolsPresetSubsystem)
print(presets.get_preset_names())
presets.set_active_preset("UE5 Mannequin and MetaHuman")
presets.set_preset_locked(True)
```
