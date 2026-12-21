#pragma once
#include "group_geometry.h"

namespace fo2guest {
// Parameters are copied before submit returns. A group token also checks
// the presentation generation, including a reset on the same device.
struct RegisterQueue {
    static bool ready();
    static bool scene();
    static bool current(GroupContext);
    static void pose(unsigned);
    static bool submit(bool vertex,uint32_t first,uint32_t rows,const void*);
};
void reportRegisters();
}
