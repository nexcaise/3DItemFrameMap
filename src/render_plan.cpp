#include "render_plan.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace map3d {
namespace {
float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
bool finite(Vec3 a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z);}
bool visible(Aabb b,View v){
 if(!b.valid)return false;
 for(auto p:v.planes){Vec3 high{p.n.x>=0?b.high.x:b.low.x,p.n.y>=0?b.high.y:b.low.y,p.n.z>=0?b.high.z:b.low.z};if(dot(p.n,high)+p.d<0)return false;}
 auto p=v.camera;Vec3 near{std::clamp(p.x,b.low.x,b.high.x),std::clamp(p.y,b.low.y,b.high.y),std::clamp(p.z,b.low.z,b.high.z)};auto delta=sub(p,near);return dot(delta,delta)<=v.maxDistance*v.maxDistance;
}
}
DrawPlan makeDrawPlan(std::span<const Result> input,View view,size_t maxFaces){
 if(!finite(view.camera)||!finite(view.forward)||dot(view.forward,view.forward)<1e-6f||!std::isfinite(view.maxDistance)||view.maxDistance<=0||!maxFaces)throw std::invalid_argument("invalid render view");
 for(auto p:view.planes)if(!finite(p.n)||dot(p.n,p.n)<1e-6f||!std::isfinite(p.d))throw std::invalid_argument("invalid frustum plane");
 for(auto& r:input)if(r.status!=Status::ready||!r.mesh)return {r.status==Status::budget?Status::budget:Status::missing,{},{},{},{},0};
 DrawPlan out;out.status=Status::ready;
 struct Sortable { DrawSlice slice;float depth; };std::vector<Sortable> sorted;
 for(auto& r:input){auto& mesh=*r.mesh;if(!visible(mesh.box,view))continue;
  if(mesh.faces>maxFaces-out.faces)return {Status::budget,{},{},{},{},0};
  out.faces+=mesh.faces;size_t mi=out.meshes.size();out.meshes.push_back(r.mesh);
  for(auto& [m,b]:mesh.batches){
   if(b.indices.size()>UINT32_MAX||b.indices.size()%6!=0||b.vertices.size()!=b.indices.size()/6*4)throw std::invalid_argument("invalid mesh batch");
   if(m.layer==Layer::opaque)out.opaque.push_back({mi,m,0,uint32_t(b.indices.size())});
   else if(m.layer==Layer::cutout)out.cutout.push_back({mi,m,0,uint32_t(b.indices.size())});
   else for(size_t i=0;i<b.vertices.size();i+=4){Vec3 c{};for(size_t j=0;j<4;++j){auto p=b.vertices[i+j].p;c.x+=p.x*.25f;c.y+=p.y*.25f;c.z+=p.z*.25f;}sorted.push_back({{mi,m,uint32_t(i/4*6),6},dot(sub(c,view.camera),view.forward)});}
  }
 }
 auto byMaterial=[](const DrawSlice& a,const DrawSlice& b){return a.material<b.material;};
 std::stable_sort(out.opaque.begin(),out.opaque.end(),byMaterial);std::stable_sort(out.cutout.begin(),out.cutout.end(),byMaterial);
 std::stable_sort(sorted.begin(),sorted.end(),[](const Sortable& a,const Sortable& b){return a.depth>b.depth;});
 for(auto& s:sorted){auto d=s.slice;if(!out.translucent.empty()){auto& last=out.translucent.back();if(last.mesh==d.mesh&&last.material==d.material&&last.firstIndex+last.indexCount==d.firstIndex){last.indexCount+=d.indexCount;continue;}}out.translucent.push_back(d);}
 return out;
}
}
