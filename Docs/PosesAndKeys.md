# Poses and keys

These tools are around the character and under **Saved poses** in the Tatools Preset Picker. They work on the selected character's Control Rig at the Sequencer playhead, and Ctrl+Z undoes them.

| Button | What it does |
| --- | --- |
| Copy, Paste | Copies the pose and keys it at the playhead. With controls selected, only those are copied or changed. |
| Paste mirrored | Keys the copied pose with left and right swapped. |
| Mirror pose | Swaps left and right at the playhead. |
| Key selected, Key whole rig | Keys the values as they are now. |
| Switch IK/FK | Switches the arm or leg of the selected control. The controls that take over are first moved to where the limb is, so the pose stays the same. |
| Save pose | Saves the pose with a picture of the viewport. |

Click a saved pose to key it. Shift+click keys it mirrored. Poses are stored in `Config/Tatools/Poses`, so a team can share them through source control.

Notes:

- Mirroring pairs controls by name: `_l_` with `_r_`, and Left with Right. In a modular rig, each side has its own module, so `Arm/hand_l_ctrl` pairs with `Arm_1/hand_r_ctrl`. It reads each control's rest position on the rig, so the two sides may point different ways.
- Switching a hand-keyed arm keeps the hand, elbow and shoulder in place. Mocap can place the shoulders a little away from the rig's own, and FK keeps that but IK does not. The hand still stays, but the shoulder can move about 2.5 cm and the elbow up to 5 cm (measured with the UE5 Mannequin and its walk).
- The upper arm and forearm can roll if the FK pose twists them, as mocap does, because IK works out their roll by itself. On the UE5 Mannequin this can be 10 to 45 degrees. Legs are not affected.
- IK/FK switching needs a rig with a Backwards Solve, and a switch named like `arm_l_fk_ik_switch`.
- Poses do not include on/off switches. If a limb was in IK when you copied and is in FK when you paste, switch it first.
