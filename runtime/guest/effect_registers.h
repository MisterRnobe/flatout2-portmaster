#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace fo2guest {
enum class RegisterCheck { None, Lifted, Group };
// Game-side constant producers. Keep guest addresses out of the renderer.
struct EffectRegisters {
    using Matrix=std::array<float,16>;
    std::array<float,40> data{};
    uint32_t first=0,count=0,address=0,dx=0;

    enum class Source { Transforms, Vector, Stunt };
    Source source=Source::Transforms;

    // Stunt already produced these four rows on the guest stack.
    template<class Read>
    bool prepareStunt(uint32_t stack,Read read) {
        if (stack>UINT32_MAX-0x4f || !read(stack+0x10,data.data(),64)) return false;
        first=80;
        count=4;
        address=dx=stack+0x10;
        source=Source::Stunt;
        return true;
    }

    // 52AA70 stores the affine product as floats before adding translation.
    // 52A250 then projects each row. The lift uses double x87 temporaries.
    static void transforms(const Matrix& world,const Matrix& view,const Matrix& projection,
                           const float* vectors,float* out) {
        for (unsigned row=0;row<4;++row) {
            double affine[4]={0,0,0,row==3 ? 1.0 : 0.0};
            for (unsigned col=0;col<3;++col) {
                double sum=double(world[row*4])*view[col];
                for (unsigned k=1;k<3;++k) sum+=double(world[row*4+k])*view[k*4+col];
                affine[col]=float(sum);
                if (row==3) affine[col]=float(affine[col]+view[12+col]);
            }
            for (unsigned col=0;col<4;++col) {
                double sum=affine[0]*projection[col];
                for (unsigned k=1;k<4;++k) sum+=affine[k]*projection[k*4+col];
                out[col*4+row]=float(sum);
                out[16+col*4+row]=world[row*4+col];
            }
        }
        // The last two registers contain xyz in reverse vector order.
        std::memcpy(out+32,vectors+4,12);
        std::memcpy(out+36,vectors,12);
        out[35]=out[39]=0;
    }

    template<class Read>
    bool prepare(uint32_t stack,Read read) {
        source=stack ? Source::Transforms : Source::Vector;
        if (!stack) {
            first=22;
            count=1;
            address=0x8e58d0;
            if (!read(0x8e5710,data.data(),16)) return false;
            std::memcpy(&dx,data.data()+2,4);
            return true;
        }
        return prepareTransforms(read,stack);
    }

    // Packed groups submit the rows directly without a guest stack frame.
    template<class Read>
    bool prepareTransforms(Read read,uint32_t stack=0) {
        source=Source::Transforms;
        Matrix world,view,projection;
        float vectors[8];
        if (stack>UINT32_MAX-159 || !read(0x8e5e80,world.data(),64) ||
            !read(0x8e5f00,view.data(),64) || !read(0x8e5f40,projection.data(),64) ||
            !read(0x8e5ee0,vectors,32)) return false;
        first=0;
        count=10;
        address=dx=stack;
        transforms(world,view,projection,vectors,data.data());
        return true;
    }
};
}
