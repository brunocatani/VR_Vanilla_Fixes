#pragma once
namespace vvf::workbench {
    // Called once after the shared F4SE trampoline is allocated. Hooks only the
    // native WorkbenchMenuBase preview update and matching manager teardown.
    bool install();
}
