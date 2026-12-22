#pragma once
#include "live_mesh.hpp"
#include "depth_settings.hpp"
#include <cstdint>
#include <memory>
namespace map3d::native_live {
using P=uintptr_t;
void start(P base);
void stop() noexcept;
void setDepth(depth::Settings settings) noexcept;
void setVisible(bool enabled) noexcept;
void forgetLevel(P level) noexcept;
// Capture is synchronous only for bounded native world reads. Mesh generation is
// asynchronous and uses owned data only. A null result means vanilla fallback.
std::shared_ptr<const live::Mesh> capture(P region,P saved,bool frame) noexcept;
}
