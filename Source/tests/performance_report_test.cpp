#include <cstring>
#include "../platform/performance_report.h"
#include <cassert>
#include <iostream>
extern "C" const char* catherine_app_version(){return "test";}
extern "C" int asset_pak_peek_profile(){return 2;}
static bool movie;
extern "C" int catherine_fullscreen_movie_active(){return movie;}
int main(){
    using namespace catherine::profile;
    using clock=std::chrono::steady_clock;
    assert(state==Idle);
    toggle();
    auto start=clock::now();
    Counters c{};
    for(unsigned i=0;i<=1500;++i){
        movie=i>=750;
        recorder.sample(1000000000ull+10000000ull*i,c,state.load());
        if(i%60==0){recorder.previous=recorder.previous-c;c={};}
        c.replay+=1000000;c.fence+=200000;c.submits++;
    }
    auto elapsed=clock::now()-start;
    recorder.writer.join();
    assert(state==Saved);
    std::cout<<"Synthetic sample ns/frame (including start/finish): "<<std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()/1500<<"\n";
    auto dir=catherine_data_root()/"Performance";
    for(auto& file:std::filesystem::directory_iterator(dir)){
        std::ifstream in(file.path());
        std::string text((std::istreambuf_iterator<char>(in)),{});
        for(auto expected:{"Frames = 1500","Average FPS = 100.000","1% low FPS = 100.000","replay 1.000","fence wait 0.200","Cutscene / FMV","Menus / transitions","1500,1,15000.000,10.000"})assert(text.find(expected)!=std::string::npos);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    toggle();recorder.sample(1,{},state.load());
    toggle();recorder.sample(10000001,{},state.load());
    recorder.writer.join();
    assert(state==Saved);
}
