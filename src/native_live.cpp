#include "native_live.hpp"
#include "saved_map.hpp"
#include <android/log.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cinttypes>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <tuple>

namespace map3d::native_live {
namespace {
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
using Time=Clock::time_point;
using live::Column;using live::Run;using live::Mesh;using live::Snapshot;
constexpr char tag[]="3DItemFrameMap";
#define INFO(...) __android_log_print(ANDROID_LOG_INFO,tag,__VA_ARGS__)
#define WARN(...) __android_log_print(ANDROID_LOG_WARN,tag,__VA_ARGS__)
constexpr size_t maxMaps=4;
constexpr size_t maxColumnsPerSlice=48;
constexpr auto captureBudget=1500us;
constexpr auto captureInterval=16ms;
constexpr auto buildInterval=250ms;
P base=0;
template<class F> F fn(P rva){return reinterpret_cast<F>(base+rva);}
template<class T> T field(P obj,size_t off){T out;std::memcpy(&out,reinterpret_cast<const void*>(obj+off),sizeof(T));return out;}
struct BlockPos {int32_t x,y,z;};
struct ChunkBlockPos {uint8_t x,z;int16_t y;};
struct NativeColor {float r,g,b,a;};
static_assert(sizeof(BlockPos)==12&&sizeof(ChunkBlockPos)==4&&sizeof(NativeColor)==16);
static_assert(sizeof(std::shared_ptr<void>)==16);
// The native sampler calls this helper with x0 ChunkSource, x1 BlockPos and
// x8 shared_ptr<LevelChunk> result. Android libc++ shared_ptr<void> has the same
// two-word ownership representation and non-trivial AAPCS64 indirect return.
using Pin=std::shared_ptr<void>;
struct Key {
 P level=0;int64_t id=0;int32_t dim=0,cx=0,cz=0;uint8_t scale=0;
 auto operator<=>(const Key&) const=default;
};
struct Record {
 Snapshot data;
 uint64_t serial=0,revision=1,lastQueued=0;
 size_t cursor=0,captured=0,bytes=0;
 Time lastUsed{},nextRound{},lastBuild{},lastSlice{},lastNotice{};
 bool pixelsReady=false;
 int minY=0,maxY=1;
 bool depthPending=false;
 std::shared_ptr<const Mesh> mesh;
};
struct Job {Key key;uint64_t serial;Snapshot data;};
std::mutex mutex;
std::condition_variable wake;
std::map<Key,std::unique_ptr<Record>> records;
// A common altitude datum for every map in the same live world/dimension.
// It only decreases as genuine terrain is discovered, preventing adjacent maps
// from getting arbitrary unrelated height origins.
std::map<std::pair<P,int32_t>,int32_t> datums;
std::optional<Job> queued;
std::thread worker;
bool running=false;
depth::Settings depthSetting{depth::defaultY,true};
std::atomic<bool> visible=true;
Time nextCapture{};
uint64_t serialClock=0,revisionClock=0;
bool warnedSource=false,warnedCapture=false;
std::optional<SavedMapHeader> header(P saved){
 if(!saved)return {};
 std::array<std::byte,savedMapHeaderBytes> bytes{};
 std::memcpy(bytes.data(),reinterpret_cast<const void*>(saved),bytes.size());return decodeSavedMap(bytes);
}
const uint32_t* pixels(P saved){
 P lo=field<P>(saved,0x30),hi=field<P>(saved,0x38);
 if(!lo||hi<lo||hi-lo!=sizeof(live::Pixels))return nullptr;
 return reinterpret_cast<const uint32_t*>(lo);
}
uint32_t pack(NativeColor c,uint32_t fallback){
 if(!std::isfinite(c.r)||!std::isfinite(c.g)||!std::isfinite(c.b)||!std::isfinite(c.a)||c.a<.01f)return fallback|0xff000000u;
 auto u=[](float f){return uint32_t(std::lround(std::clamp(f,0.f,1.f)*255.f));};
 return u(c.r)|(u(c.g)<<8)|(u(c.b)<<16)|0xff000000u;
}
// Every stored solid interval is a run of actually observed, adjacent blocks.
// Air is omitted. There is no synthetic terrain or RGB-to-height conversion.
std::shared_ptr<const Column> readColumn(P region,P chunk,P air,int32_t x,int32_t z,int minY,int maxY,uint32_t fallback){
 auto c=std::make_shared<Column>();c->minY=int16_t(minY);c->maxY=int16_t(maxY);
 ChunkBlockPos cp{uint8_t(uint32_t(x)&15u),uint8_t(uint32_t(z)&15u),0};
 // Scan the whole actual column: no render-thread mutation of the native height cache.
 int top=maxY-1;
 auto get=fn<P(*)(P,const ChunkBlockPos*)>(0x10507668);
 auto color=fn<NativeColor(*)(P,P,const BlockPos*)>(0x103a5080);
 auto mat=fn<P(*)(P)>(0x1039b344);
 auto isLiquid=fn<bool(*)(P)>(0x10b5e3e4);
 auto brightness=fn<uint16_t(*)(P,const ChunkBlockPos*)>(0x105092f0);
 P last=0;
 Run run{};
 auto flush=[&]{if(last&&last!=air)c->solid.push_back(run);};
 // Scan down to the native minimum height. Run-length storage keeps large
 // homogeneous underground volumes small; mesh generation later clips a
 // common cross section instead of inventing a solid base.
 for(int y=top;y>=minY;--y){
  cp.y=int16_t(y-minY);P block=get(chunk,&cp);if(!block)return {};
  if(block==last){if(block!=air)run.low=int16_t(y);continue;}
  flush();last=block;
  if(block==air)continue;
  BlockPos bp{x,y,z};uint32_t rgba=pack(color(block,region,&bp),fallback);
  P material=mat(block);bool liquid=material&&isLiquid(material);
  cp.y=int16_t(std::min(y+1,maxY-1)-minY);uint16_t light=brightness(chunk,&cp);
  uint8_t l=uint8_t(std::min<unsigned>(15,std::max<unsigned>(light&255u,light>>8)));
  run={int16_t(y),int16_t(y+1),rgba,l,liquid};
 }
 flush();std::reverse(c->solid.begin(),c->solid.end());return c;
}
size_t gridIndex(size_t cursor){
 // Tile-major traversal reuses the same strong chunk pin across nearby columns.
 size_t tile=cursor/256,local=cursor%256;
 size_t x=(tile%8)*16+local%16,z=(tile/8)*16+local/16;
 return z*128+x;
}
void updateDatum(const Key& key,int y){
 auto dk=std::pair{key.level,key.dim};auto it=datums.find(dk);
 if(it!=datums.end()&&it->second<=y)return;
 datums[dk]=y;
 for(auto& [k,r]:records)if(k.level==key.level&&k.dim==key.dim){if(depthSetting.automatic){r->data.baseY=depth::effective(depthSetting,r->minY,r->maxY,y);r->revision=++revisionClock;}}
}
void queue(const Key& key,Record& r,Time now){
 if(!running||queued||!r.captured||r.lastQueued==r.revision||now-r.lastBuild<buildInterval)return;
 r.data.revision=r.revision;queued.emplace(Job{key,r.serial,r.data});
 r.lastQueued=r.revision;r.lastBuild=now;wake.notify_one();
}
void work(){
 for(;;){
  Job job;
  {std::unique_lock lock(mutex);wake.wait(lock,[]{return !running||queued.has_value();});if(!running)return;
   job=std::move(*queued);queued.reset();}
  try{
   auto begin=Clock::now();auto mesh=live::build(job.data);
   auto ms=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
   std::lock_guard lock(mutex);auto i=records.find(job.key);
   if(!running||i==records.end()||i->second->serial!=job.serial)continue;
   auto& r=*i->second;
   if(!mesh&&r.depthPending){r.mesh.reset();r.depthPending=false;}
   if(mesh&&(!r.mesh||mesh->revision>r.mesh->revision)){
    r.depthPending=false;
    bool first=!r.mesh,complete=mesh->captured==live::columnCount&&(!r.mesh||r.mesh->captured!=live::columnCount);
    r.mesh=std::move(mesh);
    if(first||complete)INFO("Voxel CPU mesh: map=%" PRId64 " captured=%u/16384 voxelFaces=%u fallbackFaces=%u lod=%u build=%.2fms",job.key.id,r.mesh->captured,r.mesh->voxelFaces,r.mesh->fallbackFaces,r.mesh->lod,ms);
   }
  }catch(...){std::lock_guard lock(mutex);auto i=records.find(job.key);if(i!=records.end()&&i->second->serial==job.serial)i->second->lastQueued=0;}
 }
}
}
void start(P b){
 std::lock_guard lock(mutex);base=b;records.clear();datums.clear();queued.reset();nextCapture={};warnedSource=warnedCapture=false;
 depthSetting={depth::defaultY,true};visible.store(true);running=true;
 try{worker=std::thread(work);}catch(...){running=false;throw;}
}
void stop() noexcept {
 {std::lock_guard lock(mutex);running=false;queued.reset();wake.notify_all();}
 if(worker.joinable())worker.join();
 std::lock_guard lock(mutex);records.clear();datums.clear();
}
void setVisible(bool enabled) noexcept {visible.store(enabled);}
void setDepth(depth::Settings settings) noexcept {
 std::lock_guard lock(mutex);
 if(settings==depthSetting)return;
 depthSetting=settings;
 if(queued){auto i=records.find(queued->key);if(i!=records.end())i->second->lastQueued=0;queued.reset();}
 for(auto& [key,r]:records){
  auto d=datums.find({key.level,key.dim});int datum=d!=datums.end()?d->second:r->minY;
  int y=depth::effective(settings,r->minY,r->maxY,datum);
  if(y==r->data.baseY)continue;
  r->data.baseY=y;r->revision=++revisionClock;r->serial=++serialClock;
  r->lastQueued=0;r->lastBuild={};r->depthPending=true;
 }
}
void forgetLevel(P level) noexcept {
 std::lock_guard lock(mutex);
 for(auto i=records.begin();i!=records.end();){if(i->first.level==level)i=records.erase(i);else ++i;}
 for(auto i=datums.begin();i!=datums.end();){if(i->first.first==level)i=datums.erase(i);else ++i;}
 if(queued&&queued->key.level==level)queued.reset();
}
std::shared_ptr<const Mesh> capture(P region,P saved,bool frame) noexcept {
 try{
  if(!visible.load())return {};
  auto h=header(saved);const auto* px=pixels(saved);if(!h||!px||!region)return {};
  std::unique_lock lock(mutex);if(!running)return {};
  // Only the exact concrete BlockSource layout proven by the ELF is accepted.
  if(field<P>(region,0)!=base+0x13e80988){if(frame&&!warnedSource){WARN("Live region type differs from verified BlockSource; flat fallback (vptr RVA=%" PRIxPTR ")",field<P>(region,0)-base);warnedSource=true;}return {};}
  P level=fn<P(*)(P)>(0xfcc3450)(region);if(!level)return {};
  if(!frame&&field<P>(level,0)!=base+0x13b437e0)return {}; // only client-level held-map capture
  int dim=fn<int32_t(*)(P)>(0xfcc3468)(region);if(dim!=h->dimension)return {};
  int minY=fn<int16_t(*)(P)>(0xfcc7e1c)(region),maxY=fn<int16_t(*)(P)>(0xfcc7e14)(region);
  if(minY< -2048||maxY>2048||maxY<=minY||maxY-minY>1024)return {};
  auto bounds=live::origin(h->centerX,h->centerZ,h->scale);
  Key key{level,h->id,dim,h->centerX,h->centerZ,h->scale};
  auto now=Clock::now();auto it=records.find(key);
  if(it==records.end()){
   if(records.size()>=maxMaps){auto old=std::min_element(records.begin(),records.end(),[](const auto& a,const auto& b){return a.second->lastUsed<b.second->lastUsed;});records.erase(old);}
   auto r=std::make_unique<Record>();r->serial=++serialClock;r->revision=++revisionClock;r->data.scale=h->scale;
   auto d=datums.find({level,dim});r->minY=minY;r->maxY=maxY;r->data.baseY=depth::effective(depthSetting,minY,maxY,d!=datums.end()?d->second:minY);
   it=records.emplace(key,std::move(r)).first;
   INFO("Live map registered: id=%" PRId64 " center=(%d,%d) scale=%u dimension=%d y=[%d,%d)",key.id,key.cx,key.cz,unsigned(key.scale),dim,minY,maxY);
  }
  auto& r=*it->second;r.lastUsed=now;
  if(!r.pixelsReady||std::memcmp(r.data.pixels.data(),px,sizeof(live::Pixels))!=0){
   std::memcpy(r.data.pixels.data(),px,sizeof(live::Pixels));r.pixelsReady=true;r.revision=++revisionClock;
  }
  // Global time budget bounds extra live world reads even with many visible frames.
  bool turn=true;
  for(const auto& [other,rec]:records)if(other!=key&&now-rec->lastUsed<300ms&&now>=rec->nextRound&&rec->lastSlice<r.lastSlice){turn=false;break;}
  if(turn&&now>=nextCapture&&now>=r.nextRound){
   r.lastSlice=now;
   nextCapture=now+captureInterval;auto deadline=now+captureBudget;
   P source=fn<P(*)(P)>(0xfcc2c60)(region);
   BlockPos outside{bounds.x,minY-1,bounds.z};P air=fn<P(*)(P,const BlockPos*)>(0xfcc5b6c)(region,&outside);
   if(source&&air){
    int prevX=0,prevZ=0;bool hasChunk=false;Pin pin;size_t done=0,scanned=0;
    const int step=1<<h->scale;
    while(r.cursor<live::columnCount&&done<maxColumnsPerSlice&&scanned<1024&&Clock::now()<deadline){
     size_t index=gridIndex(r.cursor++);++scanned;
     uint32_t pixel=r.data.pixels[index];if((pixel>>24)<200)continue; // unexplored stays vanilla
     int32_t x=bounds.x+int32_t(index%128)*step+step/2,z=bounds.z+int32_t(index/128)*step+step/2;
     int cx=live::floorDiv16(x),cz=live::floorDiv16(z);
     if(!hasChunk||cx!=prevX||cz!=prevZ){BlockPos p{x,minY,z};pin=fn<Pin(*)(P,const BlockPos*)>(0x10548c8c)(source,&p);prevX=cx;prevZ=cz;hasChunk=true;}
     if(!pin)continue;
     ++done;auto c=readColumn(region,reinterpret_cast<P>(pin.get()),air,x,z,minY,maxY,pixel);
     if(!c)continue;
     auto& old=r.data.cols[index];
     if(!old||*old!=*c){size_t before=old?sizeof(Column)+old->solid.capacity()*sizeof(Run):0;size_t after=sizeof(Column)+c->solid.capacity()*sizeof(Run);if(r.bytes-before+after>8u*1024u*1024u)continue;r.bytes=r.bytes-before+after;if(!old)++r.captured;old=std::move(c);r.revision=++revisionClock;
      if(!old->solid.empty())updateDatum(key,std::max(minY,live::highest(*old)-8));}
    }
    if(now-r.lastNotice>5s){r.lastNotice=now;INFO("Live terrain capture: map=%" PRId64 " columns=%zu/16384 cursor=%zu readyChunkReads=%zu storage=%zu bytes",key.id,r.captured,r.cursor,done,r.bytes);}
    if(r.cursor==live::columnCount){r.cursor=0;r.nextRound=Clock::now()+(r.captured==live::columnCount?12s:2s);}
   }else if(frame&&!warnedCapture){WARN("Native chunk source or registry air unavailable; retaining vanilla map until capture is possible");warnedCapture=true;}
  }
  queue(key,r,now);return r.mesh;
 }catch(...){return {};}
}
}
