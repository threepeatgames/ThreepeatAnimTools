# Presets

A preset holds everything the picker needs for one kind of character: buttons, selection sets, the background picture, and which rigs it is for.

## Make one for your character

1. Open a Level Sequence with your character's Control Rig and select the character.
2. Open **Tools > Tatools > Tatools Preset Picker**.
3. Choose **Preset > New from this rig**. Tatools photographs the character with its skeleton and places a button for each control. Fingers and toes go in grids underneath.
4. Turn on **Edit layout** and tidy up.

In Edit layout: drag to move, Shift+click to pick several, Delete to remove, arrow keys to nudge (Shift for 10 units), Ctrl+Z to undo. *Add button* and *Add selection set* use the controls selected on the rig. Changes are saved as you make them.

The preset that ships with Tatools is never changed. Editing it makes a copy in your project.

## Change the background

The **Background** menu can photograph the character again (front, back or side, with or without the skeleton), use the level viewport, or load a PNG or JPG. *Photograph character* keeps your buttons. *Photograph and place buttons* replaces them.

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
