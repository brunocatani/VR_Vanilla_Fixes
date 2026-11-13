#pragma once

// VR-correct replacements for F4SEVR 0.6.21 Papyrus functions that read Fallout 4 (flat) layouts.
//
// F4SEVR registers its own natives first and then runs every plugin's Papyrus registration
// (f4se/Hooks_Papyrus.cpp, RegisterPapyrusFunctions_Hook), so binding the same script and
// function name here replaces F4SEVR's version for every script that calls it.
namespace vvf::f4se_papyrus
{
    // Checks the engine code the replacements call. Call once from F4SEPlugin_Load.
    bool verifyEngineCode();

    // F4SE Papyrus registration callback.
    bool bind(RE::BSScript::IVirtualMachine* a_vm);
}
