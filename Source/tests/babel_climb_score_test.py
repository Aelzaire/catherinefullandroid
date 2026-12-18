"""Run the recompiled climb scoring branch for held frames and multi-step climbs."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
manifest = json.loads((root / 'Source/build-manifest.json').read_text())
unit = next(u for u in manifest['units'] if u['id'] == 12)
source = (root / 'Source' / unit['source'].split('/Source/')[-1]).read_text()
branch = source.split('L_70001431dc:;', 1)[1].split('L_7000143218:;', 1)[0]
fixture = r'''
#include <cassert>
#include <cstdint>
#include <initializer_list>
static uint32_t words[512];
static bool tick, native;
#define LD32(p) words[(p)/4]
#define ST32(p,v) (words[(p)/4]=(v))
static bool catherine_native_walk_actor(uint64_t){return native;}
static bool catherine_timing_tick(){return tick;}
enum {CC_GT,CC_NE,CC_LE};
static int64_t fsub32(int64_t* f, uint32_t a,uint32_t b){return *f=int64_t(a)-b;}
static bool fc_sub32(int64_t* f,int cc){return cc==CC_GT?*f>0:cc==CC_NE?*f!=0:*f<=0;}
static void climb(){
    uint64_t x20=0,x8=0,x9=0;
    int64_t F=0;
    struct Cpu{uint64_t x[32];} cpu{}, *c=&cpu;
    BRANCH
L_7000143218: return;
}
int main(){
    for(unsigned fps:{30,40,60,83,120,144,240,360}){
        native=fps>30;
        for(unsigned rise:{1,2}){
            LD32(0x248)=0;
            LD32(0x254)=rise;
            for(unsigned frame=0;frame<fps*84;++frame){
                unsigned age=frame*30/fps;
                tick=(frame+1)*30/fps!=age;
                LD32(0x17c)=age%9;
                LD32(0xf4)=LD32(0x654)=12+(age/9)*rise;
                climb();
            }
            assert(LD32(0x248)==280*rise);
        }
    }
    tick=true;
    LD32(0x17c)=5;
    LD32(0x654)=LD32(0xf4)+LD32(0x254);
    climb();
    assert(LD32(0x248)==560);
}
'''.replace('BRANCH',branch)
with tempfile.TemporaryDirectory() as folder:
    cpp = Path(folder) / 'score.cpp'
    exe = cpp.with_suffix('.exe' if os.name == 'nt' else '')
    cpp.write_text(fixture)
    subprocess.run([shutil.which('clang++') or manifest['linker'], '-std=c++17', str(cpp), '-o', str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
print('PASS Babel climb scoring at eight frame rates')
