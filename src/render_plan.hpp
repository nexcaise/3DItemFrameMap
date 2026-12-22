#pragma once
#include "voxel.hpp"
#include <span>
namespace map3d {
// All camera inputs must be converted to map-local coordinates by the caller.
// This plan owns its immutable meshes until a verified renderer consumes it.
struct Plane { Vec3 n; float d; }; // inside: dot(n,p)+d >= 0
struct View { Vec3 camera,forward; std::span<const Plane> planes; float maxDistance; };
struct DrawSlice { size_t mesh; Material material; uint32_t firstIndex,indexCount; };
struct DrawPlan { Status status=Status::missing; std::vector<std::shared_ptr<const Mesh>> meshes; std::vector<DrawSlice> opaque,cutout,translucent; size_t faces=0; };
// Refuses incomplete inputs and global geometry-budget violations. No missing
// terrain is synthesized and no subset is silently submitted as a full map.
DrawPlan makeDrawPlan(std::span<const Result> input,View view,size_t maxFaces);
}
