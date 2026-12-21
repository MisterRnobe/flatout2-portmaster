#pragma once
#include "commands.h"

namespace fo2render {
// Values also identify inputs in existing translated shader metadata.
enum class VertexSemantic : uint8_t {
    Position=0, Normal=3, PointSize=4, TexCoord=5, ScreenPosition=9, Color=10, Other=255
};

struct VertexLayout {
    struct Field {
        uint16_t stream,offset;
        Element type;
        VertexSemantic semantic;
        uint8_t index=0;
        bool supported=true;
    };
    std::vector<Field> fields;
    size_t size() const { return fields.size(); }

    // Scene materials currently use a single per-vertex stream. Extra fields
    // are allowed for passes that read only selected inputs (e.g. silhouettes).
    bool matches(size_t i,unsigned offset,Element type,VertexSemantic semantic,unsigned index=0) const {
        if (i>=fields.size()) return false;
        const auto& f=fields[i];
        return f.supported && f.stream==0 && f.offset==offset && f.type==type &&
               f.semantic==semantic && f.index==index;
    }
};
}
