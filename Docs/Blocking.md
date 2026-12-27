# Blocking to spline

Turns stepped blocking into smooth motion without losing the timing you blocked. It is under **Blocking** in the Tatools Preset Picker.

A plain switch to cubic keys starts every move right after the last pose, so holds turn into slow drifts. This tool adds a key where each move should start, so a held pose stays held.

1. Block your poses with stepped (Constant) keys. Set a range with I and O in Sequencer, or leave it empty to use the playback range.
2. Press **Blocking to spline**. With controls selected, only those change. Ctrl+Z undoes it.
3. Play it back. To change the timing of a move, drag the column of keys where it starts.

| Setting | What it does |
| --- | --- |
| Move Speed | Higher makes moves shorter and holds longer. Try 1.5 for snappy motion. |
| Hold Drift | How far a held pose drifts towards the next one, so the character does not freeze. 0.03 is 3% of the way. 0 holds completely still. |
| Only Stepped Keys | Leaves controls without stepped keys alone. Turn it off to treat every key in the range as a pose. |
| Foot Controls | The IK controls that place the feet, for rigs with other names. |

What it does:

- **Poses stay as they are.** Each pose is the same on its frame as before. Curves do not swing past a pose, also after you move keys.
- **Controls without a key on a pose get one**, at the value they were holding. That keeps the keys in columns.
- **Keys one frame apart count as one pose** and are lined up on the frame with the most keys. Controls that are keyed on every frame are not lined up.
- **Moves get a length from how far the character goes**, about 0.4 seconds for 30 cm. Where there is no time to hold, the pose is passed through without stopping.
- **Planted feet stay put.** A foot that is within 1 cm of the same place in two poses is held there in between, also while the root moves over it.

Known limits:

- A foot can still move a few centimeters where the blocked pose is further than the leg can reach.
- If the last key in your range is already smooth, the motion from there to the next key changes slightly.
- Legs in FK can slide between poses. Block them in IK.
- A full spin needs a pose halfway, because the tool always turns the short way.
- Controls that change space in the range stay stepped, and so do on/off switches.
- It does not add arcs, anticipation or overlap. [A wizard](AnticipationArcsOverlap.md) does that afterwards.

From Python:

```python
import unreal
settings = unreal.TatoolsBlockingSettings()
settings.move_speed = 1.5
print(unreal.TatoolsLoopLibrary.blocking_to_spline(settings))
```
