#pragma once
#include <array>
#include <cstdint>
#include <istream>

namespace fo2ios {
inline unsigned scanForVirtualKey(uint32_t key) {
    static constexpr unsigned letters[]={0x1e,0x30,0x2e,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,0x31,0x18,0x19,0x10,0x13,0x1f,0x14,0x16,0x2f,0x11,0x2d,0x15,0x2c};
    if(key>='A'&&key<='Z')return letters[key-'A'];
    if(key>='0'&&key<='9')return key=='0'?0x0b:key-'1'+2;
    switch(key){
    case 8:return 0x0e;case 9:return 0x0f;case 13:return 0x1c;
    case 16:return 0x2a;case 17:return 0x1d;case 18:return 0x38;
    case 27:return 1;case 32:return 0x39;
    case 0x21:return 0xc9;case 0x22:return 0xd1;case 0x23:return 0xcf;case 0x24:return 0xc7;
    case 0x25:return 0xcb;case 0x26:return 0xc8;case 0x27:return 0xcd;case 0x28:return 0xd0;
    case 0x2d:return 0xd2;case 0x2e:return 0xd3;
    default:return 0;
    }
}
class KeyboardBindings {
    std::array<unsigned,20> scans_{};
public:
    KeyboardBindings(){
        scans_[0]=0x39;scans_[1]=0x1d;scans_[3]=0x2e;scans_[5]=0x13;
        scans_[8]=0x1c;scans_[9]=1;scans_[10]=0xc8;scans_[11]=0xd0;scans_[12]=0xcb;scans_[13]=0xcd;
    }
    // The game's saved action map uses virtual keys, not DirectInput scans:
    // 16-byte header, then 20 {action, value, type, axis} records (NOTES.md).
    bool load(std::istream& stream){
        std::array<uint32_t,84> words{};
        if(!stream.read(reinterpret_cast<char*>(words.data()),sizeof(words))||words[0]!=0x00010002)return false;
        auto next=scans_;std::array<bool,20> seen{};
        for(unsigned i=0;i<20;++i){const auto* row=words.data()+4+i*4;
            if(row[0]>=20||seen[row[0]])return false;seen[row[0]]=true;
            if(row[2]==0){unsigned scan=scanForVirtualKey(row[1]);if(scan)next[row[0]]=scan;}
        }
        scans_=next;return true;
    }
    unsigned scan(unsigned action,unsigned fallback)const{return action<20&&scans_[action]?scans_[action]:fallback;}
};
}
