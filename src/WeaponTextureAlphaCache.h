#pragma once

#include "TextureAlpha.h"
#include <string_view>

namespace vvf::weapon_texture_alpha
{
    // Started by the game-thread runtime and kept until the process ends. Display owners
    // may query; admission uses a nonblocking try-lock and returns Retry on contention.
    // The worker owns its resource streams and DDS buffers; only copied paths and atomic
    // results cross threads. No scene/material/texture pointers leave the frame.
    void start();
    [[nodiscard]] std::uint64_t revision();
    [[nodiscard]] texture_alpha::Result query(std::string_view sourcePath);
}
