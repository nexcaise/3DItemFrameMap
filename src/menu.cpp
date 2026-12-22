#include "menu.hpp"
#include "preloader_menu_abi.hpp"
#include "native_live.hpp"
#include "depth_settings.hpp"
#include "preloader_reset_signature.hpp"
#include <android/log.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <link.h>
#include <mutex>
#include <unistd.h>
namespace map3d::menu {
namespace {
using namespace pl::modmenu;
using Register=bool(*)(const ModuleInfo&);
using Unregister=void(*)(std::string_view);
using SetConfig=void(*)(const char*,const char*,const char*);
constexpr char tag[]="3DItemFrameMap";
constexpr std::array<unsigned char,20> loaderID={0x08,0x2a,0x08,0xc0,0x6a,0x6f,0x12,0xc4,0xc4,0x46,0xa6,0x7c,0xf6,0xd7,0x97,0x40,0xa1,0x05,0x54,0x04};
// Setter dispatches a nested callback synchronously after releasing the loader mutex.
std::recursive_mutex lock;
std::atomic<bool> accepting=false;
std::filesystem::path settingsPath;
std::string moduleID;
depth::Settings settings;
void* handle=nullptr;
Unregister unregisterFn=nullptr;
SetConfig setConfigFn=nullptr;
struct LoaderMatch {bool id=false; uintptr_t setter=0;};
bool registered=false;
int findLoader(dl_phdr_info* info,size_t,void* out){
 std::string_view name=info->dlpi_name?info->dlpi_name:"";
 auto slash=name.find_last_of('/');if(name.substr(slash==name.npos?0:slash+1)!="libpreloader.so")return 0;
 for(size_t j=0;j<info->dlpi_phnum;++j){auto& p=info->dlpi_phdr[j];if(p.p_type!=PT_NOTE)continue;
  auto* data=reinterpret_cast<const unsigned char*>(info->dlpi_addr+p.p_vaddr);size_t off=0,n=p.p_filesz;
  while(off+12<=n){uint32_t a,b,t;std::memcpy(&a,data+off,4);std::memcpy(&b,data+off+4,4);std::memcpy(&t,data+off+8,4);off+=12;
   size_t na=(size_t(a)+3)&~size_t(3),nb=(size_t(b)+3)&~size_t(3);if(na>n-off||nb>n-off-na)break;
   if(a==4&&b==loaderID.size()&&t==3&&std::memcmp(data+off,"GNU",4)==0&&std::memcmp(data+off+na,loaderID.data(),b)==0)static_cast<LoaderMatch*>(out)->id=true;
   off+=na+nb;
  }
 }
 auto& match=*static_cast<LoaderMatch*>(out);
 if(match.id)for(size_t j=0;j<info->dlpi_phnum;++j){const auto& p=info->dlpi_phdr[j];
  if(p.p_type==PT_LOAD&&(p.p_flags&PF_X)&&detail::setterRva>=p.p_vaddr&&detail::setterRva-p.p_vaddr<=p.p_filesz&&p.p_filesz-(detail::setterRva-p.p_vaddr)>=128){
   auto address=info->dlpi_addr+detail::setterRva;
   if(detail::matchesSetter(reinterpret_cast<const unsigned char*>(address)))match.setter=address;
  }
 }
 return 1;
}
depth::Settings readSettings(){
 std::ifstream f(settingsPath);std::string y,mode;depth::Settings s;
 if(std::getline(f,y)&&std::getline(f,mode)){if(auto parsed=depth::parseY(y);parsed&&(mode=="0"||mode=="1")){s.startY=*parsed;s.automatic=mode=="1";}}
 return s;
}
bool persist() noexcept {
 try{
  std::error_code ec;std::filesystem::create_directories(settingsPath.parent_path(),ec);if(ec)return false;
  auto temp=settingsPath;temp+=".tmp";std::string content=std::to_string(settings.startY)+"\n"+(settings.automatic?"1\n":"0\n");
  int fd=open(temp.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);if(fd<0)return false;
  size_t sent=0;bool ok=true;while(sent<content.size()){auto count=write(fd,content.data()+sent,content.size()-sent);if(count<0&&errno==EINTR)continue;if(count<=0){ok=false;break;}sent+=size_t(count);}
  if(ok&&fsync(fd)!=0)ok=false;
  if(close(fd)!=0)ok=false;
  if(ok&&rename(temp.c_str(),settingsPath.c_str())==0)return true;
  unlink(temp.c_str());return false;
 }catch(...){return false;}
}
void changed(std::string_view module,std::string_view key,std::string_view value) noexcept {
 try{
  std::lock_guard guard(lock);if(!accepting.load()||module!=moduleID)return;
  if(key=="reset_start_y"){
   // Reset only the slider, not the user's automatic-depth preference or visibility.
   // The native setter updates its config record and calls this handler with start_y.
   if(!setConfigFn)return;
   const auto target=std::to_string(depth::defaultY);
   setConfigFn(moduleID.c_str(),"start_y",target.c_str());
   __android_log_print(ANDROID_LOG_INFO,tag,"Reset Start from Y to %d",settings.startY);
   return;
  }
  auto next=settings;
  if(key=="start_y"){auto y=depth::parseY(value);if(!y)return;next.startY=*y;}
  else if(key=="automatic_depth"){if(value=="true"||value=="1")next.automatic=true;else if(value=="false"||value=="0")next.automatic=false;else return;}
  else return;
  if(next==settings)return;
  settings=next;native_live::setDepth(settings);
  if(!persist())__android_log_print(ANDROID_LOG_WARN,tag,"Depth applied but settings could not be saved");
  __android_log_print(ANDROID_LOG_INFO,tag,"Start from Y: %d (automatic=%d)",settings.startY,int(settings.automatic));
 }catch(...){__android_log_print(ANDROID_LOG_WARN,tag,"Depth setting callback failed");}
}
void toggled(std::string_view module,bool enabled) noexcept {
 std::lock_guard guard(lock);if(accepting.load()&&module==moduleID)native_live::setVisible(enabled);
}
}
bool registerSettings(pl::mod::ModContext& context) noexcept {
 try{
  if(registered)return true;
  LoaderMatch loader;dl_iterate_phdr(findLoader,&loader);if(!loader.id){__android_log_print(ANDROID_LOG_WARN,tag,"Unverified preloader ABI; preserving live renderer without settings module");return false;}
  handle=dlopen("libpreloader.so",RTLD_NOW|RTLD_NOLOAD);if(!handle)return false;
  auto reg=reinterpret_cast<Register>(dlsym(handle,"_ZN2pl7modmenu14registerModuleERKNS0_10ModuleInfoE"));
  unregisterFn=reinterpret_cast<Unregister>(dlsym(handle,"_ZN2pl7modmenu16unregisterModuleENSt6__ndk117basic_string_viewIcNS1_11char_traitsIcEEEE"));
  if(!reg||!unregisterFn){unregisterSettings();return false;}
  setConfigFn=reinterpret_cast<SetConfig>(loader.setter);
  ModuleInfo info;
  {std::lock_guard guard(lock);
   const auto owner=context.id();if(owner.empty()){dlclose(handle);handle=nullptr;unregisterFn=nullptr;setConfigFn=nullptr;return false;}
   settingsPath=context.configDir()/"terrain-depth.txt";settings=readSettings();native_live::setDepth(settings);native_live::setVisible(true);
   moduleID=owner+".terrain";info.moduleId=moduleID;info.modId=owner;info.displayName="3D Item Frame Map";
   info.description="Set the lowest world Y included in the miniature map. Automatic depth restores v1.2.0 behavior.";
   info.defaultEnabled=true;info.hideInHudEditor=true;
   info.configs.push_back({"start_y","Start from Y",ConfigType::SliderInt,std::to_string(settings.startY),std::to_string(depth::minimum),std::to_string(depth::maximum),""});
   if(setConfigFn)info.configs.push_back({"reset_start_y","Reset to Default (Y: 60)",ConfigType::Button,"","","",""});
   else __android_log_print(ANDROID_LOG_WARN,tag,"Reset setter fingerprint unavailable; preserving slider");
   info.configs.push_back({"automatic_depth","Automatic depth (v1.2.0)",ConfigType::Toggle,settings.automatic?"true":"false","","",""});
   info.onConfigChanged=changed;info.onToggle=toggled;accepting.store(true);
  }
  __android_log_print(ANDROID_LOG_INFO,tag,"Registering Levi Mod Menu V2: owner=%s module=%s",info.modId.c_str(),info.moduleId.c_str());
  if(!reg(info)){unregisterSettings();return false;}
  registered=true;
  __android_log_print(ANDROID_LOG_INFO,tag,"Levi Mod Menu V2 registered: Start from Y [%d,%d], value=%d",depth::minimum,depth::maximum,depth::parseY(info.configs[0].defaultValue).value_or(depth::defaultY));return true;
 }catch(...){unregisterSettings();return false;}
}
void unregisterSettings() noexcept {
 {std::lock_guard guard(lock);accepting.store(false);}
 // Never hold our settings lock across an SDK call, which may dispatch callbacks.
 if(registered&&unregisterFn){unregisterFn(moduleID);registered=false;}
 {std::lock_guard guard(lock);moduleID.clear();settingsPath.clear();}
 unregisterFn=nullptr;setConfigFn=nullptr;if(handle){dlclose(handle);handle=nullptr;}
}
}
