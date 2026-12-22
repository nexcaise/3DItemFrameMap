#!/usr/bin/env python3
"""Independent ELF signature, unwind entry and RTTI evidence, no third-party dependencies."""
import argparse, bisect, hashlib, json, mmap, re, struct
from pathlib import Path

def main():
 p=argparse.ArgumentParser();p.add_argument('elf',type=Path);p.add_argument('--signatures',type=Path,default=Path(__file__).resolve().parents[1]/'evidence/original_signatures.hpp');a=p.parse_args()
 with a.elf.open('rb') as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as m:
  assert m[:6]==b'\x7fELF\x02\x01' and struct.unpack_from('<H',m,18)[0]==183
  shoff=struct.unpack_from('<Q',m,40)[0];shsize,shnum,shstr=struct.unpack_from('<HHH',m,58)
  sections=[struct.unpack_from('<IIQQQQIIQQ',m,shoff+i*shsize) for i in range(shnum)]
  names=sections[shstr][4];sec={m[names+s[0]:m.find(b'\0',names+s[0])].decode():s for s in sections}
  phoff=struct.unpack_from('<Q',m,32)[0];phsize,phnum=struct.unpack_from('<HH',m,54)
  loads=[struct.unpack_from('<IIQQQQQQ',m,phoff+i*phsize) for i in range(phnum)];loads=[x for x in loads if x[0]==1]
  def vaoff(v):
   for _,fl,off,va,_,fs,_,_ in loads:
    if va<=v<va+fs:return off+v-va
   raise ValueError(hex(v))
  _,_,_,ehva,ehoff,ehsize,*_=sec['.eh_frame_hdr']
  assert m[ehoff:ehoff+4]==bytes([1,0x1b,3,0x3b]);n=struct.unpack_from('<I',m,ehoff+8)[0];assert 12+8*n<=ehsize
  starts=[ehva+struct.unpack_from('<i',m,ehoff+12+8*i)[0] for i in range(n)]
  entries=re.findall(r'\{"([^"]+)",\s*(0x[0-9A-Fa-f]+),\s*"([^"]+)"\}',a.signatures.read_text())
  def matches(pattern):
   t=[None if b=='?' else int(b,16) for b in pattern.split()];fixed=[(i,v) for i,v in enumerate(t) if v is not None]
   groups=list(re.finditer(r'(?:[0-9A-Fa-f]{2} )+',''.join('?? ' if x is None else f'{x:02X} ' for x in t)));g=max(groups,key=lambda x:len(x.group()));anchor=bytes.fromhex(g.group());offset=g.start()//3;hits=[]
   # Search both executable PT_LOAD segments, including alignment and range checks.
   for _,flags,off,va,_,fs,_,_ in loads:
    if not flags&1:continue
    pos=off
    while True:
     pos=m.find(anchor,pos,off+fs)
     if pos<0:break
     q=pos-offset;pos+=1;v=va+q-off
     if q>=off and q+len(t)<=off+fs and v%4==0 and all(m[q+i]==b for i,b in fixed):hits.append(v)
   return hits,len(t),len(fixed)
  result={'sha256':hashlib.sha256(m).hexdigest(),'build_id':m[sec['.note.gnu.build-id'][4]+16:sec['.note.gnu.build-id'][4]+36].hex(),'signature_results':[],'rtti':{}}
  for name,addr,pattern in entries:
   va=int(addr,16);hits,size,fixed=matches(pattern);i=bisect.bisect_left(starts,va);start=i<len(starts) and starts[i]==va
   next_start=starts[i+1] if start and i+1<len(starts) else None
   # Parse exact FDE extent: .eh_frame FDEs here use DW_EH_PE_pcrel|sdata4.
   fde=ehva+struct.unpack_from('<i',m,ehoff+16+8*i)[0] if start else None
   exact=None
   if fde is not None:
    fo=vaoff(fde);length,cie,relative,extent=struct.unpack_from('<IIiI',m,fo)
    if length>=12 and cie and fde+8+relative==va:exact=extent
   result['signature_results'].append({'label':name,'rva':addr,'bytes':size,'fixed_bytes':fixed,'matches':[hex(x) for x in hits],'unwind_start':start,'fde_extent_bytes':exact,'next_unwind_start':hex(next_start) if next_start else None,'pattern_crosses_function':size>exact if exact is not None else None})
   assert hits==[va] and start,(name,hits,start)
  # Relocations for exact RTTI names. RTTI type names are not evidence of a method ABI.
  labels=['ItemFrameRenderer','MapRenderer','StructureVolumeRenderer','BlockTessellator','BlockSource','LevelRendererCamera','RenderChunkBuilder','RenderChunkGeometry','TextureAtlas','MapItem','ClientLevel','Dimension','Level','MatrixStack','ScreenContext','Tessellator']
  ro=sec['.rodata'];names_addr={}
  for name in labels:
   token=f'{len(name)}{name}'.encode()+b'\0';pos=ro[4];found=[]
   while True:
    pos=m.find(token,pos,ro[4]+ro[5]);
    if pos<0:break
    if pos==ro[4] or m[pos-1]==0:found.append(ro[3]+pos-ro[4])
    pos+=1
   names_addr[name]=found
  targets={v for a in names_addr.values() for v in a};rela=sec['.rela.dyn'];rel={};reverse={}
  for pos in range(rela[4],rela[4]+rela[5],24):
   loc,info,add=struct.unpack_from('<QQq',m,pos)
   if info==1027:
    rel[loc]=add
    if add in targets:reverse.setdefault(add,[]).append(loc-8)
  typeinfos={x for a in reverse.values() for x in a};refs={}
  for loc,add in rel.items():
   if add in typeinfos:refs.setdefault(add,[]).append(loc)
  text=sec['.text'];textlo,texthi=text[3],text[3]+text[5]
  for name,addresses in names_addr.items():
   data=[]
   for addr in addresses:
    for ti in reverse.get(addr,[]):
     for ref in refs.get(ti,[]):
      # Check offset-to-top is zero and first slot is a text target.
      try: top=struct.unpack_from('<q',m,vaoff(ref-8))[0]
      except ValueError:continue
      ap=ref+8
      if top!=0 or not textlo<=rel.get(ap,0)<texthi:continue
      slots=[]
      for j in range(256):
       v=rel.get(ap+j*8,0)
       if not textlo<=v<texthi:break
       slots.append({'slot':j,'rva':hex(v)})
      data.append({'typeinfo':hex(ti),'primary_address_point':hex(ap),'contiguous_text_slots':slots})
   result['rtti'][name]={'name_strings':[hex(x) for x in addresses],'candidate_primary_vtables':data}
  print(json.dumps(result,indent=2))
if __name__=='__main__':main()
