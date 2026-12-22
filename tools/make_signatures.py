#!/usr/bin/env python3
import mmap,struct,sys,re,json
from pathlib import Path
items={'RenderStage_render':0xac18de8,'ItemFrameRenderer_render':0xab6f4e8,'MapRenderer_drawSavedMap':0xaad0c90,'Mesh_draw':0x117af1fc,'Tessellator_vertexUV':0xac2b23c,'Context_tessellator':0xae1842c,'Tessellator_begin':0xac2af3c,'Tessellator_color':0xac2afb8,'Tessellator_normal':0xac2cccc,'Tessellator_end':0xac2af78,'Mesh_destroy':0x117abb18,'Mesh_valid':0x117ae704,'SavedMap_colors':0x111aaacc,'MapRenderer_meshInit':0xaad1f4c,'SavedMap_deserializeFields':0x111a6e50,'SavedMap_serialize':0x111a7774,'MapItem_scheduleMapChunkRendering':0x10783624,'MapPreview_worker_inferred':0x1078c3dc}
items.update({'Tessellator_drawImmediate':0xac2d9bc,'BlockSource_getBlock':0x10371e7c,'BlockSource_getLevel':0x1036f760,'BlockSource_getDimensionId':0x1036f778,'BlockSource_minY':0x103740dc,'BlockSource_maxY':0x103740d4,'BlockSource_chunkSource':0x1036ef70,'ChunkSource_pinReadyChunk':0x10bed548,'LevelChunk_getBlock':0x10babf2c,'Block_mapColor':0x109f5778,'Block_material':0x109f4e90,'Material_isLiquid':0x111ca3a8,'LevelChunk_brightness':0x10badbbc,'Level_destroy':0x10b0b2a8,'MapItem_sampleMapData':0x107807fc,'LevelChunk_heightHint':0x10bad9f8,'LevelChunk_heightCache':0x10bbcda4})
with open(sys.argv[1],'rb') as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as b:
    out=['#pragma once','#include <cstdint>','namespace sig {','struct Entry { const char* name; uintptr_t rva; const char* pattern; };','inline constexpr Entry entries[] = {']; report=[]
    for name,a in items.items():
        n=128; tokens=[]
        for i in range(a,a+n,4):
            w=struct.unpack_from('<I',b,i)[0]; p=list(b[i:i+4]);
            # Mask PC-relative immediates, retaining opcode where possible.
            if w&0x7c000000==0x14000000: p[:3]=[None]*3; p[3]=None
            elif w&0x1f000000==0x10000000: p[:]=[None]*4
            elif w&0xff000010==0x54000000 or w&0x7e000000 in (0x34000000,0x36000000) or w&0x3b000000==0x18000000: p[:3]=[None]*3
            tokens.extend(p)
        fixed=[(m.start()//3,m.group().strip()) for m in re.finditer(r'(?:[0-9A-F]{2} )+', ''.join('?? ' if t is None else f'{t:02X} ' for t in tokens))]; off,anchor=max(fixed,key=lambda q:len(q[1])); anchor=bytes.fromhex(anchor)
        hits=[]; pos=0
        while True:
            pos=b.find(anchor,pos,0x13687520)
            if pos<0:break
            q=pos-off;pos+=1
            if q>=0 and q%4==0 and q+n<=0x13687520 and all(t is None or b[q+i]==t for i,t in enumerate(tokens)):hits.append(q)
        assert hits==[a],(name,hits)
        out.append(f'    {{"{name}", 0x{a:X}, "'+ ' '.join('?' if t is None else f'{t:02X}' for t in tokens)+'"},');report.append({'name':name,'rva':hex(a),'bytes':n,'matches':len(hits)})
    out+=['};','}'];Path('src/signatures.hpp').write_text('\n'.join(out)+'\n');Path('evidence/binary_verification.json').write_text(json.dumps(report,indent=2)+'\n'); print(json.dumps(report))
