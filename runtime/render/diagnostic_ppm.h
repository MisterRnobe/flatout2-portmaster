#pragma once
#include <cstdint>
#include <ostream>
#include <stdexcept>
#include <vector>

namespace fo2render {
inline void writeDiagnosticPPM(std::ostream& out, const std::vector<uint8_t>& rgba,
                               uint32_t width, uint32_t height) {
  if (!width || !height || rgba.size()/4 != uint64_t(width)*height || rgba.size()%4)
    throw std::invalid_argument("Invalid diagnostic image dimensions");
  out << "P6\n" << width << ' ' << height << "\n255\n";
  std::vector<char> row(size_t(width)*3);
  const uint8_t* src = rgba.data();
  for (uint32_t y=0; y<height; ++y) {
    for (size_t x=0; x<row.size(); x+=3, src+=4) {
      row[x]=char(src[0]); row[x+1]=char(src[1]); row[x+2]=char(src[2]);
    }
    out.write(row.data(), row.size());
  }
}
}
