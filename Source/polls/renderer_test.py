"""Exercise the production Q&A atlas, texture reader and UV path without a GPU."""
import subprocess
from pathlib import Path
import shutil

root = Path(__file__).resolve().parents[2]
nvn = root/'Source/imports/graphics/src/nvn'
out = root/'Build/poll-render-test'
out.mkdir(parents=True,exist_ok=True)
shutil.copytree(root/'Source/CathAssets/Polls',out/'CathAssets/Polls',dirs_exist_ok=True)
src = (nvn/'nvn_controller_art.cpp').read_text().split('void controller_art_refresh(')[0]
stubs = (root/'Source/tools/test_russian_prompt_art.py').read_text().split("fixture = r"+"'"*3)[1].split("int main(")[0]
test = r"""
namespace nx::nvn {
std::string sha1_hex(const void*,size_t){std::abort();}
const VkPhysicalDeviceFeatures& vk_features(){std::abort();}
}
int main(){
    using namespace nx::nvn;
    unsigned n=0;
    for(unsigned i=0;i<std::size(identities);++i){
        if(identities[i].kind!=13)continue;
        ++n;
        auto& state=stored[i];
        state.replacement.resize(1024*1024);
        GpuImage image{};
        image.controller_art_id=i+1;
        image.controller_art_version=state.hd_version=1;
        state.hd.uploaded=true;
        auto region=[&](float y){return controller_art_hd_region(image,1.f/1024,y/1024,331.f/1024,(y+118)/1024);};
        poll_badge::low_sample_language=-1;
        assert(region(529)==-1);
        for(int lang=0;lang<9;lang++){
            selected_layout=lang%5;
            poll_badge::low_sample_language=lang;
            assert(needs_badge(i));
            auto canvas=hd_canvas(i,configuration());
            assert(state.badge_loaded && !needs_badge(i));
            assert(region(529)==poll_region && region(649)==-1);
            float u=1.f/1024,v=529.f/1024;
            assert(controller_art_hd_uv(image,u,v,region(529)));
            unsigned x=std::lround(u*canvas.w),y=std::lround(v*canvas.h);
            u=331.f/1024;v=647.f/1024;
            controller_art_hd_uv(image,u,v,region(529));
            assert(std::lround(u*canvas.w)==x+1320 && std::lround(v*canvas.h)==y+472);
            std::ifstream f(supplied_art::root()/"Polls"/poll_badge::files[lang],std::ios::binary);
            char row[1320*4];
            for(int j=0;j<472;++j){
                assert(f.read(row,sizeof(row)));
                assert(!memcmp(row,&canvas.pixels[((y+j)*canvas.w+x)*4],sizeof(row)));
            }
            u=1.f/1024;v=649.f/1024;
            controller_art_hd_uv(image,u,v,-1);
            assert(std::lround(u*canvas.w)==1 && std::lround(v*canvas.h)==649);
        }
    }
    assert(n>0);
    std::cout<<"PASS "<<n<<" Q&A atlases x 9 languages\n";
}
"""
(out/'test.cpp').write_text(src+stubs+test)
args=['clang++','-std=c++20','-O2','-ffunction-sections','-fms-runtime-lib=static',
      '-DNX_SHADERS_STANDALONE','-DCATHERINE_HIGH_REFRESH_BUILD','-DNOMINMAX','-D_CRT_SECURE_NO_WARNINGS']
for inc in ['Source/imports/base/guest-timing/include','Source/imports/base','Source/imports/graphics/include',
            'Source/imports/graphics/src', nvn,'Source/native-renderer','C:/recomp/wetrix_dc/VulkanSDK/Include']:
    args.extend(['-I',str(root/inc)])
subprocess.run(args+['-ivfsoverlay',str(root/'Source/native-renderer/selected-vfs.json'),str(out/'test.cpp'),
                    str(nvn/'nvn_bc.cpp'),'-Wl,/OPT:REF','-o',str(out/'test.exe')],check=True)
subprocess.run([str(out/'test.exe')],check=True)
