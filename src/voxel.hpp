#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// No engine pointer crosses this interface. Snapshot capture must be performed by
// a verified game-thread adapter; mesh() consumes only immutable owned data.
namespace map3d {
struct Vec3 { float x,y,z; };
struct UV { float u,v; };
enum class Face : uint8_t { west,east,down,up,north,south,none };
enum class Layer : uint8_t { opaque,cutout,translucent };
struct Material {
 uint32_t atlas, material; Layer layer;
 auto operator<=>(const Material&) const = default;
};
struct Quad {
 std::array<Vec3,4> p; std::array<UV,4> uv;
 Vec3 normal; Material material; Face boundary=Face::none;
 bool biomeTint=false;
};
struct Model {
 uint32_t blockId=0, stateId=0;
 // Only a genuinely full opaque face should be marked occluding.
 uint8_t occludes=0; uint32_t transparentGroup=0;
 // Only complete equal-group boundary faces may be coalesced.
 uint8_t mergeFaces=0;
 std::vector<Quad> quads;
};
struct Palette { std::vector<Model> models; }; // index 0 = air
struct Cell {
 uint32_t model=0; uint32_t tint=0xffffffffu; uint8_t sky=15, block=0;
};
struct MapKey {
 std::string world; int32_t dimension=0; int64_t id=0;
 int32_t centerX=0, centerZ=0; uint8_t scale=0;
 int32_t minY=-64, maxY=320; // half open; actual captured interval
 auto operator<=>(const MapKey&) const = default;
};
struct Bounds { int32_t x0,z0,x1,z1; };
Bounds bounds(const MapKey&);
int32_t floorDiv16(int32_t) noexcept;
struct ChunkPos { int32_t x,z; auto operator<=>(const ChunkPos&) const=default; };
struct Chunk {
 ChunkPos pos; uint64_t revision=0; int32_t minY,maxY;
 // [y][z][x], all known including air, no implicit unknown data.
 std::vector<Cell> cells;
};
struct Options {
 float heightScale=1, modelExtent=128; bool directional=true;
 bool lighting=true; uint32_t faceBudget=250000;
 bool ambientOcclusion=true, clipPartialFaces=true;
 auto operator<=>(const Options&) const=default;
};
struct Vertex { Vec3 p,normal; UV uv; uint32_t tint; uint8_t sky,block,shade,pad; };
struct Batch { std::vector<Vertex> vertices; std::vector<uint32_t> indices; };
struct Aabb { Vec3 low{},high{}; bool valid=false; };
struct Mesh {
 Aabb box;
 std::map<Material,Batch> batches; uint32_t faces=0;
 size_t bytes() const noexcept;
};
enum class Status { ready,missing,budget };
struct Result { Status status; std::shared_ptr<const Mesh> mesh; bool cacheHit=false; };
// A helper for genuine full-cube block models. Supply actual atlas coordinates
// per face; no atlas or block state is inferred from map pixels.
struct FaceTexture { Material material; std::array<UV,4> uv; bool biomeTint=false; };
Model cube(uint32_t blockId,uint32_t stateId,const std::array<FaceTexture,6>&,
           uint8_t opaqueFaces,uint32_t transparentGroup=0);
class Cache {
public:
 Cache(MapKey key, Palette palette, size_t maxSnapshotBytes, size_t maxMeshBytes);
 void put(Chunk chunk); // invalidates the tile and its neighbors, revision must increase
 void saveChunk(ChunkPos, const std::string& path) const; // atomic replacement
 void loadChunk(ChunkPos, const std::string& path); // validates key, palette, checksum
 void erase(ChunkPos); // explicit invalidation only; don't erase on world chunk unload
 Result mesh(ChunkPos tile, Options options); // thread-safe; CPU only
 size_t snapshotBytes() const; size_t meshBytes() const;
private:
 struct Entry { Options options; std::shared_ptr<const Mesh> mesh; uint64_t last; };
 MapKey key_; Bounds bounds_; Palette palette_; size_t maxSnapshot_,maxMesh_;
 size_t snapshotBytes_=0,meshBytes_=0; uint64_t clock_=0;
 uint64_t paletteFingerprint_=0;
 std::map<ChunkPos,std::shared_ptr<const Chunk>> chunks_;
 std::map<ChunkPos,Entry> meshes_;
 mutable std::mutex mutex_;
 void invalidate(ChunkPos);
};
}
