#include "../runtime/scene/exposure.h"
#include <cassert>
using namespace fo2scene;
int main() {
    auto step=exposureStep(20,19,1./60,true);
    assert(step.close>step.open && step.close<1 && step.open>0);
    auto slow=exposureStep(20,19,1./30,true);
    assert(std::abs(slow.open-(1-(1-step.open)*(1-step.open)))<1e-6);
    assert(std::abs(slow.close-(1-(1-step.close)*(1-step.close)))<1e-6);
    assert(exposureStep(2,1,.01,false).open==1);
    assert(exposureStep(8,3,.01,true).close==1);
    assert(exposureStep(3,2,1,true).open==1);
    assert(exposureStep(3,2,0,true).close==0);
}
