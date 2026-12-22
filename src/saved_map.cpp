#include "saved_map.hpp"
#include <bit>
#include <type_traits>
namespace map3d {
namespace {
template<class T> T read(std::span<const std::byte> s, size_t offset) noexcept {
 using U=std::make_unsigned_t<T>;U v=0;
 for(size_t i=0;i<sizeof(T);++i) v|=U(std::to_integer<uint8_t>(s[offset+i]))<<(i*8);
 return std::bit_cast<T>(v);
}
}
std::optional<SavedMapHeader> decodeSavedMap(std::span<const std::byte> s) noexcept {
 if(s.size()<savedMapHeaderBytes)return std::nullopt;
 uint8_t scale=read<uint8_t>(s,0x2c),preview=read<uint8_t>(s,0x19);
 if(scale>4||preview>1)return std::nullopt;
 return SavedMapHeader{read<int64_t>(s,0x08),read<int64_t>(s,0x10),read<int32_t>(s,0x1c),read<int32_t>(s,0x24),read<int32_t>(s,0x28),scale,preview!=0};
}
}
