# Changelog

## Unreleased

### Fixed

- Random crashes in the renderer (often on the wand HUD or an NPC's face) after
  a script called `ObjectReference.ApplyMaterialSwap`: the swap ran on a script
  thread and freed render passes the renderer was still drawing. It now runs on
  the main thread and returns its result to the script a frame later, as
  F4SE's own version does.

## 1.0.0

First release.

### Added

- Weapon parts whose material makes them invisible are hidden, as flat
  Fallout 4 hides them, on equipped weapons, on weapons in the world and in the
  workbench preview. `WeaponMaterialVisibility` in `[Fixes]` turns it off.
- A weapon whose aim model has a recoil spring of 0 gets a spring of 150 while
  it is equipped, so its aim recovers after a shot. `RecoilRecovery` in
  `[Fixes]` turns it off.
- `ObjectReference.ApplyMaterialSwap` works in VR: F4SEVR's version, which reads
  the flat game's layouts, is replaced.
- Loading is faster with a large load order: the game's search through nested
  leveled lists visits each list once and reuses its answers.
- Loading a save is faster with a large load order: removing the forms a
  stopping quest created scans four entries per step. Needs a CPU with AVX2.
- For mod authors: the WeaponScenes 1.0 interface hides the invisible parts of
  a weapon copy another mod displays, and the F4SE message `0x56564601` tells
  other mods when a weapon's hidden parts changed.
- Settings are in `VR_Vanilla_Fixes.toml` in
  `Documents\My Games\Fallout4VR\Mods_Config\VR_Vanilla_Fixes\`. The first start
  carries the options changed in an earlier `VR_Vanilla_Fixes.ini` over and
  deletes the INI.

### Requirements

- Fallout 4 VR 1.2.72.0 and F4SEVR 0.6.21. No other mod.
