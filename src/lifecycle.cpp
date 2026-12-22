#include "saved_map.hpp"
#include "native_live.hpp"
#include "menu.hpp"
#include <algorithm>
#include <chrono>
#include <list>
#include <thread>
#include <vector>
#include "signatures.hpp"
#include <android/log.h>
#include <link.h>
#include <dlfcn.h>
#include <array>
#include <atomic>
#include <cinttypes>
#include <cstring>
#include <mutex>
#include <string_view>
namespace pl::mod {
class ModContext;
using LifecycleFunction=bool(*)(void*,ModContext&);
struct ModRegistration{void* instance; LifecycleFunction load,enable,disable,unload;};
}
static_assert(sizeof(pl::mod::ModRegistration)==40);
extern "C" void map3d_mesh_end(void*,void*,void*,const char*);
namespace {
using P=uintptr_t;
using Map=void(*)(P,P,P,P,P,P,P,P,P,P);
using Hook=int(*)(void*,void*,void**,int);
using Unhook=bool(*)(void*,void*);
constexpr char tag[]="3DItemFrameMap";
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,tag,__VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,tag,__VA_ARGS__)
constexpr P mapRva=0xa08f890;
constexpr P frameReturn=0xa08dc74;
constexpr std::array<uint8_t,20> targetId={0xfe,0x42,0xaf,0x05,0x77,0x97,0x17,0x40,0xc9,0x2f,0xf1,0x8c,0xd3,0x29,0x78,0xef,0x42,0x87,0xd8,0x24};
struct Module {
 P base=0;bool id=false;std::array<std::pair<P,P>,8> exec{};size_t count=0;
 bool contains(P rva,size_t size) const {for(size_t i=0;i<count;++i){auto [lo,hi]=exec[i];if(rva>=lo&&rva<=hi&&size<=hi-rva)return true;}return false;}
};
int findModule(dl_phdr_info* i,size_t,void* context){
 if(!i->dlpi_name)return 0;
 std::string_view name=i->dlpi_name;size_t slash=name.find_last_of('/');if(name.substr(slash==name.npos?0:slash+1)!="libminecraftpe.so")return 0;
 auto& m=*static_cast<Module*>(context);m.base=i->dlpi_addr;
 for(size_t j=0;j<i->dlpi_phnum;++j){auto& p=i->dlpi_phdr[j];
  if(p.p_type==PT_LOAD&&(p.p_flags&PF_X)&&m.count<m.exec.size())m.exec[m.count++]={p.p_vaddr,p.p_vaddr+p.p_filesz};
  if(p.p_type!=PT_NOTE)continue;
  auto* q=reinterpret_cast<const uint8_t*>(m.base+p.p_vaddr);size_t n=p.p_filesz,off=0;
  while(off+12<=n){uint32_t a,b,t;std::memcpy(&a,q+off,4);std::memcpy(&b,q+off+4,4);std::memcpy(&t,q+off+8,4);off+=12;
   size_t na=(size_t(a)+3)&~size_t(3),nb=(size_t(b)+3)&~size_t(3);if(na>n-off||nb>n-off-na)break;
   if(a==4&&b==targetId.size()&&t==3&&std::memcmp(q+off,"GNU",4)==0&&std::memcmp(q+off+na,targetId.data(),b)==0)m.id=true;
   off+=na+nb;
  }
 }
 return 1;
}
int hex(char c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='F'?c-'A'+10:-1;}
bool matches(const Module& m,const sig::Entry& s){
 if(!m.contains(s.rva,128))return false;
 auto* d=reinterpret_cast<const uint8_t*>(m.base+s.rva);size_t n=0;const char* p=s.pattern;
 while(*p){if(*p==' '){++p;continue;}if(n>=128)return false;
  if(*p=='?'){++p;++n;continue;}
  int a=hex(p[0]),b=hex(p[1]);if(a<0||b<0||d[n]!=((a<<4)|b))return false;p+=2;++n;
 }return n==128;
}

