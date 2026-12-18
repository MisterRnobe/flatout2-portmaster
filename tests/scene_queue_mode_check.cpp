#include "../runtime/guest/scene_queue_mode.h"
#include <cassert>
#include <initializer_list>

int main() {
    using Mode=fo2guest::SceneQueueMode;
    using fo2guest::selectQueueMode;
    for (bool production:{false,true}) {
        assert(selectQueueMode(production,nullptr,nullptr,nullptr,false)==
               (production ? Mode::Native : Mode::Original));
        assert(selectQueueMode(production,"0",nullptr,nullptr,false)==Mode::Original);
        assert(selectQueueMode(production,"1",nullptr,nullptr,false)==Mode::Native);
        assert(selectQueueMode(production,nullptr,"1",nullptr,false)==Mode::Compare);
        assert(selectQueueMode(production,nullptr,"1","1",false)==Mode::Compare);
        assert(selectQueueMode(production,nullptr,nullptr,"1",false)==Mode::Mirror);
        assert(selectQueueMode(production,"1",nullptr,nullptr,true)==Mode::Original);
        assert(selectQueueMode(production,nullptr,"1","1",true)==Mode::Mirror);
    }
    for (auto key:{"FO2_NATIVE_QUEUES","FO2_PRIMARY_QUEUES","FO2_MIRROR_NODES","FO2_VERIFY_SORT"})
        unsetenv(key);
#ifdef EXPECT_NATIVE_QUEUES
    assert(fo2guest::sceneQueueMode()==Mode::Native);
#else
    assert(fo2guest::sceneQueueMode()==Mode::Original);
#endif
}
