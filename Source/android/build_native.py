"""Compile the catherinefullbody unit list for Android arm64 and link libmain.so (loaded by SDL's Android activity).

Paths: CATHERINE_ANDROID_WORK (default Build/android: objects, SDL2/FFmpeg installs, out/) and ANDROID_TOOLCHAINS
(default ~/toolchains: android-ndk-r27c, sse2neon, libucontext, Vulkan-Headers). See Source/android/README.md."""
import sys,json,subprocess,os,shlex
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
HERE=Path(__file__).resolve().parent
R=Path(os.environ.get('CATHERINE_SRC',HERE.parents[1]))
sys.path.insert(0,str(R)); sys.dont_write_bytecode=True
from Source.tools import build_linux as bl
P=Path(os.environ.get('CATHERINE_ANDROID_WORK',R/'Build/android')); T=Path(os.environ.get('ANDROID_TOOLCHAINS',Path.home()/'toolchains')); NDK=T/'android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin'
FF=P/'ffmpeg/install'; SDL=P/'sdl2-install'
M=json.loads((R/'Source/build-manifest.json').read_text())
# The CPU-dispatch units hold x86 AVX2 kernels; Android builds the 'compatible' profile (SSE paths via sse2neon).
EXCLUDED={Path(u['object'].replace('\\','/')).stem for u in M['units'] if u.get('cpu_dispatch_role')}
M['units']=[u for u in M['units'] if not u.get('cpu_dispatch_role')]
P.mkdir(parents=True,exist_ok=True); obj=P/'obj-android'; (obj/'vfs').mkdir(parents=True,exist_ok=True); logs=P/'build-logs'; logs.mkdir(exist_ok=True)
inc=obj/'include'/bl.WINDOWS_ROOT; inc.mkdir(parents=True,exist_ok=True)
if not (inc/'Source').is_symlink(): (inc/'Source').symlink_to(R/'Source')
nl=obj/'include'/bl.NATIVE_VIRTUAL_ROOT.rstrip('/'); nl.parent.mkdir(parents=True,exist_ok=True)
if not nl.is_symlink(): nl.symlink_to(R/'Source/native-renderer')
ov=bl.make_overlays(R,M,obj/'vfs')
cc=(str(NDK/'clang'),str(NDK/'clang++'))
extra=['--target=aarch64-linux-android29','-march=armv8.2-a+crc+crypto','-DCATHERINE_ANDROID','-DCATHERINE_COMPAT_CPU=1','-fPIC',
       f'-I{HERE}/shim',f'-I{T}/sse2neon',f'-I{SDL}/include',f'-I{FF}/include']
jobs=int(os.environ.get('JOBS','4'))
def one(u):
    env=dict(os.environ,PKG_CONFIG_LIBDIR=str(FF/'lib/pkgconfig'))
    c,o=bl.native_command(u,R,obj,ov,cc,str(T/'Vulkan-Headers/include'),env)
    # Float parity with the Windows release, the port's reference build: units it compiles without FMA (no
    # -march=x86-64-v3 in their recipe, e.g. native-motion's block timing) never fuse a*b+c. arm64 always has FMA and
    # clang fuses by default, so those units are built unfused here too.
    r=u['command']; fma=('-march=x86-64-v3' in r or '-mfma' in r) and '-mno-fma' not in r
    c=[x for x in c if x not in('-march=x86-64-v3','-march=x86-64-v2','-flto=thin','-mavx','-mavx2','-mno-avx2','-mno-fma','-mfma')]
    if not fma: c.append('-ffp-contract=off')
    c=[x for x in c if not x.startswith('-I/usr')]
    c[1:1]=extra
    cmd=shlex.join(c)
    stamp=o.with_suffix('.cmd')
    dep=o.with_suffix('.d')
    if o.exists() and stamp.exists() and stamp.read_text()==cmd and dep.exists():
        files=shlex.split(dep.read_text().replace('\\\n',' ').partition(':')[2])
        mt=o.stat().st_mtime
        if all(os.path.exists(f) and os.path.getmtime(f)<=mt for f in files): return None
    c=c+['-MMD','-MF',str(dep),'-MT','unit']
    p=subprocess.run(c,cwd=R,capture_output=True,text=True,errors='replace')
    if p.returncode:
        (logs/f"{u['id']:03d}.log").write_text(cmd+'\n'+p.stderr); o.unlink(missing_ok=True)
        return {'id':u['id'],'source':u['source'][len(bl.WINDOWS_ROOT):],'first':[l for l in p.stderr.splitlines() if 'error' in l][:3]}
    stamp.write_text(cmd)
done=0
with ThreadPoolExecutor(jobs) as ex:
    fails=[]
    for r in ex.map(one,M['units']):
        done+=1
        if r: fails.append(r)
        if done%20==0: print('compiled',done,'/',len(M['units']),'failed',len(fails),flush=True)
json.dump(fails,open(P/'build-failures.json','w'),indent=1)
if fails: sys.exit(f'{len(fails)} units failed; see {P}/build-failures.json')
# Link: object order follows the Windows response file.
objs=[]
for line in (R/'Build/Catherine.rsp').read_text().splitlines():
    a=line.strip().strip('"')
    if a.endswith('.obj') and Path(a.replace('\\','/')).stem not in EXCLUDED: objs.append(str(obj/(Path(a).stem+'.o')))
stub=obj/'android_stubs.o'
subprocess.run([cc[0],*extra[:2],'-fPIC','-c',str(HERE/'native/android_stubs.c'),'-o',str(stub)],check=True)
crash=obj/'android_crashlog.o'; subprocess.run([cc[0],*extra[:2],'-fPIC','-O1','-c',str(HERE/'native/android_crashlog.c'),'-o',str(crash)],check=True)
emb=obj/'android_embedded.o'; subprocess.run([cc[0],*extra[:2],'-c',str(HERE/'native/android_embedded.S'),'-o',str(emb)],cwd=R,check=True)
prof=obj/'android_profiler.o'; subprocess.run([cc[0],*extra[:2],'-fPIC','-O2','-c',str(HERE/'native/android_profiler.c'),'-o',str(prof)],check=True)
out=P/'out'; out.mkdir(exist_ok=True)
link=[cc[1],*extra[:2],'-shared','-fPIC','-o',str(out/'libmain.so'),*objs,str(stub),str(crash),str(prof),str(emb),
      str(T/'libucontext/libucontext.a'),f'-L{SDL}/lib',f'-L{FF}/lib','-lSDL2','-lavcodec','-lavutil','-lswscale',
      '-llog','-landroid','-ldl','-lm','-static-libstdc++','-Wl,--no-undefined','-Wl,-z,max-page-size=16384']
p=subprocess.run(link,capture_output=True,text=True,errors='replace')
(logs/'link.log').write_text(shlex.join(link)+'\n'+p.stdout+p.stderr)
if p.returncode: sys.exit('link failed; see '+str(logs/'link.log'))
print('linked',out/'libmain.so')