using Draw=void(*)(P,P,P,P,P,P,P,P);
using Vert=void(*)(P,float,float,float,float,float);
using Immediate=void(*)(P,P,P);
using One=void(*)(P);
using Mesh=map3d::live::Mesh;
std::atomic<bool> active=false;
std::atomic<unsigned> inFlight=0;
std::atomic<uint64_t> gpuEpoch=0,submits=0,uploads=0;
P base=0;Hook hook=nullptr;Unhook unhook=nullptr;void* loaderHandle=nullptr;
void *origMap=nullptr,*origVert=nullptr,*origDraw=nullptr,*origImmediate=nullptr,*origLevel=nullptr;
std::mutex lifecycleMutex,gpuMutex;
struct Flight{Flight(){++inFlight;}~Flight(){--inFlight;}};
template<class F> F native(P rva){return reinterpret_cast<F>(base+rva);}
struct Scope{P renderer,context;std::shared_ptr<const Mesh> mesh;bool injected=false,busy=false;};
thread_local Scope* current=nullptr;
struct Scoped{Scope* prev;explicit Scoped(Scope* s):prev(current){current=s;}~Scoped(){current=prev;}};
struct Busy{Scope& s;explicit Busy(Scope& v):s(v){s.busy=true;}~Busy(){s.busy=false;}};
constexpr size_t batch=map3d::live::batchFaces;
void emit(P tess,const Mesh& mesh,size_t start){
 auto normal=native<void(*)(P,const float*,float)>(0xa1ef9e4);
 auto color=native<void(*)(P,const float*)>(0xa1edcd0);
 auto vertex=reinterpret_cast<Vert>(origVert);
 for(size_t i=start;i<std::min(start+batch,mesh.quads.size());++i){auto& q=mesh.quads[i];normal(tess,q.normal.data(),0.f);
  for(size_t k=0;k<4;++k){auto c=q.color;for(size_t j=0;j<3;++j)c[j]*=q.ao[k];color(tess,c.data());auto v=q.v[k];vertex(tess,v.x,v.y,v.z,v.u,v.v);}
 }
 const float white[4]={1,1,1,1};color(tess,white);
}
void report(const Mesh& m,const char* path){auto n=++submits;if(n==1||n%600==0)LOGI("Native %s voxel map submitted: captured=%u/16384 voxelFaces=%u fallbackFaces=%u lod=%u batches=%zu draws=%" PRIu64 " uploads=%" PRIu64,path,m.captured,m.voxelFaces,m.fallbackFaces,m.lod,(m.quads.size()+batch-1)/batch,n,uploads.load());}
void detourMap(P a,P b,P c,P d,P e,P f,P g,P h,P i,P j){
 Flight flight;P lr=reinterpret_cast<P>(__builtin_return_address(0))-base;
 bool frame=lr==frameReturn;Scope scope{a,b,{}};
 if(active.load()&&c==0&&f&&(frame||lr==0xaddcbd8||lr==0xaddccf4||lr==0xaddce2c)){
  auto mesh=map3d::native_live::capture(e,f,frame);if(frame&&mesh&&mesh->voxelFaces)scope.mesh=std::move(mesh);
 }
 Scoped guard(scope.mesh?&scope:nullptr);reinterpret_cast<Map>(origMap)(a,b,c,d,e,f,g,h,i,j);
}
void detourVert(P tess,float x,float y,float z,float u,float v){
 Flight flight;auto* s=current;P lr=reinterpret_cast<P>(__builtin_return_address(0))-base;
 if(active.load()&&s&&!s->busy){
  if(lr==0xa090010){Busy busy(*s);emit(tess,*s->mesh,0);s->injected=true;return;}
  if(s->injected&&(lr==0xa090034||lr==0xa090060||lr==0xa090084))return;
 }
 reinterpret_cast<Vert>(origVert)(tess,x,y,z,u,v);
}
void detourImmediate(P tess,P material,P texture){
 Flight flight;auto original=reinterpret_cast<Immediate>(origImmediate);auto* s=current;
 P lr=reinterpret_cast<P>(__builtin_return_address(0))-base;
 if(!active.load()||!s||!s->injected||s->busy||lr!=0xa090098){original(tess,material,texture);return;}
 Busy busy(*s);original(tess,material,texture);
 for(size_t i=batch;i<s->mesh->quads.size();i+=batch){native<One>(0xa1edc54)(tess);emit(tess,*s->mesh,i);original(tess,material,texture);}
 report(*s->mesh,"immediate");
}
struct NativeMesh{
 alignas(16) std::array<std::byte,0x260> bytes{};bool constructed=false;
 P ptr(){return reinterpret_cast<P>(bytes.data());}
 ~NativeMesh(){if(constructed)native<One>(0x117467fc)(ptr());}
 bool valid(){return constructed&&native<bool(*)(P)>(0x117471a0)(ptr());}
 bool build(P tess,const Mesh& mesh,size_t start){native<One>(0xa1edc54)(tess);emit(tess,mesh,start);
  map3d_mesh_end(reinterpret_cast<void*>(base+0xa1edc90),bytes.data(),reinterpret_cast<void*>(tess),reinterpret_cast<const char*>(base+0x212f3b9));constructed=true;return valid();}
};
struct GpuEntry{P renderer;std::thread::id thread;uint64_t revision;std::vector<std::unique_ptr<NativeMesh>> meshes;};
std::list<GpuEntry> gpu;
uint64_t seenEpoch=0;
void detourDraw(P a,P b,P c,P d,P e,P f,P g,P h){
 Flight flight;auto original=reinterpret_cast<Draw>(origDraw);auto* s=current;P lr=reinterpret_cast<P>(__builtin_return_address(0))-base;
 if(!active.load()||!s||s->busy||lr!=0xa09011c){original(a,b,c,d,e,f,g,h);return;}
 Busy busy(*s);
 try{
  std::lock_guard lock(gpuMutex);auto epoch=gpuEpoch.load();if(epoch!=seenEpoch){gpu.clear();seenEpoch=epoch;}
  auto thread=std::this_thread::get_id();auto it=std::find_if(gpu.begin(),gpu.end(),[&](auto& q){return q.renderer==s->renderer&&q.thread==thread&&q.revision==s->mesh->revision;});
  if(it!=gpu.end()&&!std::all_of(it->meshes.begin(),it->meshes.end(),[](auto& m){return m->valid();})){gpu.erase(it);it=gpu.end();}
  if(it==gpu.end()){
   auto tess=native<P(*)(P)>(0xa29ea48)(s->context);if(!tess){original(a,b,c,d,e,f,g,h);return;}
   GpuEntry entry{s->renderer,thread,s->mesh->revision,{}};entry.meshes.reserve((s->mesh->quads.size()+batch-1)/batch);
   for(size_t k=0;k<s->mesh->quads.size();k+=batch){auto m=std::make_unique<NativeMesh>();if(!m->build(tess,*s->mesh,k)){LOGW("Native mesh rejected; preserving vanilla foreground");original(a,b,c,d,e,f,g,h);return;}entry.meshes.push_back(std::move(m));}
   gpu.push_front(std::move(entry));it=gpu.begin();++uploads;
   while(gpu.size()>4)gpu.pop_back();
  }else{gpu.splice(gpu.begin(),gpu,it);it=gpu.begin();}
  for(auto& m:it->meshes)original(m->ptr(),b,c,d,e,f,g,h);
  report(*s->mesh,"buffered");
 }catch(...){original(a,b,c,d,e,f,g,h);}
}
void detourLevel(P a){Flight flight;if(active.load()){map3d::native_live::forgetLevel(a);++gpuEpoch;}reinterpret_cast<One>(origLevel)(a);}
struct Binding{P rva;void* detour;void** original;bool installed=false;};
Binding bindings[]={
 {0xa1edf54,reinterpret_cast<void*>(detourVert),&origVert},
 {0xa1f06d4,reinterpret_cast<void*>(detourImmediate),&origImmediate},
 {0x11747c8c,reinterpret_cast<void*>(detourDraw),&origDraw},
 {0xfc51bb4,reinterpret_cast<void*>(detourLevel),&origLevel},
 {mapRva,reinterpret_cast<void*>(detourMap),&origMap}};
