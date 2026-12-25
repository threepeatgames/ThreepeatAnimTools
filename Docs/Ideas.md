# Ideas

Improvements that are not built yet, with the largest time savers for animators first. Nothing here is promised.

## Mocap cleaning

- **Clean up a take in one press.** Insert, smooth, lock planted feet and reduce keys all exist as separate buttons. One button could run them in that order with one undo step, and also as an option of *Process many clips*.
- **Match travel to steps.** On retargeted clips where every planted foot slides, *Lock planted feet* holds the feet but the hips still travel too far, so the legs stretch. In our test, steps slid at about 150 cm/s in a walk and 290 cm/s in a jog, and holding them moved a foot up to 29 cm. *Find Limits* already measures how much of the travel is slide. Scaling the root's travel by that amount first would let the legs keep their length.
- **Lock feet on stairs and slopes.** Foot height is measured from the lowest point of the whole range, so steps on higher ground are missed. It could be measured per step instead.
- **Lock hands.** The same method could hold hands that rest on a table, a wall or a weapon.

## Animating and acting

- **Blend towards a saved pose.** A slider that keys part of a pose, for example 30% of a smile or a lean.
- **Tween slider.** Key a breakdown between the previous and next key, favoring either.
- **Switch IK/FK over a range**, not only at the playhead.
- **Offset layers of a performance.** Delay the head, spine and arms by a few frames for overlap, with one slider.

## Picker

- **Hair in rig photos.** Only skeletal meshes are photographed, so MetaHuman hair and beards are missing.
- **Even button placement at the feet.** Controls that share a place are spread out in turn, so the left and right foot can end up with a different pattern.

## Classic picker: two buttons that do nothing

Two buttons in `Content/Picker/ThreepeatAnimTools_CR_Picker` select nothing. Each needs one wire in the Event Graph:

- `middle_01_r_ctrl` (#12): the `selectControl` node after its click event has nothing connected to `ctrlName`. Connect the `middle_01_r_ctrl` variable node to it, as the buttons beside it do.
- `indextoe_02_r_ctrl`: its click event is not connected to anything. Connect it to a `selectControl` node like the one of `indextoe_02_l_ctrl`.

The asset was last saved with UE 5.5. Saving it in a newer engine stops older ones from opening it, so make the change in the oldest engine the plugin should support. Both controls can be selected in the Tatools Preset Picker.
