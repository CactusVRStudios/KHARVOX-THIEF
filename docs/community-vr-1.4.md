# Community VR port for KHARVOX THIEF 1.4

KHARVOX THIEF and the 1.4 attic toy-pistol fix are by Cactus and the upstream contributors. The community changes build on the 1.4 source, using the existing native input, weapon, camera and render adapters.

## Trying the controls

- Choose **Start Uncharted 4** or **Start The Lost Legacy**. In **Full VR**, turn on **Movement → Free Climb (experimental)** to try gesture locomotion and ledge shooting.
- Use both arms for a jump. On a ledge, hold the support grip and move the free hand in the desired direction. Bring it back to center or press the other grip to stop lateral travel. Release both grips to request a drop. The native animations and usable contacts still decide the outcome.
- Use both arms to build momentum on overhead bars and release the grips to request a jump. When pulling a grounded rope, alternate grips and pull towards yourself. Swim with strokes, then raise both hands while gripping to request a water exit.
- Squeeze the weapon-hand grip across your torso for a sidearm, or behind the weapon-side shoulder for a long gun. A gesture for the other slot requests a direct swap. Enable **Fast weapon switch** for eligible quick draws. The same-slot gesture stows the equipped weapon.
- The non-weapon trigger still requests ledge aim. Fire with the weapon-hand trigger. In left-handed mode these are the right and left triggers respectively. The support arm stays on the native contact. The native sidearm reload can run on a ledge even while **Manual reload** is on.
- **Keep standard sticks** keeps left-stick movement and right-stick turning with the weapon in the left hand.

## Local 1.5 integration

The source merge uses Shaak4’s community-vr-1.4 at `bf31e99` and selected additions from community-vr-1.3 at `1eedf37`. The English and Spanish guides come from `60b366b`. The local launcher embeds the controls and uses the existing native VR runtime. No external community DLL or install script is required.

- Hold one or both grips to steer. Release a hand to move it freely. With both grips held, a wheel shows the turn. The stick takes priority.
- On a hanging rope, grip higher and pull down to ascend. Grip low and lift to descend. During a swim stroke, look down to dive or up to surface.
- Crouching in confirmed tall grass suppresses automatic room-scale walking while retaining stick input. The visual cover check uses the current player and a short grace period for stationary contact. The extra visual stimulus check applies only in Uncharted 4.
- The Pimax stereo cinema path softens the film edges inside the existing pointer bounds and converts the pair of eye quads to a projection when both eye poses are available. The Lost Legacy can hold a stereo cutscene frame for up to 45 ms across a brief gap in delivery.
- The camera follows the animated head during jumps, ledge catches, swimming and wading. It eases the crouch correction out over 380 ms. The left-handed pose in The Lost Legacy retains the calibrated primary hand when adding support.
- Keep the 1.4 launcher for comparison. Free Climb is optional. Holsters, launcher changes and cinema fixes are part of the 1.5 build even with the checkbox off.

Build the x64 Release targets `dxgi`, `thief-xr-size`, `thief-community-motion-check`, `thief-alpha-rig-check` and `thief-alpha-input-check`. Use `thief-alpha-rig-check --community-climb` for the grip and stick handoff. The local packaging process still needs the project's private runtime assets. Tests without a headset cannot verify scene-specific hand alignment, comfort, hiding or driving.

The general rig test with no arguments fails its eye anchor assertion in both the unmodified 1.4 source and this build. The separate movement, ledge and tracking cases run independently.

## Original 1.4 port status before this integration

The C# launcher source compiled. Standalone checks passed for the two-arm jump, swimming strokes, hand-over-hand rope pull and ledge state classification. A native compile attempt stopped in the available CIRCLE headers. They lack the upstream tracking snapshot fields, including `bindingsEpoch`, `squeezeForce` and `trackpadForce`. A full native build and a headset pass for both campaigns are pending.

The native transport port briefly retains a recent stereo cinema pair in The Lost Legacy. The community 1.3 package's separate Pimax OpenXR layer, precision shot post-processing and camera hooks still need a native 1.4 comparison. Cactus can use the existing 1.3 branch and guide as references for those differences.
