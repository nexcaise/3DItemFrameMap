#pragma once
// Subset of the published preloader-android Mod.hpp / ModMenu.hpp API.
// ABI checked against supplied libpreloader.so (see evidence/menu-abi.md).
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include <jni.h>
namespace pl::log {class Logger;}
namespace pl::mod {
struct ModInfo {
 std::string id,displayName,author,version;
 std::filesystem::path entryPath;
 std::string entryFileName;
 std::filesystem::path libraryPath,iconPath,manifestPath,modRootPath;
};
class ModContext {
public:
 const std::string& id() const noexcept {return mInfo.id;}
 std::filesystem::path configDir() const {return mInfo.modRootPath/"config";}
private:
 JavaVM* mJavaVm{}; ModInfo mInfo; pl::log::Logger* mLogger{};
};
static_assert(sizeof(std::string)==24 && sizeof(std::filesystem::path)==24);
static_assert(sizeof(ModInfo)==0xf0 && offsetof(ModInfo,modRootPath)==0xd8 && sizeof(ModContext)==0x100);
}
namespace pl::modmenu {
enum class ConfigType {Toggle,SliderInt,SliderFloat,Radio,Color,Keybind,Text,Button};
struct ConfigEntry {
 std::string key,displayName;ConfigType type{};
 std::string defaultValue,minValue,maxValue,dependsOn;
};
struct ModuleInfo {
 std::string moduleId,displayName,description,modId;
 bool defaultEnabled{},hideInHudEditor{};
 std::vector<ConfigEntry> configs;
 std::function<void(std::string_view,bool)> onToggle;
 std::function<void(std::string_view,std::string_view,std::string_view)> onConfigChanged;
 std::function<void(std::string_view,std::string_view,bool)> onKeybind;
};
static_assert(sizeof(ConfigEntry)==0x98 && offsetof(ConfigEntry,type)==0x30);
static_assert(sizeof(ModuleInfo)==0x110);
// Offsets of std::function fields are not standard-layout; size and offsets were
// independently confirmed using Clang's record layout and binary disassembly.
}
