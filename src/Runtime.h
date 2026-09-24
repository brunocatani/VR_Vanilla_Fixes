#pragma once
#include "Settings.h"
namespace vvf {
    bool install(const Settings& settings);
    void beginSession();
    void endSession();
    void update() noexcept;
}
