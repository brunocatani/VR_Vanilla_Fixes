#pragma once

#include "TextureAlpha.h"
#include <string_view>

namespace vvf::weapon_texture_alpha
{
    // One game-thread owner, started/stopped with this plugin's runtime. The worker
    // owns its resource streams and DDS buffers; only copied paths and atomic
    // results cross threads. No scene/material/texture pointers leave the frame.
    void start();
    void stop();
    [[nodiscard]] std::uint64_t revision();
    [[nodiscard]] texture_alpha::Result query(std::string_view sourcePath);
}
