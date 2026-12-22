#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
namespace map3d {
struct SavedMapHeader {
 int64_t id, parentId;
 int32_t centerX, centerZ, dimension;
 uint8_t scale;
 bool previewIncomplete;
 auto operator<=>(const SavedMapHeader&) const = default;
};
// Offsets established by 1.26.66.1 native NBT read/write and ID getter.
// A snapshot is read only during the saved-map draw's borrowed lifetime.
inline constexpr size_t savedMapHeaderBytes=0x2d;
std::optional<SavedMapHeader> decodeSavedMap(std::span<const std::byte> prefix) noexcept;
}
