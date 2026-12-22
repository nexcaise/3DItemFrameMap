#include "voxel.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <bit>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <unistd.h>
namespace map3d {
namespace {
constexpr std::array<std::array<int,3>,6> delta={{{-1,0,0},{1,0,0},{0,-1,0},{0,1,0},{0,0,-1},{0,0,1}}};
constexpr std::array<Vec3,6> normals={{{-1,0,0},{1,0,0},{0,-1,0},{0,1,0},{0,0,-1},{0,0,1}}};
constexpr std::array<std::array<Vec3,4>,6> corners={{
 {{{0,0,0},{0,0,1},{0,1,1},{0,1,0}}},
 {{{1,0,1},{1,0,0},{1,1,0},{1,1,1}}},
 {{{0,0,1},{0,0,0},{1,0,0},{1,0,1}}},
 {{{0,1,0},{0,1,1},{1,1,1},{1,1,0}}},
 {{{1,0,0},{0,0,0},{0,1,0},{1,1,0}}},
 {{{0,0,1},{1,0,1},{1,1,1},{0,1,1}}}
}};
bool finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
Vec3 sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 normalized(Vec3 n){float l=std::sqrt(dot(n,n));return {n.x/l,n.y/l,n.z/l};}
struct Rect {float s0,t0,s1,t1;};
constexpr Rect fullRect{0,0,1,1};
float axis(Vec3 v,unsigned a){return a==0?v.x:a==1?v.y:v.z;}
Vec3 add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 mul(Vec3 a,float b){return {a.x*b,a.y*b,a.z*b};}
struct RectAxes {unsigned a,b;float da,db;};
std::optional<RectAxes> rectangle(const Quad& q){
 if(q.boundary==Face::none)return {};
 auto u=sub(q.p[1],q.p[0]),v=sub(q.p[3],q.p[0]);
 auto e=sub(q.p[2],add(q.p[0],add(u,v)));
 if(std::abs(e.x)>1e-6f||std::abs(e.y)>1e-6f||std::abs(e.z)>1e-6f)return {};
 unsigned a=3,b=3;for(unsigned j=0;j<3;++j){
  if(std::abs(axis(u,j))>1e-6f){if(a!=3)return {};a=j;}
  if(std::abs(axis(v,j))>1e-6f){if(b!=3)return {};b=j;}
 }
 if(a==3||b==3||a==b||a==unsigned(q.boundary)/2||b==unsigned(q.boundary)/2)return {};
 return RectAxes{a,b,axis(u,a),axis(v,b)};
}
Rect projected(const Quad& source,const RectAxes& a,const Quad& occluder){
 Rect r{1,1,0,0};float x0=axis(source.p[0],a.a),y0=axis(source.p[0],a.b);
 for(auto p:occluder.p){float s=(axis(p,a.a)-x0)/a.da,t=(axis(p,a.b)-y0)/a.db;
  r.s0=std::min(r.s0,s);r.s1=std::max(r.s1,s);r.t0=std::min(r.t0,t);r.t1=std::max(r.t1,t);}
 return r;
}
void subtractRect(Rect r,Rect cut,std::vector<Rect>& output){
 float x0=std::max(r.s0,cut.s0),x1=std::min(r.s1,cut.s1),y0=std::max(r.t0,cut.t0),y1=std::min(r.t1,cut.t1);
 if(x0>=x1||y0>=y1){output.push_back(r);return;}
 auto addRect=[&](Rect v){if(v.s1>v.s0&&v.t1>v.t0)output.push_back(v);};
 addRect({r.s0,r.t0,x0,r.t1});addRect({x1,r.t0,r.s1,r.t1});
 addRect({x0,r.t0,x1,y0});addRect({x0,y1,x1,r.t1});
}
float blend(float a,float b,float c,float d,float s,float t){return (a+(b-a)*s)*(1-t)+(d+(c-d)*s)*t;}
bool inside(Vec3 v){return finite(v)&&v.x>=0&&v.x<=1&&v.y>=0&&v.y<=1&&v.z>=0&&v.z<=1;}
void validate(const Palette& p){
 if(p.models.empty()||!p.models[0].quads.empty()||p.models[0].occludes||p.models[0].transparentGroup||p.models[0].mergeFaces)throw std::invalid_argument("palette[0] must be air");
 for(auto& m:p.models){
  if((m.occludes|m.mergeFaces)&~63u)throw std::invalid_argument("invalid occlusion mask");
  for(auto& q:m.quads){
   if(static_cast<unsigned>(q.boundary)>6||static_cast<unsigned>(q.material.layer)>2||!finite(q.normal)||dot(q.normal,q.normal)<.0001f)throw std::invalid_argument("invalid face");
   for(auto v:q.p)if(!inside(v))throw std::invalid_argument("model vertex outside block");
   for(auto uv:q.uv)if(!std::isfinite(uv.u)||!std::isfinite(uv.v)||uv.u<0||uv.u>1||uv.v<0||uv.v>1)throw std::invalid_argument("invalid atlas UV");
   if(dot(cross(sub(q.p[1],q.p[0]),sub(q.p[2],q.p[0])),q.normal)<=0||dot(cross(sub(q.p[2],q.p[0]),sub(q.p[3],q.p[0])),q.normal)<=0)throw std::invalid_argument("quad winding");
   if(q.boundary!=Face::none){unsigned f=static_cast<unsigned>(q.boundary);for(auto v:q.p){float c=f<2?v.x:f<4?v.y:v.z;if(c!=float(f%2))throw std::invalid_argument("face not on boundary");}}
  }
 }
}
constexpr size_t chunkCellCount(int32_t lo,int32_t hi){return size_t(int64_t(hi)-lo)*256;}
size_t chunkBytes(const Chunk& c){return sizeof(Chunk)+c.cells.capacity()*sizeof(Cell);}
struct Fingerprint {
 uint64_t h=14695981039346656037ull;
 void byte(uint8_t x){h^=x;h*=1099511628211ull;}
 void word(uint64_t x){for(unsigned i=0;i<8;++i)byte(uint8_t(x>>(8*i)));}
 void f(float x){word(std::bit_cast<uint32_t>(x));}
};
uint64_t fingerprint(const Palette& p){Fingerprint h;h.word(p.models.size());for(auto& m:p.models){h.word(m.blockId);h.word(m.stateId);h.word(m.occludes);h.word(m.mergeFaces);h.word(m.transparentGroup);h.word(m.quads.size());for(auto& q:m.quads){h.word(q.material.atlas);h.word(q.material.material);h.word(unsigned(q.material.layer));h.word(unsigned(q.boundary));h.word(q.biomeTint);h.f(q.normal.x);h.f(q.normal.y);h.f(q.normal.z);for(unsigned i=0;i<4;++i){h.f(q.p[i].x);h.f(q.p[i].y);h.f(q.p[i].z);h.f(q.uv[i].u);h.f(q.uv[i].v);}}}return h.h;}
using Bytes=std::vector<uint8_t>;
void append(Bytes& b,uint64_t value,unsigned n){for(unsigned i=0;i<n;++i)b.push_back(uint8_t(value>>(8*i)));}
uint64_t read(const Bytes& b,size_t& p,unsigned n){if(p>b.size()||n>b.size()-p)throw std::runtime_error("short snapshot");uint64_t r=0;for(unsigned i=0;i<n;++i)r|=uint64_t(b[p++])<<(8*i);return r;}
Bytes prefix(const MapKey& k,uint64_t palette,ChunkPos pos){
 Bytes b={'M','3','D','V','O','X',1,0};append(b,k.world.size(),4);b.insert(b.end(),k.world.begin(),k.world.end());
 for(auto x:{k.dimension,k.centerX,k.centerZ,k.minY,k.maxY,pos.x,pos.z})append(b,uint32_t(x),4);
 append(b,uint64_t(k.id),8);append(b,k.scale,1);append(b,palette,8);return b;
}
uint64_t checksum(const Bytes& b,size_t n){Fingerprint h;for(size_t i=0;i<n;++i)h.byte(b[i]);return h.h;}
void atomicWrite(const std::string& path,const Bytes& b){
 if(path.empty()||path.find('\0')!=std::string::npos)throw std::invalid_argument("invalid snapshot path");
 std::string name=path+".tmp.XXXXXX";std::vector<char> tmp(name.begin(),name.end());tmp.push_back(0);
 int fd=mkstemp(tmp.data());if(fd<0)throw std::runtime_error("cannot create snapshot");
 try{size_t off=0;while(off<b.size()){ssize_t n=::write(fd,b.data()+off,b.size()-off);if(n<0&&errno==EINTR)continue;if(n<=0)throw std::runtime_error("snapshot write failed");off+=size_t(n);}if(fsync(fd)!=0)throw std::runtime_error("snapshot fsync failed");int rc=::close(fd);fd=-1;if(rc!=0||std::rename(tmp.data(),path.c_str())!=0)throw std::runtime_error("snapshot commit failed");}
 catch(...){if(fd>=0)::close(fd);::unlink(tmp.data());throw;}
}
void validateOptions(Options o){if(!std::isfinite(o.heightScale)||o.heightScale<=0||o.heightScale>64||!std::isfinite(o.modelExtent)||o.modelExtent<=0||o.modelExtent>4096||!o.faceBudget||o.faceBudget>1000000)throw std::invalid_argument("invalid mesh options");}
}
Bounds bounds(const MapKey& k){
 if(k.world.empty()||k.world.size()>4096||k.scale>4||k.minY<=INT32_MIN+1||k.maxY>=INT32_MAX-1||k.minY>=k.maxY||int64_t(k.maxY)-k.minY>4096)throw std::invalid_argument("invalid map identity/range");
 // The native map preview worker uses SDIV center / blocksPerPixel,
 // then subtracts 64 pixels and multiplies back (truncation toward zero).
 int64_t step=1LL<<k.scale,half=64*step;
 int64_t x0=(int64_t(k.centerX)/step)*step-half,z0=(int64_t(k.centerZ)/step)*step-half,x1=x0+2*half,z1=z0+2*half;
 // Reserve one-block halo and safe chunk arithmetic.
 if(x0<INT32_MIN+32||z0<INT32_MIN+32||x1>INT32_MAX-32||z1>INT32_MAX-32)throw std::invalid_argument("map outside coordinate range");
 return {int32_t(x0),int32_t(z0),int32_t(x1),int32_t(z1)};
}
int32_t floorDiv16(int32_t v) noexcept {return v/16-(v%16<0);}
Model cube(uint32_t id,uint32_t state,const std::array<FaceTexture,6>& f,uint8_t opaque,uint32_t group){
 Model m{id,state,opaque,group,uint8_t(group?63:0),{}};
 for(unsigned i=0;i<6;++i)m.quads.push_back({corners[i],f[i].uv,normals[i],f[i].material,static_cast<Face>(i),f[i].biomeTint});
 return m;
}
size_t Mesh::bytes() const noexcept {size_t n=sizeof(Mesh);for(auto& [mat,b]:batches){(void)mat;n+=sizeof(Material)+sizeof(Batch)+b.vertices.capacity()*sizeof(Vertex)+b.indices.capacity()*sizeof(uint32_t);}return n;}
Cache::Cache(MapKey k,Palette p,size_t ss,size_t ms):key_(std::move(k)),bounds_(bounds(key_)),palette_(std::move(p)),maxSnapshot_(ss),maxMesh_(ms){validate(palette_);paletteFingerprint_=fingerprint(palette_);if(!ss||!ms)throw std::invalid_argument("zero cache budget");}
void Cache::invalidate(ChunkPos p){for(int dz=-1;dz<=1;++dz)for(int dx=-1;dx<=1;++dx){auto it=meshes_.find({p.x+dx,p.z+dz});if(it!=meshes_.end()){meshBytes_-=it->second.mesh->bytes();meshes_.erase(it);}}}
void Cache::put(Chunk c){
 if(c.pos.x<floorDiv16(bounds_.x0)||c.pos.x>floorDiv16(bounds_.x1-1)||c.pos.z<floorDiv16(bounds_.z0)||c.pos.z>floorDiv16(bounds_.z1-1)||c.minY!=key_.minY||c.maxY!=key_.maxY||c.cells.size()!=chunkCellCount(c.minY,c.maxY))throw std::invalid_argument("chunk outside map or incomplete");
 for(auto cell:c.cells)if(cell.model>=palette_.models.size()||cell.sky>15||cell.block>15)throw std::invalid_argument("invalid cell");
 auto p=std::make_shared<const Chunk>(std::move(c));std::lock_guard lock(mutex_);auto i=chunks_.find(p->pos);
 if(i!=chunks_.end()&&p->revision<=i->second->revision)throw std::invalid_argument("non-increasing chunk revision");
 size_t old=i==chunks_.end()?0:chunkBytes(*i->second),next=chunkBytes(*p);
 if(next>maxSnapshot_-(snapshotBytes_-old))throw std::length_error("snapshot budget exceeded; retain old data");
 chunks_.insert_or_assign(p->pos,p);snapshotBytes_=snapshotBytes_-old+next;invalidate(p->pos);
}
void Cache::saveChunk(ChunkPos p,const std::string& path) const {
 std::shared_ptr<const Chunk> c;{std::lock_guard lock(mutex_);auto it=chunks_.find(p);if(it==chunks_.end())throw std::invalid_argument("uncaptured chunk");c=it->second;}
 auto b=prefix(key_,paletteFingerprint_,p);b.reserve(b.size()+16+10*c->cells.size());append(b,c->revision,8);
 for(auto cell:c->cells){append(b,cell.model,4);append(b,cell.tint,4);append(b,cell.sky,1);append(b,cell.block,1);}
 append(b,checksum(b,b.size()),8);atomicWrite(path,b);
}
void Cache::loadChunk(ChunkPos p,const std::string& path){
 if(path.empty()||path.find('\0')!=std::string::npos)throw std::invalid_argument("invalid snapshot path");
 auto expected=prefix(key_,paletteFingerprint_,p);size_t cells=chunkCellCount(key_.minY,key_.maxY),size=expected.size()+16+cells*10;
 if(cells*sizeof(Cell)>maxSnapshot_)throw std::length_error("snapshot budget exceeded");
 std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file||file.tellg()!=std::streamoff(size))throw std::runtime_error("snapshot size mismatch");
 Bytes b(size);file.seekg(0);if(!file.read(reinterpret_cast<char*>(b.data()),std::streamsize(size)))throw std::runtime_error("snapshot read failed");
 if(!std::equal(expected.begin(),expected.end(),b.begin()))throw std::runtime_error("snapshot identity/palette mismatch");
 size_t checkPos=size-8;if(read(b,checkPos,8)!=checksum(b,size-8))throw std::runtime_error("snapshot checksum mismatch");
 size_t off=expected.size();Chunk c{p,read(b,off,8),key_.minY,key_.maxY,{}};c.cells.reserve(cells);
 for(size_t i=0;i<cells;++i){auto model=uint32_t(read(b,off,4)),tint=uint32_t(read(b,off,4));auto sky=uint8_t(read(b,off,1)),block=uint8_t(read(b,off,1));c.cells.push_back({model,tint,sky,block});}
 put(std::move(c));
}
void Cache::erase(ChunkPos p){std::lock_guard lock(mutex_);auto i=chunks_.find(p);if(i!=chunks_.end()){snapshotBytes_-=chunkBytes(*i->second);chunks_.erase(i);invalidate(p);}}
size_t Cache::snapshotBytes() const {std::lock_guard lock(mutex_);return snapshotBytes_;}
size_t Cache::meshBytes() const {std::lock_guard lock(mutex_);return meshBytes_;}
Result Cache::mesh(ChunkPos tile,Options o){
 validateOptions(o);
 if(tile.x<floorDiv16(bounds_.x0)||tile.x>floorDiv16(bounds_.x1-1)||tile.z<floorDiv16(bounds_.z0)||tile.z>floorDiv16(bounds_.z1-1))throw std::invalid_argument("tile outside map");
 std::array<std::shared_ptr<const Chunk>,9> capture{};
 auto gather=[&]{std::array<std::shared_ptr<const Chunk>,9> a{};for(int dz=-1;dz<=1;++dz)for(int dx=-1;dx<=1;++dx){auto it=chunks_.find({tile.x+dx,tile.z+dz});if(it!=chunks_.end())a[(dz+1)*3+dx+1]=it->second;}return a;};
 {std::lock_guard lock(mutex_);auto i=meshes_.find(tile);if(i!=meshes_.end()&&i->second.options==o){i->second.last=++clock_;return {Status::ready,i->second.mesh,true};}capture=gather();}
 if(!capture[4])return {Status::missing,{},false};
 auto cell=[&](int32_t x,int32_t y,int32_t z)->const Cell*{
  static constexpr Cell air{};
  if(x<bounds_.x0||x>=bounds_.x1||z<bounds_.z0||z>=bounds_.z1||y<key_.minY||y>=key_.maxY)return &air;
  int cx=floorDiv16(x),cz=floorDiv16(z),dx=cx-tile.x,dz=cz-tile.z;
  if(dx<-1||dx>1||dz<-1||dz>1)return nullptr;
  auto& c=capture[(dz+1)*3+dx+1];if(!c)return nullptr;
  return &c->cells[(size_t(y-c->minY)*16+size_t(z-cz*16))*16+size_t(x-cx*16)];
 };
 auto mesh=std::make_shared<Mesh>();float step=o.modelExtent/float(bounds_.x1-bounds_.x0);
 // Positive determinant: (world X,Y,Z) -> (map X,map Y,-outward depth).
 for(int32_t y=key_.minY;y<key_.maxY;++y)for(int32_t z=std::max(tile.z*16,bounds_.z0);z<std::min(tile.z*16+16,bounds_.z1);++z)for(int32_t x=std::max(tile.x*16,bounds_.x0);x<std::min(tile.x*16+16,bounds_.x1);++x){
  const auto& c=*cell(x,y,z);if(!c.model)continue;const auto& m=palette_.models[c.model];
  for(auto& q:m.quads){
   const Model* neighbor=nullptr;
   if(q.boundary!=Face::none){unsigned f=static_cast<unsigned>(q.boundary);auto d=delta[f];auto n=cell(x+d[0],y+d[1],z+d[2]);if(!n)return {Status::missing,{},false};
    neighbor=&palette_.models[n->model];
    if((neighbor->occludes&(1u<<(f^1u)))||(m.transparentGroup&&m.transparentGroup==neighbor->transparentGroup&&(m.mergeFaces&(1u<<f))&&(neighbor->mergeFaces&(1u<<(f^1u)))))continue;
   }
   std::vector<Rect> pieces;
   bool clipped=false;
   auto axes=rectangle(q);
   if(o.clipPartialFaces&&neighbor&&axes){
    for(auto& other:neighbor->quads){
     if(other.boundary==Face::none||unsigned(other.boundary)!=(unsigned(q.boundary)^1u)||other.material.layer!=Layer::opaque||!rectangle(other))continue;
     if(!clipped){pieces.push_back(fullRect);clipped=true;}
     std::vector<Rect> remainder;auto covered=projected(q,*axes,other);
     for(auto r:pieces){subtractRect(r,covered,remainder);if(remainder.size()>o.faceBudget)return {Status::budget,{},false};}
     pieces=std::move(remainder);if(pieces.empty())break;
    }
   }
   if(clipped&&pieces.empty())continue;
   float shade=1;if(o.directional){auto n=normalized(q.normal);shade=.6f+.4f*std::max(0.f,n.y)+.2f*std::abs(n.z);shade=std::min(shade,1.f);if(n.y<-.5f)shade=.5f;}
   std::array<float,4> ao{1,1,1,1};
   if(o.ambientOcclusion&&axes&&m.occludes==63&&q.material.layer==Layer::opaque){
    unsigned f=unsigned(q.boundary);auto d=delta[f];
    // Only the complete opaque voxel path uses the standard three-neighbor
    // corner rule. Unknown halo data is never silently treated as air.
    bool full=std::abs(axes->da)==1&&std::abs(axes->db)==1;
    if(full)for(unsigned i=0;i<4;++i){
     std::array<int,3> da=d,db=d,dc=d;int sa=axis(q.p[i],axes->a)==0?-1:1,sb=axis(q.p[i],axes->b)==0?-1:1;
     da[axes->a]+=sa;db[axes->b]+=sb;dc[axes->a]+=sa;dc[axes->b]+=sb;
     auto solid=[&](std::array<int,3> offset)->std::optional<bool>{auto c=cell(x+offset[0],y+offset[1],z+offset[2]);if(!c)return {};return palette_.models[c->model].occludes==63;};
     auto a=solid(da),b=solid(db),c=solid(dc);if(!a||!b||!c)return {Status::missing,{},false};
     unsigned darkness=*a&&*b?3:unsigned(*a)+unsigned(*b)+unsigned(*c);ao[i]=1.f-.15f*float(darkness);
    }
   }
   Vec3 normal=normalized({q.normal.x,q.normal.z,-q.normal.y/o.heightScale});
   auto emit=[&](Rect r,bool remap){
    if(mesh->faces>=o.faceBudget)return false;
    auto& batch=mesh->batches[q.material];uint32_t start=static_cast<uint32_t>(batch.vertices.size());
    const std::array<UV,4> st={{{r.s0,r.t0},{r.s1,r.t0},{r.s1,r.t1},{r.s0,r.t1}}};
    std::array<float,4> vertexShade{};
    for(unsigned i=0;i<4;++i){auto v=q.p[i];auto uv=q.uv[i];float occ=ao[i];
     if(remap){auto [s,t]=st[i];v=add(q.p[0],add(mul(sub(q.p[1],q.p[0]),s),mul(sub(q.p[3],q.p[0]),t)));
      uv={blend(q.uv[0].u,q.uv[1].u,q.uv[2].u,q.uv[3].u,s,t),blend(q.uv[0].v,q.uv[1].v,q.uv[2].v,q.uv[3].v,s,t)};
      occ=blend(ao[0],ao[1],ao[2],ao[3],s,t);
     }
     vertexShade[i]=shade*occ;
     Vec3 point{(float(x-bounds_.x0)+v.x)*step,(float(z-bounds_.z0)+v.z)*step,-(float(y-key_.minY)+v.y)*step*o.heightScale};
     auto& box=mesh->box;if(!box.valid)box={point,point,true};else {box.low={std::min(box.low.x,point.x),std::min(box.low.y,point.y),std::min(box.low.z,point.z)};box.high={std::max(box.high.x,point.x),std::max(box.high.y,point.y),std::max(box.high.z,point.z)};}
     batch.vertices.push_back({point,normal,uv,q.biomeTint?c.tint:0xffffffffu,o.lighting?c.sky:uint8_t(15),o.lighting?c.block:uint8_t(15),static_cast<uint8_t>(std::lround(vertexShade[i]*255)),0});
    }
    if(vertexShade[0]+vertexShade[2]>vertexShade[1]+vertexShade[3])for(auto j:{0u,1u,3u,1u,2u,3u})batch.indices.push_back(start+j);
    else for(auto j:{0u,1u,2u,0u,2u,3u})batch.indices.push_back(start+j);
    ++mesh->faces;return true;
   };
   if(clipped){for(auto r:pieces)if(!emit(r,true))return {Status::budget,{},false};}
   else if(!emit(fullRect,false))return {Status::budget,{},false};
  }
 }
 size_t bytes=mesh->bytes();if(bytes>maxMesh_)return {Status::budget,{},false};
 {std::lock_guard lock(mutex_);if(capture!=gather())return {Status::missing,{},false};
  auto i=meshes_.find(tile);if(i!=meshes_.end()){if(i->second.options==o){i->second.last=++clock_;return {Status::ready,i->second.mesh,true};}meshBytes_-=i->second.mesh->bytes();meshes_.erase(i);}
  while(meshBytes_>maxMesh_-bytes){auto oldest=std::min_element(meshes_.begin(),meshes_.end(),[](auto& a,auto& b){return a.second.last<b.second.last;});meshBytes_-=oldest->second.mesh->bytes();meshes_.erase(oldest);}
  meshes_.emplace(tile,Entry{o,mesh,++clock_});meshBytes_+=bytes;
 }
 return {Status::ready,std::move(mesh),false};
}
}
