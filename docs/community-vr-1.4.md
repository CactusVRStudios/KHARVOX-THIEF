# Community VR port for KHARVOX THIEF 1.4

KHARVOX THIEF and the 1.4 attic toy-pistol fix are by Cactus and the upstream contributors. The community changes build on the 1.4 source, using the existing native input, weapon, camera and render adapters.

## Trying the controls

- Choose **Start Uncharted 4** or **Start The Lost Legacy**. In **Full VR**, turn on **Movement → Gesture traversal (experimental)** to try gesture locomotion and ledge shooting.
- Use both arms for a jump. On a ledge, hold the support grip and move the free hand in the desired direction. Bring it back to center or press the other grip to stop lateral travel. Release both grips to request a drop. The native animations and usable contacts still decide the outcome.
- Use both arms to build momentum on overhead bars and release the grips to request a jump. When pulling a grounded rope, alternate grips and pull towards yourself. Swim with strokes, then raise both hands while gripping to request a water exit.
- Squeeze the weapon-hand grip across your torso for a sidearm, or behind the weapon-side shoulder for a long gun. A gesture for the other slot requests a direct swap. Enable **Fast weapon switch** for eligible quick draws. The same-slot gesture stows the equipped weapon.
- The non-weapon trigger still requests ledge aim. Fire with the weapon-hand trigger. In left-handed mode these are the right and left triggers respectively. The support arm stays on the native contact. The native sidearm reload can run on a ledge even while **Manual reload** is on.
- **Keep standard sticks** keeps left-stick movement and right-stick turning with the weapon in the left hand.

## What has been verified

The C# launcher source compiled. Standalone checks passed for the two-arm jump, swimming strokes, hand-over-hand rope pull and ledge state classification. A native compile attempt stopped in the available CIRCLE headers. They lack the upstream tracking snapshot fields, including `bindingsEpoch`, `squeezeForce` and `trackpadForce`. A full native build and a headset pass for both campaigns are pending.

The native transport port briefly retains a recent stereo cinema pair in The Lost Legacy. The community 1.3 package's separate Pimax OpenXR layer, precision shot post-processing and camera hooks still need a native 1.4 comparison. Cactus can use the existing 1.3 branch and guide as references for those differences.
