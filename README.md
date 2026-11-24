# VR Vanilla Fixes

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg?style=flat-square)](LICENSE)

> A Fallout 4 VR F4SE plugin that fixes things the VR build of the game and F4SEVR get wrong: weapon parts that should be invisible, aim that never recovers from recoil, a material swap script function that reads the wrong layout, and slow loading with a large load order.

[API reference](docs/api/WeaponScenes.md)

## Table of Contents

- [What it fixes](#what-it-fixes)
- [Install](#install)
- [Configuration](#configuration)
- [Building mods with VR Vanilla Fixes](#building-mods-with-vr-vanilla-fixes)
- [Building VR Vanilla Fixes from source](#building-vr-vanilla-fixes-from-source)
- [License](#license)

## What it fixes

Fallout 4 VR runs on an older engine build than flat Fallout 4, and F4SEVR shares code written for the flat game. VR Vanilla Fixes corrects the differences below. It needs no other mod and changes no plugin, record or save.

- **Invisible weapon parts** - weapon mods hide parts with materials that are fully transparent (unused rails, stickers, alternate sights). Flat Fallout 4 does not draw them; Fallout 4 VR draws them as solid geometry. The fix hides those parts on equipped weapons, on weapons lying in the world and in the workbench preview, and shows them again when the material changes.
- **Recoil that never recovers** - a weapon whose aim model has a recoil spring of 0 keeps climbing after every shot and never returns. Such a weapon gets a spring of 150 while it is equipped, in either hand. Weak but nonzero springs are left as their author set them.
- **`ObjectReference.ApplyMaterialSwap`** - F4SEVR 0.6.21's version of this script function reads the flat game's layouts, which differ in VR. The plugin replaces it with a version that uses the VR layouts and keeps F4SE's behaviour: it swaps the materials of the reference's third- and first-person models and returns the reverse mapping.
- **Loading time with many mods** - after loading its data, the game asks for every weapon whether each leveled list holds it, and searches the same nested lists again on every path. One large load order asked 14.5 million times for 560 thousand distinct questions. Each list is now searched once and an answer is reused within a pass. The result is the same.
- **Save loading time with many mods** - a quest that stops on a save load removes the forms it created, and each removal scanned the whole form array one entry at a time. The scan now compares four entries per step. It needs a CPU with AVX2; without one the game's own scan stays.

Every fix checks the game's code before it changes anything. Where the code is not what it expects, that fix stays off and the log says which one.

## Install

Install the zip from [Releases](https://github.com/brunocatani/VR_Vanilla_Fixes/releases/latest) with your mod manager.

### Requirements

- Fallout 4 VR `1.2.72.0`. The plugin refuses any other game version.
- [F4SEVR](https://f4se.silverlock.org/) `0.6.21`.

### Files

A mod manager installs this into `Data`:

```text
F4SE/Plugins/VRVanillaFixes.dll
```

### Compatibility

- Mods that already hide the same weapon parts keep working: the plugin never shows a part another mod hid.
- When the hidden parts of a weapon change, the plugin sends the F4SE message `0x56564601` (no payload, game thread), so a mod that builds collision from the weapon's visible parts can rebuild it. [ROCK](https://github.com/brunocatani/ROCK) listens for it.

## Configuration

The settings file is in your Windows Documents folder:

```text
My Games/Fallout4VR/Mods_Config/VR_Vanilla_Fixes/VR_Vanilla_Fixes.toml
```

The plugin creates it with every option at its default the first time it starts, and later adds options a new version brings. Each option has its help above it as `##` lines, which the plugin rewrites; your own notes on single-`#` lines above an option stay with it. Restart the game after changing it.

| Table | Option | Default | Purpose |
| --- | --- | --- | --- |
| `[Fixes]` | `WeaponMaterialVisibility` | `true` | Hides weapon parts whose material makes them invisible. |
| | `RecoilRecovery` | `true` | Gives a recoil spring of 150 to a weapon whose aim model has none. |

The script function and the two loading fixes have no option.

Upgrading from a version that used `My Games/Fallout4VR/VR_Vanilla_Fixes/VR_Vanilla_Fixes.ini`: the first start carries the options you changed into the TOML file and deletes the INI and its folder.

The log is `Documents/My Games/Fallout4VR/F4SE/VRVanillaFixes.log`.

## Building mods with VR Vanilla Fixes

A mod that shows its own copy of a weapon (a holster, a display, a preview) can ask the plugin to hide that copy's invisible parts, and can report a weapon reference it moved or rebuilt. The interface is **WeaponScenes 1.0**, in [include/VRVanillaFixes/WeaponScenes.h](include/VRVanillaFixes/WeaponScenes.h). The header needs only the C++ standard library, and there is nothing to link.

```cpp
#include <VRVanillaFixes/WeaponScenes.h>

const vvf::api::WeaponScenesV1* scenes{};
if (auto* module = GetModuleHandleW(L"VRVanillaFixes.dll")) {
    if (auto query = reinterpret_cast<vvf::api::GetWeaponScenes>(GetProcAddress(module, vvf::api::kQueryExport)))
        scenes = query(vvf::api::kMajor, vvf::api::kMinor, sizeof(vvf::api::WeaponScenesV1));
}
```

If the plugin is not loaded or the query returns null, skip the calls. The [WeaponScenes page](docs/api/WeaponScenes.md) has the full reference.

## Building VR Vanilla Fixes from source

### Prerequisites

- Windows x64 with Visual Studio 2022 (v143 toolset and a Windows SDK), with Desktop development with C++.
- CMake 4.2 or newer, which RPS Framework's build requires.
- [vcpkg](https://github.com/microsoft/vcpkg), with the `VCPKG_ROOT` environment variable pointing to it.
- Checkouts of [CommonLibF4VR](https://github.com/ArthurHub/CommonLibF4VR) and [RPS Framework](https://github.com/brunocatani/RPS_Framework).

The plugin uses C++23. vcpkg installs the other libraries from `vcpkg.json`.

### Build

First build RPS Framework from its own checkout. Its `custom-fast` preset stages the package this plugin links for its settings file:

```powershell
cmake --preset custom-fast
cmake --build --preset custom-fast
```

Then create `CMakeUserPresets.json`, which Git ignores, in this repository's root:

```json
{
  "version": 3,
  "configurePresets": [{
    "name": "custom-fast",
    "inherits": "fast",
    "cacheVariables": {
      "POST_BUILD_COPY_PLUGIN": true,
      "COPY_PLUGIN_BASE_PATH": "D:/path/to/mods/VR_Vanilla_Fixes",
      "COMMON_LIB_F4VR_PATH": "D:/path/to/CommonLibF4VR",
      "RPSFramework_DIR": "D:/path/to/RPS_Framework/build-fast/stage/lib/cmake/RPSFramework"
    }
  }]
}
```

`COPY_PLUGIN_BASE_PATH` is the mod folder the build deploys into (a mod manager's mod folder or the game's `Data` folder). From this repository's root:

```powershell
cmake --preset custom-fast
cmake --build build-fast --config Release --target VRVanillaFixes
```

The build copies `VRVanillaFixes.dll` and `.pdb` to `F4SE/Plugins` in that folder.

### Tests

Tests share `build-fast` but are built only on request:

```powershell
cmake --build build-fast --config Release --target build_tests
ctest --test-dir build-fast -C Release --output-on-failure
```

They cover the settings file and its INI migration, the material visibility rule, the texture alpha reader, the recoil repair, the leveled list search, the form removal scan and the WeaponScenes table.

### Source layout

| Path | Contents |
| --- | --- |
| [include/VRVanillaFixes](include/VRVanillaFixes/) | Public WeaponScenes header |
| [docs/api](docs/api/) | WeaponScenes interface page |
| `src/Plugin.cpp` | F4SE Query and Load, and the game update hook |
| `src/Runtime.cpp` | Equipped and world weapon tracking |
| `src/WeaponMaterialVisibility.cpp`, `src/WeaponTextureAlphaCache.cpp`, `src/TextureAlpha.cpp` | The invisible-material rule and the texture alpha it reads |
| `src/WorkbenchVisibility.cpp` | The workbench preview |
| `src/RecoilRecovery.cpp` | The recoil spring repair |
| `src/F4SEPapyrusFixes.cpp` | `ObjectReference.ApplyMaterialSwap` |
| `src/LeveledListSearch.cpp`, `src/FormArrayRemoval.cpp` | The two loading fixes |
| `src/Settings.cpp` | The settings file |
| [tests](tests/) | Tests |

## License

[GNU GPL v3 only (GPL-3.0-only)](LICENSE).
