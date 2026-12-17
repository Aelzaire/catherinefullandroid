// Use the unrelocated normalized main image. Only relocate the text slots
// needed by the UI, so this test requires no game process or graphics device.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <array>
#include <cassert>
#include <fstream>
#include <string>
#include "asian_guest_captions.h"

int main(int argc,char** argv) {
    assert(argc==2);
    constexpr uintptr_t base=0x7000000000ull;
    auto* image=static_cast<char*>(VirtualAlloc(reinterpret_cast<void*>(base),0xb00000,
        MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    assert(uintptr_t(image)==base);
    std::ifstream input(argv[1],std::ios::binary);
    assert(input.read(image,0xb00000));
    for(unsigned i=0x6b1000;i<0x6be000;i+=24) {
        uint64_t reloc[3];
        std::memcpy(reloc,image+i,sizeof reloc);
        if(reloc[1]!=0x403 || reloc[0]<0xaf2900 || reloc[0]>=0xaf6500)continue;
        auto value=base+reloc[2];
        std::memcpy(image+reloc[0],&value,8);
    }

    catherine::asian_language::GuestCaptions captions;
    auto text=[&](unsigned offset){return reinterpret_cast<const char16_t*>(image+offset);};
    auto check=[&](unsigned en,const char16_t* zh,const char16_t* ko){
        for(bool korean:{false,true,false}) {
            auto expected=std::u16string_view(korean?ko:zh);
            assert(!expected.empty() && expected!=text(en));
            for(auto source:{text(en),zh,ko}) {
                std::u16string copy(source);
                auto found=captions.lookup(uintptr_t(copy.c_str()),unsigned(copy.size()),korean);
                assert(found && expected==reinterpret_cast<const char16_t*>(found));
            }
            auto literal=captions.lookup(base+en,unsigned(std::u16string_view(text(en)).size()),korean);
            assert(literal && expected==reinterpret_cast<const char16_t*>(literal));
        }
    };
    for(const auto& row:std::initializer_list<std::array<unsigned,3>>{
        {0x79db60,0x796ccc,0x7917be},{0x79d4b0,0x7966c6,0x7924dc},
        {0x797b24,0x79cf06,0x794b66},{0x79555a,0x793052,0x79a890},
        {0x923988,0x923608,0x923288},{0x92a608,0x929108,0x927c08},
        {0x930fc8,0x930f88,0x930f48},{0x931348,0x931288,0x9311c8},
        {0x931388,0x9312c8,0x931208},{0x9313c8,0x931308,0x931248},
        {0xac9d18,0xac9598,0xac8e18},{0xad64e0,0xad5d60,0xad55e0},
        {0xacc26a,0xacc22a,0xacc1ea},{0xacc46a,0xacc42a,0xacc3ea},
        {0xacc48a,0xacc44a,0xacc40a},{0xaccf2a,0xacceaa,0xacce2a},
        {0xaccf6a,0xacceea,0xacce6a}
    })check(row[0],text(row[1]),text(row[2]));
    check(0x7a0afc,text(0x7a0adc),u"계속하기");
    check(0x7a0bfc,text(0x7a0bdc),u"스킵");
    assert(!captions.lookup(uintptr_t(u"Unknown"),7,true));
}
