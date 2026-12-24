# Seamless loops and mocap

Both tools are at the bottom of the Tatools Preset Picker.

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

The clip replaces the rig's keys for its length and blends with the keys before and after it.

Known limits:

- The clip plays where it was recorded, relative to the character. If the take starts away from the origin, the blend slides the character there. Move the character or the root control first.
- The rig needs a Backwards Solve.
- Foot sliding inside the take is not corrected.
