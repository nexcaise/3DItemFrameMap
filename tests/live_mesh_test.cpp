#include "live_mesh.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <chrono>
using namespace map3d::live;
std::shared_ptr<const Column> c(std::initializer_list<Run> runs){return std::make_shared<Column>(Column{-64,320,runs});}
int main(){
 Snapshot s;s.baseY=0;s.pixels.fill(0xffbbaacc);s.revision=42;
 assert(!build(s));assert(floorDiv16(-1)==-1&&floorDiv16(-16)==-1&&floorDiv16(-17)==-2);auto o=origin(-384,-512,0);assert(o.x==-448&&o.z==-576);
 s.cols[0]=c({{0,5,0xff00bb00,15,false}});s.cols[1]=s.cols[0];auto m=build(s);assert(m&&m->voxelFaces==8&&m->captured==2&&m->fallbackFaces==2);
 for(auto& q:m->quads){auto a=q.v[0],b=q.v[1],d=q.v[2];float x=(b.y-a.y)*(d.z-a.z)-(b.z-a.z)*(d.y-a.y),y=(b.z-a.z)*(d.x-a.x)-(b.x-a.x)*(d.z-a.z),z=(b.x-a.x)*(d.y-a.y)-(b.y-a.y)*(d.x-a.x);assert(x*q.normal[0]+y*q.normal[1]+z*q.normal[2]>0);}
 s.cols[1]=c({{0,10,0xff00bb00,15,false}});m=build(s);assert(m);float minZ=0;for(auto& q:m->quads)for(auto& v:q.v)minZ=std::min(minZ,v.z);assert(std::abs(minZ+5.51f)<.001f);s.pixels.fill(0xff112233);auto dark=build(s);assert(dark&&dark->quads.size()==m->quads.size());for(size_t i=0;i<m->quads.size();++i)for(size_t j=0;j<4;++j)assert(m->quads[i].v[j].z==dark->quads[i].v[j].z);
 s.cols[0]=c({{0,2,0xff123456,15,false},{4,5,0xff123456,15,false}});assert(!solidAt(*s.cols[0],3)&&solidAt(*s.cols[0],4));m=build(s);bool bottom=false;for(auto& q:m->quads)if(q.normal[2]==1&&q.v[0].z<-2)bottom=true;assert(bottom);
 s.cols[0]=c({{0,5,0xffff0000,15,true}});s.cols[1]=s.cols[0];m=build(s);assert(m&&m->liquidFaces==8);assert(!build(s,1));
 for(auto& col:s.cols){col=c({{0,5,0xff886644,15,false}});}
 auto start=std::chrono::steady_clock::now();m=build(s);auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();assert(m&&m->captured==16384&&m->voxelFaces==16896&&m->fallbackFaces==0);auto low=build(s,5000);assert(low&&low->lod>1&&low->quads.size()<=5000);std::cout<<"Live voxel mesh tests PASS; complete 128x128 fixture "<<m->quads.size()<<" quads, "<<ms<<" ms CPU.\n";
}
