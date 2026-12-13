![KHARVOX THIEF](assets/branding/kharvox-thief-banner.png)

# KHARVOX THIEF

An OpenXR VR mod for **UNCHARTED: Legacy of Thieves Collection** on Windows. Play **A Thief’s End** and **The Lost Legacy** with stereoscopic rendering, headset tracking and motion controllers, or use **3D Cinema Game** to play on a virtual 3D screen.

## Features

- Fully playable first-person VR mode
- Manual reloads
- Physical melee interactions
- Stereoscopic cutscenes
- Room-scale VR with six degrees of freedom (6DoF)
- Left Hand Mode

## Requirements

You need a legally obtained copy of **UNCHARTED: Legacy of Thieves Collection**. The mod had been developed for the Steam version. Compatibility with the Epic Games Store version and other versions is unknown.

[Installation](#installation) · [Controller bindings](#controller-bindings) · [Building from source](#building-from-source)

## Installation

1. Install the PC game and connect your headset.
2. Extract the release ZIP to a writable folder, open `KHARVOX-THIEF`, and run `ThiefLauncher.exe`.
3. Pick your VR game options and hit the **Start** button within the launcher.

**Do not start the game in Steam first!** The launcher will load it for you.

**3D Cinema Game** requires either a gamepad, such as an Xbox or PlayStation controller, or a Steam Frame Controller.

## Controller bindings

With the default layout, move with the **left stick** and turn with the **right stick**. Pull the weapon-hand trigger to fire. Squeeze the grip at your weapon-side shoulder to draw or holster. With **Manual reload** enabled, take ammo from the opposite shoulder and bring it to the weapon.

The attic toy pistol in *A Thief’s End* uses the game’s own reload. Release the trigger, then squeeze and release the grip on your weapon hand away from your shoulder.

| Left controller | Right controller |
| --- | --- |
| ![Default left controller bindings](assets/controller-panels/left-controller.png) | ![Default right controller bindings](assets/controller-panels/right-controller.png) |

**Left Hand Mode** puts the weapon and holster on the left. **Keep standard sticks** keeps movement on the left stick and turning on the right, with standard face buttons. **Stick swap only** moves with the right stick and turns with the left. **Full Button Swap** also swaps the face buttons. Vehicles, mounted guns and lockpicking keep their usual controls. Open **Help** in the launcher for the controls.

## Launcher settings

| Launcher tab | Settings |
| --- | --- |
| **Rendering** | Choose first-person **Full VR** or play on a virtual screen in **3D Cinema Game**. **Stereoscopic Cinema** adds depth to rendered cutscenes in Full VR. Raise **Render target scale** for a sharper image or lower it for better performance. **DLSS Frame Generation (2×)** generates an extra frame between rendered frames. **Disable Cracktro** skips the startup intro. |
| **Movement** | Choose crouch behavior, movement direction, and snap or smooth turning. Select your **Left Hand Mode** layout here. Increase **Stick deadzone** if you move or turn with the sticks at rest. Adjust **Index grip pressure** to set how firmly you must squeeze an Index controller to activate its grip. |
| **VR Options** | **Body Visibility** in Full VR defaults to **Body IK**, which shows your tracked arms and hands. Choose **Hands Only** to hide sleeves and accessories and see just your hands. **Virtual gunstock** steadies a two-handed long gun near your shoulder. **Fast weapon switch** speeds up stick-based weapon changes in *A Thief’s End*. **Original Gun Accuracy** uses the game’s weapon spread. Enable **Manual reload** for physical reloading. **Gun Laser** defaults to on and shows the laser with a two-handed grip in Full VR. In 3D Cinema Game the laser is always enabled. Toggle **Game HUD** to show or hide in-game indicators. |
| **Cheats** | **God Mode** protects against damage. **Infinite Ammo** preserves reserve ammo. **No Reload** lets you keep firing. **Stealth Mode** makes enemies less likely to see you. They can still hear you. |

For troubleshooting, turn on **Enable Logging** under **Rendering**, reproduce the issue, then select **Help → Open logs**.

## Building from source

The native mod uses CMake 3.24 or newer, a Windows x64 C++20 toolchain and the Windows SDK. The CMake project expects these dependencies in the local source tree before configuration.

| Local directory | Upstream source |
| --- | --- |
| `third_party/openxr` | [Khronos OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) |
| `third_party/safetyhook` | [SafetyHook](https://github.com/cursey/safetyhook) with [Zydis](https://github.com/zyantific/zydis) |
| `third_party/ngx` | [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) |
| `third_party/renderdoc` | [RenderDoc application header](https://github.com/baldurk/renderdoc/blob/v1.x/renderdoc/api/app/renderdoc_app.h) |
| `third_party/circle` | Selected components from [KHARVOX CIRCLE](https://github.com/CactusVRStudios/KHARVOX-CIRCLE) arranged under the paths in `CMakeLists.txt` |

The public tree contains the mod and launcher source. Building the packaged launcher also requires the local runtime payload and assets. Use a release package to play.

## Support

[![Support Cactus VR Studios on Ko-fi](assets/branding/ko-fi-support.png)](https://ko-fi.com/cactusvrstudios)
