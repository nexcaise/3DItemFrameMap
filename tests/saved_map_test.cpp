#include "saved_map.hpp"
#include "voxel.hpp"
#include <array>
#include <cassert>
#include <bit>
#include <iostream>
#include <type_traits>
using namespace map3d;
int main(){
 std::array<std::byte,savedMapHeaderBytes> s{};
 auto write=[&]<class T>(size_t p,T v){auto u=std::bit_cast<std::make_unsigned_t<T>>(v);for(size_t i=0;i<sizeof(v);++i)s[p+i]=std::byte((u>>(8*i))&255);};
 write(0x8,int64_t{0x1234567891234567});write(0x10,int64_t{-1});write(0x1c,int32_t{-101});write(0x24,int32_t{-17});write(0x28,int32_t{2});write(0x2c,uint8_t{4});write(0x19,uint8_t{1});
 auto d=decodeSavedMap(s);assert(d&&d->id==0x1234567891234567&&d->parentId==-1&&d->centerX==-101&&d->centerZ==-17&&d->dimension==2&&d->scale==4&&d->previewIncomplete);
 MapKey k{"test",d->dimension,d->id,d->centerX,d->centerZ,d->scale};auto b=bounds(k);assert(b.x0==-1120&&b.z0==-1040&&b.x1==928&&b.z1==1008);
 s[0x2c]=std::byte{5};assert(!decodeSavedMap(s));s[0x2c]=std::byte{0};s[0x19]=std::byte{2};assert(!decodeSavedMap(s));s[0x19]=std::byte{0};assert(decodeSavedMap(s));assert(!decodeSavedMap(std::span<const std::byte>(s).first(4)));
 std::cout<<"PASS: metadata offsets, 64-bit map ID, negative coordinates, map preview bounds, dimension, scale, flag and truncated-input rejection\n";
}
