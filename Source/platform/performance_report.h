#pragma once
#include "performance_control.h"
#include "error_context.h"
#include "host_memory.h"
#include "launcher_paths.h"
#include "app_version.h"
#include "../native-motion/native_story_scope.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <thread>
#include <vector>
#include <map>
#include <ctime>
#ifdef _WIN32
#include <intrin.h>
#else
#include <sys/utsname.h>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif
#endif

extern "C" int catherine_fullscreen_movie_active(void);
extern "C" int asset_pak_peek_profile(void);
namespace catherine::profile {
// The presentation thread owns these counters. No extra Vulkan queries.
struct Counters {
    uint64_t replay,encode,fence,present,upload,submits;
    Counters operator-(const Counters& b) const {
        return {replay-b.replay,encode-b.encode,fence-b.fence,present-b.present,upload-b.upload,submits-b.submits};
    }
};
struct Frame { uint64_t ns; Counters times; unsigned section; };
struct Capture {
    std::vector<Frame> frames;
    std::string gpu,driver,graphics;
    uint64_t heap=0;
    int region=0;
};
inline char device[1536]{},driver_info[1024]{};
inline uint64_t local_heap=0;
inline bool read_guest(uint64_t p,void* dst,size_t size) {
    return catherine_host_read(reinterpret_cast<const void*>(p),dst,size)!=0;
}
inline std::string scene() {
    if(catherine_fullscreen_movie_active())return "Cutscene / FMV";
    if(native_motion::story_scope(read_guest))return "Cutscene / in-engine";
    auto a=window_area::current(read_guest,true);
    using A=window_area::Area;
    switch(a.kind){
    case A::Puzzle:return "Stage "+std::to_string(a.stage)+" / Floor "+std::to_string(a.floor);
    case A::Pub:return "Stray Sheep / Day "+std::to_string(a.day);
    case A::Landing:return "Landing / Day "+std::to_string(a.day);
    default:return "Menus / transitions / other";
    }
}
inline std::string cpu_name() {
    char brand[49]{};
#if defined(_M_X64) || defined(__x86_64__)
    for(unsigned i=0;i<3;++i) {
        int regs[4]{};
#ifdef _WIN32
        __cpuid(regs,int(0x80000002u+i));
#else
        __cpuid(0x80000002u+i,regs[0],regs[1],regs[2],regs[3]);
#endif
        std::memcpy(brand+i*16,regs,16);
    }
#endif
    return *brand?brand:"Unavailable";
}
inline void hardware(std::ostream& out,const Capture& c) {
    uint64_t total=0,available=0;
    out<<"[System]\nCatherine "<<catherine_app_version()<<"\n";
    const char* regions[]={"Western","Japanese","Chinese/Korean","Merged Russian"};
    out<<"Game data = "<<error_context::choice(c.region,regions)<<"\n";
#ifdef _WIN32
    OSVERSIONINFOW os{};os.dwOSVersionInfoSize=sizeof os;
    auto version=reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOW*)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    out<<"Windows";
    if(version && !version(&os))out<<" "<<os.dwMajorVersion<<"."<<os.dwMinorVersion<<" build "<<os.dwBuildNumber;
    MEMORYSTATUSEX mem{};mem.dwLength=sizeof mem;
    if(GlobalMemoryStatusEx(&mem)){total=mem.ullTotalPhys;available=mem.ullAvailPhys;}
#else
    struct utsname os{};
    if(!uname(&os))out<<os.sysname<<" "<<os.release<<" "<<os.machine;
    std::ifstream mem("/proc/meminfo");
    std::string key,unit;uint64_t kb;
    while(mem>>key>>kb>>unit) {
        if(key=="MemTotal:")total=kb*1024;
        if(key=="MemAvailable:"){available=kb*1024;break;}
    }
#endif
    out<<"\n\n[CPU]\n"<<cpu_name()<<"\nLogical processors = "<<std::thread::hardware_concurrency()
       <<"\n\n[RAM at export]\nTotal MiB = "<<(total>>20)<<"\nAvailable MiB = "<<(available>>20)
       <<"\n\n[GPU]\n"<<c.gpu<<"\nDevice-local heap MiB (may be shared) = "<<(c.heap>>20)
       <<"\n\n[Drivers]\n"<<(c.driver.empty()?"See raw driver version above":c.driver)
       <<"\n\n[Graphics at capture start]\n"<<c.graphics<<"\n";
}
inline void summary(std::ostream& out,const std::string& name,const std::vector<Frame>& frames,int filter) {
    std::vector<double> ms;
    double sum=0;
    Counters t{};
    for(auto& f:frames)if(filter<0 || int(f.section)==filter){
        ms.push_back(f.ns/1e6);sum+=ms.back();
        t.replay+=f.times.replay;t.encode+=f.times.encode;t.fence+=f.times.fence;
        t.present+=f.times.present;t.upload+=f.times.upload;t.submits+=f.times.submits;
    }
    if(ms.empty()||!sum)return;
    std::sort(ms.begin(),ms.end());
    size_t n=ms.size(),slow=(n+99)/100;
    auto count=[&](double threshold){return ms.end()-std::upper_bound(ms.begin(),ms.end(),threshold);};
    out<<"["<<name<<"]\nFrames = "<<n<<"   Seconds = "<<sum/1000
       <<"\nAverage FPS = "<<n*1000/sum;
    if(n>=100)out<<"   1% low FPS = "<<slow*1000/std::accumulate(ms.end()-slow,ms.end(),0.);
    out<<"\nFrame ms   mean "<<sum/n<<"   median "<<ms[(n-1)/2]<<"   p95 "<<ms[(95*n-1)/100]
       <<"   p99 "<<ms[(99*n-1)/100]<<"   worst "<<ms.back()
       <<"\nFrames over 16.67 / 33.33 / 50 / 100 ms = "<<count(16.67)<<" / "<<count(33.33)<<" / "<<count(50)<<" / "<<count(100)
       <<"\nHost ms/frame   replay "<<t.replay/1e6/n<<"   encode "<<t.encode/1e6/n
       <<"   fence wait "<<t.fence/1e6/n<<"   present "<<t.present/1e6/n
       <<"\nSubmits/frame = "<<double(t.submits)/n<<"   Upload MiB/frame = "<<t.upload/1048576./n<<"\n\n";
}
inline void export_report(Capture c,std::vector<std::string> names) noexcept {
    try {
        auto dir=catherine_data_root()/"Performance";
        std::filesystem::create_directories(dir);
        auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::ofstream out;
        out.exceptions(std::ios::badbit|std::ios::failbit);
        const auto filename="Catherine-Performance-"+std::to_string(stamp)+".txt";
        out.open(dir/filename);
        out<<std::fixed<<std::setprecision(3);
        hardware(out,c);
        out<<"[Measurement notes]\nIntervals between presentation calls, including pacing and stalls. Host timers can overlap and do not measure GPU execution time.\n"
              "Scene sampled every 250 ms. Boundary frames can include loading. 1% low uses the mean duration of the slowest 1% (minimum 100 frames recorded).\n\n";
        summary(out,"Whole capture",c.frames,-1);
        for(size_t i=0;i<names.size();++i)summary(out,std::to_string(i)+" - "+names[i],c.frames,int(i));
        out<<"[Frame details]\nframe,section,elapsed_ms,frame_ms,replay_ms,encode_ms,fence_ms,present_ms,upload_bytes,submits\n";
        uint64_t total=0;unsigned n=0;
        for(auto& f:c.frames){
            auto t=f.times;total+=f.ns;
            out<<++n<<','<<f.section<<','<<total/1e6<<','<<f.ns/1e6<<','<<t.replay/1e6<<','<<t.encode/1e6
               <<','<<t.fence/1e6<<','<<t.present/1e6<<','<<t.upload<<','<<t.submits<<'\n';
        }
        out.close();
        {
            std::lock_guard guard(result_lock);
            auto utf8=dir.u8string();
            saved_folder.assign(reinterpret_cast<const char*>(utf8.data()),utf8.size());
            saved_file=filename;
        }
        finish(Saved);
    } catch(...) {finish(Failed);}
}
struct Recorder {
    Capture data;
    std::vector<std::string> names;
    unsigned section=0;
    uint64_t begin=0,last=0,next_scene=0;
    Counters previous{};
    std::thread writer;
    ~Recorder(){if(writer.joinable())writer.join();}
    void sample(uint64_t now,Counters current,int s) noexcept {
        try {
            if(s==Start) {
                if(writer.joinable())writer.join();
                data={};names.clear();
                data.gpu=device;data.driver=driver_info;data.heap=local_heap;
                data.region=asset_pak_peek_profile();
                char settings[3072]{};
                error_context::format(settings,sizeof settings,read_guest);
                data.graphics=settings;
                data.frames.reserve(32768);
                begin=last=now;next_scene=0;
                seconds_left.store(15);state.store(Recording);
            } else if(now>last) {
                data.frames.push_back({now-last,current-previous,section});
                last=now;
                if(s==Stop || now-begin>=15000000000ull || data.frames.size()>=32768) {
                    state.store(Saving);
                    writer=std::thread(export_report,std::move(data),std::move(names));
                    return;
                }
            }
            int remaining=15-int((now-begin)/1000000000ull);
            if(seconds_left.load()!=remaining)seconds_left.store(remaining);
            previous=current;
            if(now>=next_scene) {
                next_scene=now+250000000;
                auto name=scene();
                auto it=std::find(names.begin(),names.end(),name);
                section=unsigned(it-names.begin());
                if(it==names.end())names.push_back(std::move(name));
            }
        }catch(...){finish(Failed);}
    }
};
inline Recorder recorder;
}
