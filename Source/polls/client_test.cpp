#include "client.h"
#include <cassert>
#include <iostream>
int main(int argc,char**) {
    using namespace confessional;
    for(auto text : {"2,0,1,0","2,0,11,10","2,0,1,10junk","3,0,2,10","2,1,2,10","2,0,-1,10",""}) {
        Request r(2,0);
        r.complete(text);
        assert(r.percent==-1);
    }
    Request expired(2,0);
    expired.deadline=steady_clock::now()-milliseconds(1);
    expired.complete("2,0,7,10");
    assert(expired.percent==-1);
    pending=std::make_shared<Request>(2,0);
    pending->complete("2,0,2,3");
    assert(catherine_poll_result(2,0)==67);
    assert(catherine_poll_result(2,0)==-1);
    pending=std::make_shared<Request>(2,0);
    pending->complete("2,0,0,10");
    assert(catherine_poll_result(2,0)==0);
    for(int lang=0;lang<9;++lang) {
        pending=std::make_shared<Request>(2,lang);
        pending->complete("2,"+std::to_string(lang)+",0,0");
        assert(catherine_poll_result(2,lang)==poll_badge::low_sample);
        assert(poll_badge::low_sample_language.load()==lang);
    }
    pending=std::make_shared<Request>(2,1);
    pending->complete("2,1,0,0");
    assert(catherine_poll_result(2,0)==-1);
    assert(poll_badge::low_sample_language.load()==-1);
    enabled=false;
    catherine_poll_begin(2,0,5);
    assert(!pending);
    enabled=true;
    if(argc>1) {
        // Explicit integration run only, against a below-threshold poll.
        const auto result=post("2,5,0");
        std::cout<<"Live result "<<result<<std::endl;
        assert(result=="2,5,0,0");
    }
    std::cout<<"PASS"<<std::endl;
}
