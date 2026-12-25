# Ideas

Improvements that are not built yet, with the largest time savers for animators first. Nothing here is promised.

## Mocap cleaning

- **Lock feet on stairs and slopes.** Foot height is measured from the lowest point of the whole range, so steps on higher ground are missed. It could be measured per step instead.
- **Lock hands.** The same method could hold hands that rest on a table, a wall or a weapon.
- **Clean up feet in *Process many clips*.** The batch can retarget, smooth and loop, but not match the travel or lock feet, because those work on Control Rig keys and clips have none. The travel could be matched on the root bone of a clip. Locking feet would also need an IK solve for the legs.
- **Match travel per part.** One share is used for the whole range. A take that walks, stops and then runs may need a different share for each part. For now, set a range around each part.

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
