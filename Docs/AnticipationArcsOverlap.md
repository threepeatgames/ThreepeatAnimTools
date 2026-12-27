# Anticipation, arcs and overlap

A wizard that adds wind-ups, curved paths and trailing parts to smooth keys. You tune each one with sliders and see it on the character right away. Open it from **Tools > Tatools > Anticipation, Arcs and Overlap**, or under **Blocking** in the Tatools Preset Picker.

It works after [Blocking to spline](Blocking.md) and on any other animation with smooth keys on a Control Rig, such as a mocap take.

1. Set a range with I and O in Sequencer, or leave it empty to use the playback range. To change only some parts, select their controls.
2. Press **Start** and go through the pages. Turn on looping in Sequencer and press **Play** to watch while you move the sliders. **Show original** compares.
3. Press **Keep changes** on the last page. One undo takes everything back. **Cancel**, or closing the window, puts the keys back.

| Page | Setting | What it does |
| --- | --- | --- |
| Anticipation | Size | How far a part goes the other way before a move, as a share of the move. |
| | Length | How long the wind-up takes. It is taken from the hold before the move. |
| Arcs | Amount | How much a path bends. |
| | Direction | *Around the shoulder* swings IK hands and never makes an arm reach further than in your poses. *Up* and *Down* bend everything that travels, also the hips. |
| Overlap | Delay | How late the parts furthest from the hips arrive. The parts in between get a share of it. |
| | Follow-through | How far the late parts swing past the pose before they settle. |

Good to know:

- **Anticipation and arcs keep your poses.** The changes go between them, and moves arrive on the same frame.
- **Overlap makes parts late on purpose.** In a hold they settle on your pose. In a pose without a hold they do not get there completely.
- **A move needs a hold before it to wind up.** Without one, the move before it already does that job. The window says how many moves were left out.
- **The legs, and the controls that carry the feet, are left alone**, so that planted feet do not slide. For rigs with other names, fill in the foot controls on the first page.
- **The first and last frame of the range stay as they are.**
- **Tune everything in one go.** To change it later, undo and start again. A second pass would add to the first.

Known limits:

- A hand that rests on a table or holds something moves too when its keys move. Select only the other controls.
- A large wind-up of the hips can straighten a leg, because the feet stay.
- Stepped keys, controls that change space, and rotations that jump by a full turn are left out. The first page after Start says which.

From Python:

```python
import unreal
settings = unreal.TatoolsPolishSettings()
settings.anticipation = 0.2
settings.overlap = 0.0  # 0 leaves it out
print(unreal.TatoolsLoopLibrary.add_polish(settings))
```
