# Ideas

Improvements that are not built yet, with the largest time savers for animators first. Nothing here is promised.

## Mocap cleaning

- **Lock feet on stairs and slopes.** Foot height is measured from the lowest point of the whole range, so steps on higher ground are missed. It could be measured per step instead.
- **Lock hands.** The same method could hold hands that rest on a table, a wall or a weapon.
- **Clean up feet in *Process many clips*.** The batch can retarget, smooth and loop, but not match the travel or lock feet, because those work on Control Rig keys and clips have none. The travel could be matched on the root bone of a clip. Locking feet would also need an IK solve for the legs.
- **Match travel per part.** One share is used for the whole range. A take that walks, stops and then runs may need a different share for each part. For now, set a range around each part.

## Animating and acting

- **Blend towards a saved pose.** A slider that keys part of a pose, for example 30% of a smile or a lean.
- **Arcs and overlap after *Blocking to spline*.** Hands move in a straight line between two poses, and every part starts and stops together. Both could be added between the poses without changing them.
- **Switch IK/FK over a range**, not only at the playhead.
- **Offset layers of a performance.** Delay the head, spine and arms by a few frames for overlap, with one slider.

## Picker

- **Hair in rig photos.** Only skeletal meshes are photographed, so MetaHuman hair and beards are missing.
- **Even button placement at the feet.** Controls that share a place are spread out in turn, so the left and right foot can end up with a different pattern.
