#!/usr/bin/env python3
import hashlib,json,os,pathlib,struct,subprocess,sys,tempfile,zipfile
root=pathlib.Path(__file__).resolve().parent
out=pathlib.Path(sys.argv[1]).resolve();out.mkdir(parents=True,exist_ok=True)
m=json.loads((root/'manifest.json').read_text());name=m['name'];stem=f'{name}_{m["version"]}'
assert m['type']=='preload-native' and m['minecraft_versions']==['1.26.71*'] and m['entry']=='lib3DItemFrameMap.so'
ndk=pathlib.Path(os.environ['ANDROID_NDK_HOME']);strip=ndk/'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip'
with tempfile.TemporaryDirectory() as d:
 p=pathlib.Path(d)/m['entry'];p.write_bytes((root/'build-android'/m['entry']).read_bytes());subprocess.run([str(strip),'--strip-unneeded',str(p)],check=True);b=p.read_bytes()
assert b[:6]==b'\x7fELF\x02\x01' and struct.unpack_from('<HH',b,16)==(3,183)
so=out/f'{stem}_arm64.so';so.write_bytes(b)
pack=out/f'{stem}.levipack'
def write(z,path,data):
 zi=zipfile.ZipInfo(path,(2026,11,28,0,0,0));zi.compress_type=zipfile.ZIP_DEFLATED;zi.external_attr=(0o100644<<16);z.writestr(zi,data)
with zipfile.ZipFile(pack,'w') as z:
 z.writestr(zipfile.ZipInfo(name+'/'),b'');write(z,f'{name}/{m["entry"]}',b)
 for p in ('README.md','manifest.json'):write(z,f'{name}/{p}',(root/p).read_bytes())
with zipfile.ZipFile(pack) as z:
 assert z.testzip() is None and len(z.namelist())==len(set(z.namelist()))
 assert set(z.namelist())=={name+'/',name+'/'+m['entry'],name+'/README.md',name+'/manifest.json'}
 assert json.loads(z.read(f'{name}/manifest.json'))==m
 data=z.read(f'{name}/{m["entry"]}');assert data==so.read_bytes()
 with tempfile.TemporaryDirectory() as d:
  p=pathlib.Path(d)/m['entry'];p.write_bytes(data)
  symbols=subprocess.check_output(['readelf','--dyn-syms','-W',str(p)],text=True)
  found=[l for l in symbols.splitlines() if l.rstrip().endswith(' PLGetModRegistration') and 'FUNC' in l and 'GLOBAL DEFAULT' in l and ' UND ' not in l]
  assert len(found)==1
  header=subprocess.check_output(['readelf','-h','-lW','-d',str(p)],text=True)
  assert 'AArch64' in header and 'lib3DItemFrameMap.so' in header
  (root/'evidence/package-elf.txt').write_text(header+symbols)
  (root/'evidence/package-audit.txt').write_text('PASS: archive CRC, canonical root, manifest identity and exact compatibility filters, entry ELF64 AArch64 ET_DYN, one default-visible lifecycle entry, SONAME, external library byte equality.\n'+found[0]+'\nPackaged ELF SHA256: '+hashlib.sha256(data).hexdigest()+'\nNo Android device import or lifecycle execution was performed. Live voxel renderer replaces the foreground when captured terrain is ready; actual in-game rendering is not tested.\n')
src=out/f'{stem}_src.zip'
with zipfile.ZipFile(src,'w') as z:
 for p in sorted(root.rglob('*')):
  rel=p.relative_to(root)
  if p.is_file() and not rel.parts[0].startswith('build-') and rel.parts[0] not in ('dist','.git'):
   write(z,str(rel),p.read_bytes())
with zipfile.ZipFile(src) as z:assert z.testzip() is None
report=out/f'{stem}_audit.md';report.write_bytes((root/'evidence/continuation-audit.md').read_bytes())
checks=out/f'{stem}.sha256';checks.write_text(''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in (pack,so,src,report)))
print((root/'evidence/package-audit.txt').read_text());print(pack,so,src,report,checks,sep='\n')
