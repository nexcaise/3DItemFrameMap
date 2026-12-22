#pragma once
#include <cstdint>
#include <string_view>
namespace map3d::menu::detail {
inline constexpr uintptr_t setterRva=0x733A4;
inline constexpr std::string_view setterPattern="FF C3 03 D1 FD 7B 09 A9 FB 53 00 F9 FA 67 0B A9 F8 5F 0C A9 F6 57 0D A9 F4 4F 0E A9 FD 43 02 91 59 D0 3B D5 28 17 40 F9 A8 83 1F F8 ? ? ? B4 F3 03 01 AA ? ? ? B4 ? ? ? ? 08 D1 28 91 5F 00 00 F1 F4 03 00 AA 15 01 82 9A FF 23 00 F9 1F 20 03 D5 ? ? ? ? ? ? ? ? 1F 20 03 D5 ? ? ? ? 16 61 40 A9 DF 02 18 EB ? ? ? 54 E0 03 14 AA ? ? ? ? F7 03 00 AA D6 82 02 91";
inline bool matchesSetter(const unsigned char* bytes) noexcept {
 auto hex=[](char c){return c<='9'?c-'0':c-'A'+10;};
 size_t n=0;
 for(size_t i=0;i<setterPattern.size();){
  if(setterPattern[i]==' '){++i;continue;}
  if(setterPattern[i]=='?'){++i;++n;continue;}
  if(bytes[n++]!=((hex(setterPattern[i])<<4)|hex(setterPattern[i+1])))return false;
  i+=2;
 }
 return n==128;
}
}
