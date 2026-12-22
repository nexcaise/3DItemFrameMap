#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace map3d::live {
inline constexpr int extent=128;
inline constexpr size_t columnCount=extent*extent;
inline constexpr size_t maxFaces=64000;
inline constexpr size_t batchFaces=6000;
struct Coord {int32_t x,z;};
// Origin matches the native preview worker: signed division, then subtract 64.
Coord origin(int32_t centerX,int32_t centerZ,uint8_t scale);
int floorDiv16(int32_t n) noexcept;
struct Run {
 int16_t low, high; // actual solid block interval [low,high)
 uint32_t rgba;    // native Block::getMapColor, never used to determine elevation
 uint8_t light;    // 0..15, sampled native sky/block brightness
 bool liquid;      // native material liquid predicate
 auto operator<=>(const Run&) const = default;
};
struct Column {
 int16_t minY,maxY; // actual scanned interval; air is represented by gaps
 std::vector<Run> solid; // sorted, non-overlapping
 auto operator<=>(const Column&) const = default;
};
using Columns=std::array<std::shared_ptr<const Column>,columnCount>;
using Pixels=std::array<uint32_t,columnCount>;
struct Snapshot {
 Columns cols{};
 Pixels pixels{};
 int32_t baseY=0;
 uint8_t scale=0;
 float heightScale=0.55f;
 uint64_t revision=0;
};
struct V {float x,y,z,u,v;};
struct Quad {
 std::array<V,4> v;
 std::array<float,3> normal;
 std::array<float,4> color;
 std::array<float,4> ao;
 bool liquid=false;
 bool fallback=false;
};
struct Mesh {
 uint64_t revision=0;
 uint32_t captured=0,voxelFaces=0,fallbackFaces=0,liquidFaces=0;
 uint32_t lod=1;
 std::vector<Quad> quads;
};
// Full-cube sampled voxel surface, not height columns fabricated from map pixels.
// A single texel from the borrowed map texture is used as a color carrier.
// Texture UVs are not a terrain atlas; no claim of native block-model parity.
std::shared_ptr<const Mesh> build(const Snapshot& s,size_t faceBudget=maxFaces);
bool solidAt(const Column& c,int y) noexcept;
int highest(const Column& c) noexcept;
}