bool remove(){active.store(false);if(inFlight.load()){LOGW("Native callbacks active; retry disable outside rendering");return false;}
 bool ok=true;for(size_t i=std::size(bindings);i>0;--i){auto& x=bindings[i-1];if(x.installed){if(unhook(reinterpret_cast<void*>(base+x.rva),x.detour))x.installed=false;else ok=false;}}
 if(!ok)return false;map3d::native_live::stop();{std::lock_guard lock(gpuMutex);gpu.clear();}return true;}
struct Engine{int state=0;}engine;
bool load(void* p,pl::mod::ModContext&){std::lock_guard lock(lifecycleMutex);auto& e=*static_cast<Engine*>(p);if(e.state!=0)return false;e.state=1;LOGI("3DItemFrameMap 1.4.0 live voxel renderer loaded");return true;}
bool enable(void* p,pl::mod::ModContext& context){
 std::lock_guard lock(lifecycleMutex);auto& e=*static_cast<Engine*>(p);if(e.state!=1)return false;for(auto& x:bindings)if(x.installed)return false;
 Module m;dl_iterate_phdr(findModule,&m);if(!m.base||!m.id){LOGW("Unsupported Minecraft build ID; no hook installed");return false;}
 for(auto& s:sig::entries)if(!matches(m,s)){LOGW("Signature mismatch: %s",s.name);return false;}base=m.base;
 hook=reinterpret_cast<Hook>(dlsym(RTLD_DEFAULT,"pl_hook"));unhook=reinterpret_cast<Unhook>(dlsym(RTLD_DEFAULT,"pl_unhook"));
 if(!hook||!unhook){if(!loaderHandle)loaderHandle=dlopen("libpreloader.so",RTLD_NOW|RTLD_NOLOAD);if(loaderHandle){hook=reinterpret_cast<Hook>(dlsym(loaderHandle,"pl_hook"));unhook=reinterpret_cast<Unhook>(dlsym(loaderHandle,"pl_unhook"));}}
 if(!hook||!unhook)return false;
 try{map3d::native_live::start(base);}catch(...){return false;}submits=0;uploads=0;
 for(auto& x:bindings){if(hook(reinterpret_cast<void*>(base+x.rva),x.detour,x.original,0)!=0){LOGW("Hook failed: RVA=%" PRIxPTR,x.rva);remove();return false;}x.installed=true;}
 e.state=2;active.store(true);if(!map3d::menu::registerSettings(context)){map3d::native_live::setDepth({map3d::depth::defaultY,true});map3d::native_live::setVisible(true);LOGW("Levi depth settings registration unavailable; retaining working renderer");}LOGI("%zu native fingerprints validated; %zu live voxel rendering hooks installed",std::size(sig::entries),std::size(bindings));return true;
}
bool disable(void* p,pl::mod::ModContext&){std::lock_guard lock(lifecycleMutex);if(!remove())return false;map3d::menu::unregisterSettings();static_cast<Engine*>(p)->state=1;return true;}
bool unload(void* p,pl::mod::ModContext&){std::lock_guard lock(lifecycleMutex);if(!remove())return false;map3d::menu::unregisterSettings();if(loaderHandle){dlclose(loaderHandle);loaderHandle=nullptr;}static_cast<Engine*>(p)->state=0;return true;}
pl::mod::ModRegistration registration{&engine,load,enable,disable,unload};
}
extern "C" __attribute__((visibility("default"))) pl::mod::ModRegistration* PLGetModRegistration(){return &registration;}
