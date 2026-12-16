#pragma once
#include "performance_control.h"

namespace profile_raster {
constexpr unsigned width=1280,height=144;
inline std::vector<unsigned char> pixels;
inline uint64_t version=0;
using Mask=fps_counter_raster::Mask;

// Match the counter's five-column digits and one-cell spacing.
inline Mask block_text(const std::string& text,int size){
    static constexpr unsigned char rows[][7]={
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
        {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
        {15,16,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
        {7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
        {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4},{31,1,2,4,8,16,31}
    };
    int u=std::max(1,size/9);
    Mask mask{int(text.size()*6-1)*u,9*u,{}};
    mask.bytes.resize(size_t(mask.w)*mask.h);
    int x=0;
    for(char c:text){
        if(c>='0'&&c<='9'){
            auto digit=fps_counter_raster::fraps_digits(std::string(1,c),size);
            for(int y=0;y<mask.h;++y)std::copy_n(digit.bytes.data()+y*digit.w,digit.w,mask.bytes.data()+y*mask.w+x);
        }else if(c>='A'&&c<='Z'){
            for(int y=0;y<9*u;++y)for(int i=0;i<5*u;++i)
                if(rows[c-'A'][y*7/(9*u)]&(16>>(i/u)))mask.bytes[y*mask.w+x+i]=255;
        }
        x+=6*u;
    }
    return mask;
}
inline void line(std::string text,int center,int size,bool heading){
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    const auto& style=catherine::fps_counter_style();
    bool block=style.font=="Fraps"||style.font=="fraps"||style.font=="FRAPS";
    Mask m;
    if(block&&heading)m=block_text(text,size);
    else{
        const char* face=block?"Arial":style.font.c_str();
        auto g=dev_overlay_raster::make_glyph(text,size,face,true);
        while(g.w>int(width)-32 && size>14)g=dev_overlay_raster::make_glyph(text,--size,face,true);
        if(g.w>int(width)-32){
            size_t cut=text.size()/2;
            while(cut<text.size() && (text[cut]&0xc0)==0x80)++cut;
            if(cut<text.size()){text="..."+text.substr(cut);g=dev_overlay_raster::make_glyph(text,size,face,true);}
        }
        m={g.w,g.h,std::move(g.mask)};
    }
    if(m.bytes.empty())return;
    int left=(int(width)-m.w)/2,top=center-m.h/2;
    for(int y=0;y<m.h;++y)for(int x=0;x<m.w;++x){
        int px=left+x,py=top+y;
        if(unsigned(px)>=width||unsigned(py)>=height)continue;
        auto* dst=&pixels[(py*width+px)*4];
        unsigned fill=m.bytes[y*m.w+x];
        for(int i=0;i<3;++i)dst[i]=((style.color>>(24-8*i))&255)*fill/255;
        dst[3]=std::max<unsigned>(dst[3],fill);
    }
#endif
}
inline bool refresh(){
    using namespace catherine::profile;
    const int s=visible_state();
    static int previous=Idle,last_seconds=0;
    static int64_t last_end=0;
    if(s==Idle){previous=Idle;return false;}
    int seconds=s==Start?15:seconds_left.load();
    auto end=hide_at.load();
    if(previous==s && seconds==last_seconds && last_end==end)return true;
    previous=s;last_seconds=seconds;last_end=end;
    pixels.assign(width*height*4,0);
    const bool saved=s==Saved;
    for(unsigned y=saved?4:70;y<height-4;++y)
        for(unsigned x=saved?0:300;x<(saved?width:width-300);++x)pixels[(y*width+x)*4+3]=185;
    int size=std::clamp(catherine::fps_counter_style().size,27,36);
    if(saved){
        std::lock_guard guard(result_lock);
        line("PERFORMANCE REPORT SAVED",31,size,true);
        line(saved_folder,77,26,false);
        line(saved_file,113,24,false);
    }else{
        std::string label=s==Failed?"REPORT SAVE FAILED":s==Stop||s==Saving?"SAVING REPORT":
            "PROFILING "+std::to_string(seconds)+"S   F7 TO FINISH";
        line(label,105,size,true);
    }
    ++version;
    return true;
}
}
