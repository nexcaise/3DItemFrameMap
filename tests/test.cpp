#include "voxel.hpp"
#include "render_plan.hpp"
#include <cassert>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
#include <fstream>
#include <unistd.h>
using namespace map3d;
static Palette palette(){
 Palette p; p.models.push_back({}); std::array<FaceTexture,6> f{};
 for(unsigned i=0;i<6;++i) f[i]={{1,2,Layer::opaque},{{{.1f,.2f},{.2f,.2f},{.2f,.3f},{.1f,.3f}}},i==3};
 p.models.push_back(cube(1,0,f,63));
 for(auto& a:f)a.material={1,3,Layer::translucent};
 p.models.push_back(cube(2,0,f,0,10));
 // A genuine half-height model fixture, with no false full side occlusion.
 auto slab=cube(3,0,f,4);slab.mergeFaces=0;slab.transparentGroup=0;
 for(auto& q:slab.quads){for(auto& v:q.p)v.y*=.5f;if(q.boundary==Face::up)q.boundary=Face::none;q.material.layer=Layer::opaque;q.material.material=4;}
 p.models.push_back(std::move(slab));return p;
}
static MapKey key(){return {"fixture-world",0,123,0,0,0,-2,6};}
static Chunk chunk(ChunkPos p,uint64_t r=1,int lo=-2,int hi=6){return {p,r,lo,hi,std::vector<Cell>(size_t(hi-lo)*256)};}
static Cell& at(Chunk& c,int x,int y,int z){return c.cells[(size_t(y-c.minY)*16+size_t(z))*16+size_t(x)];}
static Vec3 sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
static void check(const Mesh& mesh){size_t total=0;for(auto& [mat,b]:mesh.batches){(void)mat;assert(b.vertices.size()%4==0&&b.indices.size()%6==0);total+=b.indices.size()/6;for(size_t i=0;i<b.indices.size();i+=3){auto a=b.vertices.at(b.indices[i]);auto u=sub(b.vertices.at(b.indices[i+1]).p,a.p),v=sub(b.vertices.at(b.indices[i+2]).p,a.p);auto n=a.normal;assert((u.y*v.z-u.z*v.y)*n.x+(u.z*v.x-u.x*v.z)*n.y+(u.x*v.y-u.y*v.x)*n.z>0);assert(std::abs(n.x*n.x+n.y*n.y+n.z*n.z-1)<1e-5);assert(a.uv.u>=0&&a.uv.u<=1&&a.uv.v>=0&&a.uv.v<=1);}}assert(total==mesh.faces);}
int main(){
 auto k=key();assert(floorDiv16(-1)==-1&&floorDiv16(-16)==-1&&floorDiv16(-17)==-2&&floorDiv16(16)==1);auto b=bounds(k);assert(b.x0==-64&&b.x1==64);k.scale=4;k.centerX=-101;k.centerZ=-17;b=bounds(k);assert(b.x0==-1120&&b.z0==-1040&&b.x1==928);
 Cache c(key(),palette(),16<<20,32<<20);assert(c.mesh({0,0},{}).status==Status::missing);
 auto a=chunk({0,0});at(a,4,0,4)={1,0xff55aa33,9,2};c.put(a);auto m=c.mesh({0,0},{});assert(m.status==Status::ready&&m.mesh->faces==6&&!m.cacheHit);check(*m.mesh);auto hit=c.mesh({0,0},{});assert(hit.cacheHit&&hit.mesh==m.mesh);bool tint=false;for(auto& [mat,ba]:m.mesh->batches){(void)mat;for(auto v:ba.vertices){assert(v.sky==9&&v.block==2);tint|=v.tint==0xff55aa33;}}assert(tint);
 a.revision++;at(a,5,0,4).model=1;c.put(a);m=c.mesh({0,0},{});assert(m.mesh->faces==10&&!m.cacheHit);check(*m.mesh);
 a.revision++;at(a,4,0,4).model=2;at(a,5,0,4).model=2;c.put(a);m=c.mesh({0,0},{});assert(m.mesh->faces==10&&m.mesh->batches.begin()->first.layer==Layer::translucent);check(*m.mesh);
 a.revision++;at(a,4,0,4).model=3;at(a,5,0,4).model=0;c.put(a);m=c.mesh({0,0},{2,128,true,true,1000});assert(m.mesh->faces==6);check(*m.mesh);
 a.revision++;at(a,4,0,4).model=0;at(a,15,0,4).model=1;c.put(a);assert(c.mesh({0,0},{}).status==Status::missing);
 auto n=chunk({1,0});at(n,0,0,4).model=1;c.put(n);m=c.mesh({0,0},{});assert(m.mesh->faces==5);auto right=c.mesh({1,0},{});assert(right.mesh->faces==5);check(*m.mesh);check(*right.mesh);
 n.revision++;at(n,0,0,4).model=0;c.put(n);assert(c.mesh({0,0},{}).mesh->faces==6);assert(!c.mesh({1,0},{}).cacheHit);c.erase({1,0});assert(c.mesh({0,0},{}).status==Status::missing);
 c.put(n);Options budget;budget.faceBudget=1;assert(c.mesh({0,0},budget).status==Status::budget);
 auto edge=chunk({-4,-4});at(edge,0,0,0).model=1;c.put(edge);auto e=c.mesh({-4,-4},{});assert(e.mesh->faces==6);check(*e.mesh);
 // A full cube meets an opaque half-slab. The covered half of its side
 // must disappear, with the remaining UVs remapped rather than stretched.
 Cache partial(key(),palette(),16<<20,32<<20);auto clip=chunk({0,0});
 at(clip,4,0,4).model=1;at(clip,5,0,4).model=3;partial.put(clip);
 auto clipped=partial.mesh({0,0},{});assert(clipped.status==Status::ready);check(*clipped.mesh);
 bool clippedFace=false;
 for(auto& [mat,batch]:clipped.mesh->batches)if(mat.material==2)for(size_t i=0;i<batch.vertices.size();i+=4){auto v=batch.vertices[i];if(v.normal.x==1&&v.p.x==69){clippedFace=true;for(size_t j=i;j<i+4;++j){auto q=batch.vertices[j];assert(q.p.z<=-2.5f&&q.p.z>=-3.f);assert(q.uv.v>=.25f-1e-6f&&q.uv.v<=.3f+1e-6f);}}}
 assert(clippedFace);
 Options noClip;noClip.clipPartialFaces=false;auto unclipped=partial.mesh({0,0},noClip);bool fullSide=false;
 for(auto& [mat,batch]:unclipped.mesh->batches){if(mat.material==2)for(auto v:batch.vertices)if(v.normal.x==1&&v.p.x==69&&v.p.z==-2)fullSide=true;}assert(fullSide);
 Cache aoCache(key(),palette(),16<<20,32<<20);auto aoChunk=chunk({0,0});at(aoChunk,4,0,4).model=1;at(aoChunk,5,1,4).model=1;aoCache.put(aoChunk);
 auto shaded=aoCache.mesh({0,0},{});assert(shaded.status==Status::ready);check(*shaded.mesh);bool dark=false,bright=false;
 for(auto& [mat,batch]:shaded.mesh->batches){(void)mat;for(auto v:batch.vertices)if(v.normal.z==-1&&v.p.z==-3&&v.p.x>=68&&v.p.x<=69&&v.p.y>=68&&v.p.y<=69){dark|=v.shade<255;bright|=v.shade==255;}}assert(dark&&bright);
 Options noAO;noAO.ambientOcclusion=false;auto plain=aoCache.mesh({0,0},noAO);assert(plain.status==Status::ready);for(auto& [mat,batch]:plain.mesh->batches){(void)mat;for(auto v:batch.vertices)if(v.normal.z==-1)assert(v.shade==255);}
 // Frustum, distance and depth-sorted transparent draw plans consume
 // owned immutable geometry and refuse an incomplete or over-budget map.
 Cache transparent(key(),palette(),16<<20,32<<20);auto water=chunk({0,0});at(water,4,0,4).model=2;at(water,4,0,8).model=2;transparent.put(water);auto waterMesh=transparent.mesh({0,0},{});assert(waterMesh.status==Status::ready);
 std::array<Result,1> results{waterMesh};View view{{68,0,0},{0,1,0},{},200};auto plan=makeDrawPlan(results,view,100);assert(plan.status==Status::ready&&plan.faces==12&&plan.opaque.empty());
 float prev=10000;size_t drawFaces=0;for(auto slice:plan.translucent){auto& ba=plan.meshes[slice.mesh]->batches.at(slice.material);for(size_t i=slice.firstIndex;i<slice.firstIndex+slice.indexCount;i+=6){float depth=0;for(size_t j=0;j<4;++j)depth+=ba.vertices[i/6*4+j].p.y*.25f;assert(depth<=prev);prev=depth;++drawFaces;}}assert(drawFaces==12);
 auto nearOnly=view;nearOnly.maxDistance=5;assert(makeDrawPlan(results,nearOnly,100).faces==0);std::array<Plane,1> frustum{{{{1,0,0},-100}}};auto culled=view;culled.planes=frustum;assert(makeDrawPlan(results,culled,100).faces==0);assert(makeDrawPlan(results,view,5).status==Status::budget);results[0]={Status::missing,{},false};assert(makeDrawPlan(results,view,100).status==Status::missing);
 // Concurrent immutable builds and cache reads; no engine objects are involved.
 std::thread t1([&]{for(int i=0;i<50;++i)assert(c.mesh({-4,-4},{}).status==Status::ready);});
 std::thread t2([&]{for(int i=0;i<50;++i)assert(c.mesh({0,0},{}).status==Status::ready);});t1.join();t2.join();
 char dir[]="/tmp/map3d-test-XXXXXX";assert(mkdtemp(dir));std::string path=std::string(dir)+"/chunk.bin";
 c.saveChunk({-4,-4},path);Cache restored(key(),palette(),16<<20,32<<20);restored.loadChunk({-4,-4},path);assert(restored.mesh({-4,-4},{}).mesh->faces==6);
 auto otherKey=key();otherKey.world="other-world";Cache other(otherKey,palette(),16<<20,32<<20);bool wrong=false;try{other.loadChunk({-4,-4},path);}catch(const std::runtime_error&){wrong=true;}assert(wrong);
 {std::fstream f(path,std::ios::binary|std::ios::in|std::ios::out);f.seekp(90);f.put(char(42));}Cache corrupt(key(),palette(),16<<20,32<<20);wrong=false;try{corrupt.loadChunk({-4,-4},path);}catch(const std::runtime_error&){wrong=true;}assert(wrong);unlink(path.c_str());rmdir(dir);
 bool rejected=false;try{c.put(a);}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
 std::cout<<"PASS: real-input geometry, winding, atlas UV, light/tint, full cube and slab, same-group water, partial-face clipping and UV remapping, per-vertex AO, visibility and transparent sorting, chunk seam, unknown halo fallback, negative coordinates, map edge, revision invalidation, budgets, concurrency, persistent snapshot, world isolation, corrupt file rejection\n";
 // Synthetic benchmark fixture only. Scale 0, 128x128, 64 vertical cells, flat solid + two raised layers.
 k=key();k.minY=-32;k.maxY=32;Cache bench(k,palette(),64<<20,128<<20);
 for(int z=-4;z<4;++z)for(int x=-4;x<4;++x){auto q=chunk({x,z},1,-32,32);for(int j=0;j<16;++j)for(int i=0;i<16;++i){int top=((x*16+i+64)/8+(z*16+j+64)/8)%3;for(int y=-32;y<=top;++y)at(q,i,y,j).model=1;}bench.put(std::move(q));}
 auto begin=std::chrono::steady_clock::now();uint64_t faces=0,verts=0,tri=0,batches=0;
 for(int z=-4;z<4;++z)for(int x=-4;x<4;++x){auto r=bench.mesh({x,z},{});assert(r.status==Status::ready);faces+=r.mesh->faces;for(auto& [mat,ba]:r.mesh->batches){(void)mat;verts+=ba.vertices.size();tri+=ba.indices.size()/3;++batches;}}
 auto built=std::chrono::steady_clock::now();for(int repeat=0;repeat<100;++repeat)for(int z=-4;z<4;++z)for(int x=-4;x<4;++x)assert(bench.mesh({x,z},{}).cacheHit);
 auto done=std::chrono::steady_clock::now();std::cout<<"Fixture: faces="<<faces<<" vertices="<<verts<<" triangles="<<tri<<" batches="<<batches<<" snapshot_bytes="<<bench.snapshotBytes()<<" mesh_bytes="<<bench.meshBytes()<<" first_build_ms="<<std::chrono::duration<double,std::milli>(built-begin).count()<<" 6400_cached_queries_ms="<<std::chrono::duration<double,std::milli>(done-built).count()<<"\n";
}
