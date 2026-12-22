#include "live_mesh.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace map3d::live {
Coord origin(int32_t x,int32_t z,uint8_t scale){
 if(scale>4)throw std::invalid_argument("map scale");
 const int64_t step=int64_t(1)<<scale;
 auto axis=[&](int32_t a){int64_t lo=(int64_t(a)/step-64)*step,hi=lo+128*step;
  if(lo<std::numeric_limits<int32_t>::min()||hi>std::numeric_limits<int32_t>::max())throw std::overflow_error("map bounds");
  return int32_t(lo);};
 return {axis(x),axis(z)};
}
int floorDiv16(int32_t n) noexcept {int q=n/16;return q-(n%16<0);}
int highest(const Column& c) noexcept {return c.solid.empty()?c.minY:c.solid.back().high;}
bool solidAt(const Column& c,int y) noexcept {
 auto it=std::upper_bound(c.solid.begin(),c.solid.end(),y,[](int v,const Run& r){return v<r.low;});
 return it!=c.solid.begin()&&y<std::prev(it)->high;
}
namespace {
struct Paint {float u,v;std::array<float,4> color;};
struct Texel {uint32_t rgba;float u,v;};
float channel(uint32_t c,unsigned k){return float((c>>(8*k))&255u)/255.f;}
class Palette {
 std::vector<Texel> texels_;
 std::unordered_map<uint32_t,Paint> cache_;
public:
 explicit Palette(const Pixels& p){
  // Keep one representative of each actual map color; coordinates target texel centers.
  std::map<uint32_t,size_t> seen;
  for(size_t i=0;i<p.size();++i){if((p[i]>>24)<200)continue;if(seen.emplace(p[i],i).second){
   texels_.push_back({p[i],(float(i%extent)+.5f)/extent,(float(i/extent)+.5f)/extent});}}
 }
 Paint get(uint32_t rgba){
  if(auto it=cache_.find(rgba);it!=cache_.end())return it->second;
  // Find a real opaque texel that can be modulated to the native block color.
  // This is a color carrier, not an invented texture/heightmap.
  Paint best{.5f/extent,.5f/extent,{1,1,1,1}};
  float err=std::numeric_limits<float>::infinity();
  for(const auto& t:texels_){float cost=0;std::array<float,4> col{1,1,1,1};
   for(unsigned k=0;k<3;++k){float a=channel(rgba,k),b=channel(t.rgba,k);
    col[k]=b>0?std::clamp(a/b,0.f,1.f):0.f;
    float d=a-b*col[k];cost+=d*d*8.f+(a-b)*(a-b)*.001f;}
   if(cost<err){err=cost;best={t.u,t.v,col};if(cost==0)break;}
  }
  cache_.emplace(rgba,best);return best;
 }
};
const Column* col(const Snapshot& s,int x,int z){
 if(x<0||z<0||x>=extent||z>=extent)return nullptr;
 return s.cols[size_t(z)*extent+size_t(x)].get();
}
// At LOD >1, choose actual representative captured columns only. No invented heights.
const Column* representative(const Snapshot& s,int x,int z,int lod){
 if(x<0||z<0||x>=extent||z>=extent)return nullptr;
 for(int j=0;j<lod;++j)for(int i=0;i<lod;++i)if(!col(s,x+i,z+j))return nullptr;
 return col(s,x+lod/2,z+lod/2);
}
float zAt(const Snapshot& s,int y){return -.01f-float(y-s.baseY)*s.heightScale/float(1u<<s.scale);}
Quad plane(int x,int z,int w,int h){
 float l=float(x),r=l+w,b=float(z),d=b+h;
 return {{{{l,d,-.01f,l/extent,d/extent},{r,d,-.01f,r/extent,d/extent},{r,b,-.01f,r/extent,b/extent},{l,b,-.01f,l/extent,b/extent}}},{0,0,-1},{1,1,1,1},{1,1,1,1},false,true};
}
// Build a surface from the union of actual occupied block intervals. For each side,
// subtract every solid neighbor interval, so no coincident internal geometry survives.
template<class Fn> void difference(int low,int high,const Column* n,Fn&& f){
 int y=low;
 if(n){for(const auto& r:n->solid){if(r.high<=y)continue;if(r.low>=high)break;
   if(r.low>y)f(y,std::min(high,int(r.low)));
   y=std::max(y,int(r.high));if(y>=high)return;
 }}
 if(y<high)f(y,high);
}
std::shared_ptr<Mesh> buildLod(const Snapshot& s,int lod,size_t budget){
 auto m=std::make_shared<Mesh>();m->revision=s.revision;m->lod=uint32_t(lod);
 for(const auto& c:s.cols)if(c)++m->captured;
 Palette pal(s.pixels);m->quads.reserve(std::min<size_t>(budget,32768));
 const int n=extent/lod;
 std::vector<const Column*> cells(size_t(n)*n);
 for(int z=0;z<n;++z)for(int x=0;x<n;++x)cells[size_t(z)*n+x]=representative(s,x*lod,z*lod,lod);
 auto at=[&](int x,int z)->const Column*{return x>=0&&x<n&&z>=0&&z<n?cells[size_t(z)*n+x]:nullptr;};
 auto occ=[&](int x,int z,int y){auto c=at(x,z);return c&&solidAt(*c,y);};
 auto add=[&](Quad q){if(m->quads.size()>=budget)return false;
  if(q.fallback)++m->fallbackFaces;else {++m->voxelFaces;if(q.liquid)++m->liquidFaces;}m->quads.push_back(std::move(q));return true;};
 // Fallback is a disjoint rectangle cover of unknown cells. No flat face is emitted
 // underneath a captured cell, so the replacement doesn't fight its own terrain.
 std::vector<bool> used(size_t(n)*n);
 for(int z=0;z<n;++z)for(int x=0;x<n;++x){
  size_t idx=size_t(z)*n+x;if(cells[idx]||used[idx])continue;
  int w=1;while(x+w<n&&!cells[idx+w]&&!used[idx+w])++w;
  int h=1;for(;z+h<n;++h){bool ok=true;for(int i=0;i<w;++i)if(at(x+i,z+h)||used[size_t(z+h)*n+x+i]){ok=false;break;}if(!ok)break;}
  for(int j=0;j<h;++j)for(int i=0;i<w;++i)used[size_t(z+j)*n+x+i]=true;
  if(!add(plane(x*lod,z*lod,w*lod,h*lod)))return {};
 }
 bool exhausted=false;
 for(int z=0;z<n&&!exhausted;++z)for(int x=0;x<n&&!exhausted;++x){
  auto c=at(x,z);if(!c)continue;
  const float l=float(x*lod),r=l+lod,b=float(z*lod),d=b+lod;
  for(const auto& run:c->solid){
   int lo=std::max(s.baseY,int(run.low)),hi=run.high;if(lo>=hi)continue;
   auto p=pal.get(run.rgba);
   float lighting=.58f+.42f*float(std::min<unsigned>(run.light,15))/15.f;
   auto v=[&](float a,float b0,int y){return V{a,b0,zAt(s,y),p.u,p.v};};
   auto face=[&](std::array<V,4> vv,std::array<float,3> norm,float directional,std::array<float,4> ao={1,1,1,1}){
    auto color=p.color;for(unsigned k=0;k<3;++k)color[k]*=lighting*directional;
    // Native map material does not establish a verified translucent terrain pass.
    // Keep liquid opaque and boundary-merged rather than introduce incorrect depth writes.
    color[3]=1.f;
    if(!add({vv,norm,color,ao,run.liquid,false}))exhausted=true;
   };
   if(!solidAt(*c,hi)){
    auto a=[&](int dx,int dz){bool s1=occ(x+dx,z,hi),s2=occ(x,z+dz,hi),diag=occ(x+dx,z+dz,hi);return s1&&s2?.66f:1.f-.10f*float(int(s1)+int(s2)+int(diag));};
    face({v(l,d,hi),v(r,d,hi),v(r,b,hi),v(l,b,hi)},{0,0,-1},1.f,{a(-1,1),a(1,1),a(1,-1),a(-1,-1)});
   }
   if(lo>s.baseY&&!solidAt(*c,lo-1))face({v(l,b,lo),v(r,b,lo),v(r,d,lo),v(l,d,lo)},{0,0,1},.55f);
   difference(lo,hi,at(x-1,z),[&](int a,int h){face({v(l,d,a),v(l,d,h),v(l,b,h),v(l,b,a)},{-1,0,0},.78f);});
   difference(lo,hi,at(x+1,z),[&](int a,int h){face({v(r,d,a),v(r,b,a),v(r,b,h),v(r,d,h)},{1,0,0},.78f);});
   difference(lo,hi,at(x,z-1),[&](int a,int h){face({v(l,b,a),v(l,b,h),v(r,b,h),v(r,b,a)},{0,-1,0},.86f);});
   difference(lo,hi,at(x,z+1),[&](int a,int h){face({v(l,d,a),v(r,d,a),v(r,d,h),v(l,d,h)},{0,1,0},.70f);});
   if(exhausted)break;
  }
 }
 if(exhausted)return {};
 // Same native map material; keep liquids together to make later atlas-layer binding easy.
 std::stable_partition(m->quads.begin(),m->quads.end(),[](const Quad& q){return !q.liquid;});
 return m;
}
}
std::shared_ptr<const Mesh> build(const Snapshot& s,size_t budget){
 if(s.scale>4||!std::isfinite(s.heightScale)||s.heightScale<=0||s.heightScale>4||budget<1)return {};
 for(int lod:{1,2,4,8}){auto m=buildLod(s,lod,budget);if(m&&m->voxelFaces)return m;}
 return {};
}
}
