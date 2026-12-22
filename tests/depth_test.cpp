#include "depth_settings.hpp"
#include "live_mesh.hpp"
#include "preloader_reset_signature.hpp"
#include <array>
#include <cassert>
#include <cmath>
#include <iostream>
using namespace map3d;
int main(){
 using depth::Settings;
 // Reset uses the same parser and clipping path as a normal slider change.
 for(int y:{-64,0,256})for(bool automatic:{false,true}){
  Settings current{y,automatic};current.startY=*depth::parseY(std::to_string(depth::defaultY));
  assert(current.startY==60&&current.automatic==automatic);
  assert(depth::effective(current,-64,320,70)==(automatic?70:60));
 }
 std::array<unsigned char,128> bytes{};
 auto hex=[](char c){return c<='9'?c-'0':c-'A'+10;};size_t n=0;
 auto pattern=menu::detail::setterPattern;
 for(size_t i=0;i<pattern.size();){if(pattern[i]==' '){++i;continue;}if(pattern[i]=='?'){bytes[n++]=0xff;++i;continue;}bytes[n++]=static_cast<unsigned char>((hex(pattern[i])<<4)|hex(pattern[i+1]));i+=2;}
 assert(n==128&&menu::detail::matchesSetter(bytes.data()));bytes[0]^=1;assert(!menu::detail::matchesSetter(bytes.data()));

 for(int y:{-64,0,60,256}){auto val=depth::parseY(std::to_string(y));assert(val&&*val==y);}
 for(auto v:{"","-65","257","60.0","60oops"," 60","9999999999999999999999"})assert(!depth::parseY(v));
 assert(depth::effective({-64,false},0,128,75)==0);
 assert(depth::effective({256,false},0,128,75)==127);
 assert(depth::effective({60,true},-64,320,70)==70);
 assert(depth::effective({60,false},-64,320,70)==60);
 live::Snapshot s;s.pixels.fill(0xffdddddd);s.scale=0;s.heightScale=.55f;
 auto col=std::make_shared<live::Column>(live::Column{-64,320,{{-64,-30,0xff777777,7,false},{-30,58,0xffaaaaaa,10,false},{58,65,0xff22aa22,15,false}}});
 s.cols[0]=col;s.cols[1]=col;
 uint32_t prevFaces=0;float prevHeight=0;
 for(int cut:{60,0,-64}){
  s.baseY=cut;++s.revision;auto m=live::build(s);assert(m&&m->revision==s.revision&&m->captured==2&&m->voxelFaces>0);
  float height=0;for(const auto& q:m->quads)if(!q.fallback)for(const auto& v:q.v){assert(v.z<=-.0099f);height=std::max(height,-v.z-.01f);}
  assert(std::abs(height-(65-cut)*.55f)<.001f);assert(height>prevHeight&&m->voxelFaces>=prevFaces);prevHeight=height;prevFaces=m->voxelFaces;
  std::cout<<"Start from Y: "<<cut<<" -> height="<<height<<" native map units, faces="<<m->voxelFaces<<'\n';
 }
 s.baseY=65;assert(!live::build(s)); // no invented geometry when the cut is above terrain
 assert(col==s.cols[0]&&col->solid.size()==3); // original snapshot retained
 std::cout<<"Depth parser, dimension clamping, adaptive mode, exact cuts, geometry and cached source retention PASS\n";
}
