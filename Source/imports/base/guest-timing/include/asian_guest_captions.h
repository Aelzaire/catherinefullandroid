#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string_view>

namespace catherine::asian_language {
// The normalized main image keeps the original Japanese/Korean/Chinese/English
// columns even though its region selector chooses English for Asian installs.
class GuestCaptions {
    struct Pair { const char16_t *chinese, *korean; };
    std::map<uintptr_t,Pair> literals;
    std::map<std::u16string_view,Pair> copies;
    static constexpr uintptr_t base=0x7000000000ull;

    void add(uintptr_t english,uintptr_t chinese,uintptr_t korean) {
        Pair pair{reinterpret_cast<const char16_t*>(chinese),reinterpret_cast<const char16_t*>(korean)};
        literals.emplace(english,pair);
        // Live font variants retain private copies. Never guess which row a
        // shared blank or a caption with conflicting translations came from.
        for(auto p:{english,chinese,korean}) {
            std::u16string_view text(reinterpret_cast<const char16_t*>(p));
            if(text.find_first_not_of(u" 　")==text.npos)continue;
            auto [it,inserted]=copies.emplace(text,pair);
            if(!inserted && it->second.chinese &&
               (std::u16string_view(it->second.chinese)!=pair.chinese ||
                std::u16string_view(it->second.korean)!=pair.korean))it->second={};
        }
    }
    void cells(unsigned english,unsigned stride,unsigned cell,unsigned count) {
        for(unsigned i=0;i<count;++i) {
            uintptr_t p=base+english+i*cell;
            add(p,p-stride,p-2*stride);
        }
    }
    void pointers(unsigned english,unsigned stride,unsigned count) {
        for(unsigned i=0;i<count;++i) {
            uintptr_t row[3];
            for(unsigned j=0;j<3;++j)
                std::memcpy(&row[j],reinterpret_cast<const void*>(base+english+i*8-j*stride),8);
            // Only follow relocated read-only strings from the main module.
            if(valid(row[0]) && valid(row[1]) && valid(row[2]))add(row[0],row[1],row[2]);
        }
    }
    static bool valid(uintptr_t p){return p>=base+0x790000 && p<base+0x7a0000 && !(p&1);}
public:
    GuestCaptions() {
        // Save/load (including split lines), phone and confirmation dialogs.
        // Exclude the cloud-upload rows. They reuse the Load prefix but
        // require a different Korean sentence.
        pointers(0xaf3dc8,0x670,34);
        pointers(0xaf3f40,0x670,2);
        pointers(0xaf3f70,0x670,6);
        for(unsigned i=0;i<4;++i)pointers(0xaf6348+i*0x40,8,1);
        // Voice types, three description lines per voice, heading and buttons.
        cells(0x923988,0x380,64,14);
        cells(0x92a608,0x1500,128,42);
        cells(0x930fc8,64,64,1);
        cells(0x931348,192,64,3);
        // Both game-over menus, retry, checkpoint choices and confirmation.
        for(unsigned p:{0xac9c18,0xad63e0})cells(p,0x780,128,15);
        for(unsigned p:{0xacc26a,0xad8af0})cells(p,64,64,1);
        for(unsigned p:{0xacc46a,0xad8cf0})cells(p,64,32,2);
        for(unsigned p:{0xacc72a,0xaccb2a,0xacd36a})cells(p,128,128,1);
        cells(0xaccf2a,128,64,2);
        cells(0xae0f68,256,128,2);
        // The original Korean pause cells also say Resume and Skip in English.
        add(base+0x7a0afc,base+0x7a0adc,reinterpret_cast<uintptr_t>(u"계속하기"));
        add(base+0x7a0bfc,base+0x7a0bdc,reinterpret_cast<uintptr_t>(u"스킵"));
    }
    uintptr_t lookup(uintptr_t raw,unsigned words,bool korean) const {
        auto it=literals.find(raw);
        Pair pair{};
        if(it!=literals.end())pair=it->second;
        else {
            auto copy=copies.find({reinterpret_cast<const char16_t*>(raw),words});
            if(copy==copies.end())return 0;
            pair=copy->second;
        }
        return reinterpret_cast<uintptr_t>(korean?pair.korean:pair.chinese);
    }
};
}
