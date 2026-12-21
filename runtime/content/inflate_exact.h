#pragma once
#include <climits>
#include <cstddef>
#include <cstdint>
#include <zlib.h>

namespace fo2content {
// iOS 10 has inflate but not uncompress2. Both the compressed slice
// and its declared output must be consumed exactly.
inline bool inflateExact(uint8_t* output,size_t size,uint8_t* input,size_t stored) {
    if (!size || !stored || size>UINT_MAX || stored>UINT_MAX) return false;
    z_stream stream{};
    stream.next_in=input;
    stream.avail_in=static_cast<uInt>(stored);
    stream.next_out=output;
    stream.avail_out=static_cast<uInt>(size);
    if (inflateInit(&stream)!=Z_OK) return false;
    const int result=inflate(&stream,Z_FINISH);
    const bool valid=result==Z_STREAM_END && stream.total_out==size && stream.total_in==stored;
    inflateEnd(&stream);
    return valid;
}
}
