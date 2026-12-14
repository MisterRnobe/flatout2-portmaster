#pragma once
#include "../scene/material_instance.h"
#include <string>
#include <sstream>
#include <cmath>
#include <locale>

namespace fo2guest {
// Only literal float4 assignments are immutable. Leave expressions and
// parameter references to the effect evaluator.
inline bool materialLiteral(fo2scene::MaterialPass& pass,bool vertex,std::string_view index,
                            std::string_view value) {
    if (index.empty() || index.size()>3 || value.size()<9 || value.size()>160 ||
        value.substr(0,7)!="float4(" || value.back()!=')') return false;
    unsigned slot=0;
    for (char c:index) {
        if (c<'0' || c>'9') return false;
        slot=10*slot+unsigned(c-'0');
    }
    if (slot>=(vertex?256u:32u) || pass.constantCount==pass.constants.size() ||
        pass.constant(vertex,slot)) return false;
    value.remove_prefix(7);
    fo2scene::MaterialPass::Vector row;
    for (unsigned i=0;i<4;++i) {
        const auto end=value.find(i==3 ? ')' : ',');
        if (end==value.npos) return false;
        auto number=value.substr(0,end);
        value.remove_prefix(end+1);
        if (!number.empty() && number.back()=='f') number.remove_suffix(1);
        std::istringstream input{std::string(number)};
        input.imbue(std::locale::classic());
        if (!(input>>row[i]) || !input.eof() || !std::isfinite(row[i])) return false;
    }
    if (!value.empty()) return false;
    pass.constants[pass.constantCount++]={row,uint16_t(slot),vertex};
    return true;
}

// Read just the single-technique, single-pass subset shipped with FO2.
// Shader bodies are handled separately. Commit the result
// only after checking the whole pass, including duplicate assignments.
inline bool materialSource(std::string_view source,fo2scene::MaterialPass& out) {
    using Pass=fo2scene::MaterialPass;
    std::string text;
    text.reserve(source.size());
    bool lineStart=true;
    for (size_t i=0;i<source.size();++i) {
        char c=source[i];
        if (c=='/' && i+1<source.size() && source[i+1]=='/') {
            i=source.find_first_of("\r\n",i+2);
            if (i==source.npos) break;
            lineStart=true;
            continue;
        }
        if ((lineStart && c=='#') || (c=='/' && i+1<source.size() && source[i+1]=='*')) return false;
        if (c=='\r' || c=='\n') { lineStart=true; continue; }
        if (c==' ' || c=='\t') continue;
        lineStart=false;
        text+=c>='A' && c<='Z' ? char(c-'A'+'a') : c;
    }
    const std::string_view fx(text);
    auto pos=fx.find("technique");
    if (pos==fx.npos || fx.find("technique",pos+1)!=fx.npos) return false;
    auto body=fx.substr(pos);
    constexpr std::string_view prefix="techniquet0{passp0{";
    if (body.substr(0,prefix.size())!=prefix || body.size()<prefix.size()+2 ||
        body.substr(body.size()-2)!="}}") return false;
    body.remove_prefix(prefix.size());
    body.remove_suffix(2);
    Pass pass;
    pass.program=out.program;
    while (!body.empty()) {
        auto end=body.find(';');
        if (end==body.npos) return false;
        const auto stmt=body.substr(0,end);
        body.remove_prefix(end+1);
        auto eq=stmt.find('=');
        if (eq==stmt.npos || stmt.find_first_of("{}")!=stmt.npos) return false;
        auto name=stmt.substr(0,eq),value=stmt.substr(eq+1);
        if (name=="vertexshader" || name=="pixelshader") continue;
        constexpr std::string_view vs="vertexshaderconstantf[", ps="pixelshaderconstantf[";
        if (name.find(vs)==0 || name.find(ps)==0) {
            const bool vertex=name.front()=='v';
            name.remove_prefix(vertex ? vs.size() : ps.size());
            if (name.empty() || name.back()!=']' ||
                !materialLiteral(pass,vertex,name.substr(0,name.size()-1),value)) return false;
            continue;
        }
        const auto n=name.size();
        if (n<4 || name[n-3]!='[' || name.back()!=']' || name[n-2]<'0' || name[n-2]>'3') return false;
        auto& slot=pass.slots[name[n-2]-'0'];
        name.remove_suffix(3);
        if (name=="texture") {
            if (slot.parameter!=0xff || value.size()!=6 || value.substr(0,4)!="<tex" ||
                value[4]<'0' || value[4]>'3' || value[5]!='>') return false;
            slot.parameter=value[4]-'0';
            pass.parameters|=1u<<slot.parameter;
        } else if (name=="minfilter" || name=="magfilter") {
            auto& filter=name=="minfilter" ? slot.minification : slot.magnification;
            if (filter!=Pass::Filter::Inherit || (value!="linear" && value!="point")) return false;
            filter=value=="linear" ? Pass::Filter::Linear : Pass::Filter::Nearest;
        } else if (name=="addressu" || name=="addressv" || name=="addressw") {
            const unsigned axis=1u<<(name.back()-'u');
            if (value!="clamp" || (slot.clampAxes&axis)) return false;
            slot.clampAxes|=axis;
        } else return false;
    }
    out=pass;
    return true;
}
}
