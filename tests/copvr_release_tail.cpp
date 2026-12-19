#include <cassert>
#include "copvr/relcase_profile.hpp"

int main(){
    copvr::ReleaseTail test;
    unsigned reads = 0;
    double now = 15.;
    auto clock = [&]{++reads;return now;};
    assert(!test.begin(clock) && reads==0);
    test.start=10.;
    for(int i=0;i<256;++i)assert(!test.begin(clock));
    assert(reads==2 && !test.tail);
    now=18.;
    for(int i=0;i<127;++i)assert(!test.begin(clock));
    assert(test.begin(clock)==18. && test.tail==18.);
    test.finish(.25,false);
    now=20.;
    assert(test.begin(clock)==20. && reads==4);
    test.finish(1.25,true);
    assert(test.measured==2 && test.overrides==1);
    assert(test.defaultsMs==.25 && test.overridesMs==1.25);
}
