#include "../platform/rumble.h"
#include <cassert>
#include <limits>
#ifdef _WIN32
#include "../platform/rumble_win.h"
#endif

int main() {
    using namespace rumble;
    State s;
    const auto t = Clock::now();
    s.submit(0x000003, .5f, .25f, t);
    s.submit(0x010003, .25f, 2, t);
    s.submit(0x000103, .125f, -1, t);
    s.submit(0x000203, 1, 1, t);
    assert((s.sample(0,t)==Motors{32768,65535}));
    assert((s.sample(1,t)==Motors{8192,0}));
    s.submit(0x010003,0,0,t);
    assert((s.sample(0,t)==Motors{32768,16384}));
    assert(!s.sample(1,t+std::chrono::milliseconds(501)));
    s.submit(0x2003,0,std::numeric_limits<float>::quiet_NaN(),t);
    assert(!s.sample(0,t));
    uint32_t handles[]{3,0x10103};
    float values[]{1,160,0,320,0,160,1,320};
    Motors pads[2];
    receive(handles,values,2);
    sample(true,pads);
    assert(pads[0].low==65535 && pads[1].high==65535);
    sample(false,pads);
    assert(!pads[0] && !pads[1]);
    enabled=false;
    receive(handles,values,2);
    enabled=true;
    sample(true,pads);
    assert(!pads[0] && !pads[1]);
#ifdef _WIN32
    uint8_t packet[78];
    assert(dualsense_packet(packet,{65535,32768},false,0)==48);
    assert(packet[0]==2 && packet[1]==3 && packet[3]==128 && packet[4]==255);
    assert(dualsense_packet(packet,{65535,32768},true,1)==78);
    assert(packet[0]==0x31 && packet[1]==16 && packet[2]==16 && packet[3]==3);
    uint32_t crc;
    std::memcpy(&crc,packet+74,4);
    assert(crc==0x3677759d);
#endif
}
