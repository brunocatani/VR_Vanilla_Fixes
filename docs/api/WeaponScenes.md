# WeaponScenes (major 1)

Header: `include/VRVanillaFixes/WeaponScenes.h`. Lets another mod hide the invisible-material parts of a weapon copy it displays, and report a weapon reference whose model it changed.

Interface `WeaponScenes`, major 1, minor 0. The header includes only the C++ standard library.

## Discovery

`VRVanillaFixes.dll` exports `VVF_GetWeaponScenes` (`kQueryExport`), a `vvf::api::GetWeaponScenes`:

```cpp
const WeaponScenesV1* VVF_GetWeaponScenes(std::uint32_t major, std::uint32_t minimumMinor, std::uint32_t requiredSize);
```

It returns the table for major 1 with `minor >= minimumMinor` and `size >= requiredSize`, and null for anything else. The table lives until the DLL unloads. A later minor only adds entries after the existing ones.

```cpp
#include <VRVanillaFixes/WeaponScenes.h>

const vvf::api::WeaponScenesV1* scenes{};
if (auto* module = GetModuleHandleW(L"VRVanillaFixes.dll")) {
    if (auto query = reinterpret_cast<vvf::api::GetWeaponScenes>(GetProcAddress(module, vvf::api::kQueryExport)))
        scenes = query(vvf::api::kMajor, vvf::api::kMinor, sizeof(vvf::api::WeaponScenesV1));
}
```

## Calls

### `prepareDisplay(root)`

Hides the parts of a display copy of a weapon whose material makes them invisible.

- `root` is the `NiAVObject` root of a copy your mod owns, built from the weapon's final material composition. Never pass the live equipped or world model: the plugin handles those itself.
- Your mod keeps the root alive and makes sure nothing else updates, renders or destroys that scene graph during the call. The call may run on the thread that owns the copy.
- The plugin keeps no pointer. Parts it hides stay hidden until the copy is destroyed. Parts already hidden and parts with visible materials are left as they are.

It returns a `SceneResult`: `status`, the number of parts `inspected` and the number `culled`.

| `SceneStatus` | Meaning | What to do |
| --- | --- | --- |
| `Ready` | Every part was judged. | Nothing. |
| `TexturesPending` | A texture's alpha is still being read. | Call again later. |
| `MaterialUnavailable` | The scene is not fully built yet. | Call again later. |
| `Disabled` | `WeaponMaterialVisibility` is off. Nothing was changed. | Nothing. |
| `Rejected` | The root was not usable. | Do not retry with the same root. |

### `referenceChanged(reference)`

Tells the plugin that a real weapon reference was enabled, moved or rebuilt, including a reference reused without an inventory drop. `reference` is its form ID.

Callable from any thread: only the form ID is copied, and a game-thread job resolves the reference and its 3D afterwards.

## Notification

Separately from this table, the plugin sends the F4SE message `0x56564601` (no payload, game thread) whenever the hidden parts of an equipped or world weapon change. A mod that builds collision from a weapon's visible parts refreshes it on this message.
