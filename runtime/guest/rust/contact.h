#pragma once
#include "../triangle_contact.h"

_Static_assert(sizeof(Fo2Polygon)==156, "Rust polygon layout changed");
int fo2_clip_triangle_to_box(Fo2Polygon*,const void*,const void*,const void*);
int fo2_compute_triangle_contact(Fo2Contact*,const Fo2Polygon*,int,const void*,const void*,
                                 const void*,const void*,uint32_t,uint32_t,int);
int fo2_triangle_box_contact(Fo2Contact*,const void*,const void*,const void*,const void*,
                             const void*,uint32_t,uint32_t,int);
