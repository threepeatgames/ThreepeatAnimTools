# Seamless loops and mocap

These tools are at the bottom of the Tatools Preset Picker.

## Seamless loop

The blend is inertialized: at the seam the motion carries on with the speed it had, and eases into the other side. Nothing outside the blend changes.

- **Loop keys in Sequencer** works on the selected character's Control Rig. Set the range with I and O in Sequencer, or leave it empty to use the playback range. With controls selected, only those change. Ctrl+Z undoes it.
- **Make looping copy of clip** works on the Anim Sequence picked under *Insert animation* and saves a new asset ending in `_Loop`.

| Setting | What it does |
| --- | --- |
| Blend Seconds | Length of the blend. Try 0.15 to 0.3 for walks and runs, longer for idles. |
| Blend | Change the end, the start, or both sides equally. |
| Travel | *Keep* lets each cycle carry on from where the last one ended. *In Place* takes the travel out. |
| Find Best Range | Clips only. Finds the frames that match best and trims to them first. |
| Travel Names | The bones and controls that can carry the character. Add yours if they have other names. |

## Insert a Meshcapade take

Meshcapade's capture is now Epic's *MetaHuman Animator Markerless Motion Capture* plugin (UE 5.8 and later, free on Fab). Any other Anim Sequence works the same way.

1. Process your video in a MetaHuman Performance asset and choose **Export Animation**.
2. Open the Level Sequence, select the character, and put the playhead where the take should start.
3. Under **Insert animation (mocap)**, pick the exported clip. If it is for another skeleton, also pick an IK Retargeter.
4. To loop it first, use **Make looping copy of clip** with *Find Best Range* on. The copy is picked for you.
5. Press **Insert at playhead**.

The clip replaces the rig's keys for its length and blends with the keys before and after it. Keys land on whole frames, also when the clip has another frame rate than the sequence.

With *Start At Character* on, the clip starts where the character's hips are and faces the same way. The root bone gives the direction when it moves with the character, and the hips do when it stays at the origin, as in raw mocap. Turn it off to play the clip where it was recorded: a clip recorded with Tatools Studio goes back to its place in the level, even when the character stands somewhere else or moves. When that is more than 50 cm from the keys around it, the character jumps there, because a blend would look like gliding. Other clips start from the character's own origin. The height is kept either way.

Known limits:

- The rig needs a Backwards Solve.
- *Start At Character* needs a bone named `pelvis` or `hips`.

## Clean up

**Clean up take** runs the tools below in one go, with the settings shown there: smooth the keys, match the travel to the steps, lock planted feet, then reduce keys. It works on the whole rig, whatever is selected, over the selection range (I and O in Sequencer) or the playback range. A message tells you what each step did. Steps that do not apply are skipped and it says why, for example when the legs use FK. If a step goes wrong, no key changes. One Ctrl+Z takes it all back.

From Python:

```python
import unreal
settings = unreal.TatoolsCleanUpSettings()
settings.smooth_cutoff_hz = 8.0
print(unreal.TatoolsLoopLibrary.clean_up_take(settings))
```

- **Lock planted feet** finds when each foot is on the ground in the range (I and O in Sequencer) and holds it still in the scene, also when the root control carries the character forward. It works on the IK foot controls, so the legs must be in IK. Tatools tells you if one is not. For a rig with other names or more legs, put its foot controls under *Foot Controls*, for example `L Leg/IK`, `R Leg/IK`, `L Arm/IK` and `R Arm/IK`. Run it before taking the travel out of a loop.
  - With *Find Limits* on, Tatools works out from the clip how planted feet move. Retargeted characters often travel further than their legs step, so that every planted foot slides. Tatools then tells you how much.
  - With *Match Travel* on as well, such a character is first made to travel as far as its legs step, so that holding the feet does not stretch the legs. Only the controls that carry it change: the root, or the hips, feet and hands together. The start, the direction and the height stay the same. Keys after the range move along, so the character does not jump there. Clips with little sliding, and clips on the spot, are left alone. If the character has to end up at an exact place, turn this off and check the knees.
  - The sole is held, not the ankle: the heel while the foot lands, then the ball until the toe leaves, so the foot can still roll. Tatools finds the ball from a bone with `ball` or `toe` in its name. Without one it holds the control itself, and tells you so.
  - With *Hold Foot Turn* on, a planted foot that turns along with the body, as after turning a finished walk, also keeps its direction. A foot that turns on its own ball keeps its turn. The body's direction never changes.
  - A walk that both travels too far and was turned later is the hardest case. Clean it up first and turn it after, then run *Lock planted feet* again. Turning only the character while its path stays straight makes it skate, and that cannot be fixed here.
  - Turn *Find Limits* off to set *Max Speed* and *Max Height* yourself, for example if it finds too few steps.
- **Smooth keys in Sequencer** removes shaking faster than the number you set. 8 Hz suits most takes. Lower values also soften fast moves. With controls selected, only those change.
- **Make smooth copy of clip** does the same to a copy of the picked Anim Sequence, ending in `_Smooth`.
- **Reduce keys** takes out keys that are not needed, over the same range. The number is how far a curve may move from where it is now: centimeters for locations, degrees for rotations, and a hundredth of it for scales and sliders. Try 0.1 first. With controls selected, only those change.

## Many clips at once

Select Anim Sequences in the Content Browser and press **Process selected clips** under *Process many clips*. Each clip can be retargeted to the current character, smoothed and looped, in that order. The originals are not changed. Clips with problems are listed in the Output Log.
