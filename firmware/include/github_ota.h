#pragma once
// Signed, canonical ASCII metadata. All lengths in bytes; revisions in IDF units.
#include <cstdint>
#include <string>

namespace GithubOta {
using std::string;
struct Target {
    string env, version;
    uint32_t chip, revision, room;
};
struct Manifest {
    string version, bootSha, tableSha, sha, signature;
    uint32_t size=0, bootSize=0, tableSize=0;
};
inline bool decimal(const string& s, uint32_t& v) {
    if (s.empty() || s.size()>8 || (s.size()>1 && s[0]=='0')) return false;
    v=0;
    for(char c:s) {
        if(c<'0' || c>'9') return false;
        v=v*10+(c-'0');
    }
    return true;
}
inline bool version(const string& s, uint32_t (&v)[3]) {
    if(s.empty() || s[0]!='v') return false;
    size_t start=1;
    for(unsigned i=0;i<3;i++) {
        size_t end=s.find('.',start);
        if((i<2)==(end==string::npos) || !decimal(s.substr(start,end-start),v[i])) return false;
        start=end+1;
    }
    return true;
}
inline bool newer(const string& target, const string& running) {
    uint32_t a[3],b[3];
    if(!version(target,a) || !version(running,b)) return false;
    for(int i=0;i<3;i++) if(a[i]!=b[i]) return a[i]>b[i];
    return false;
}
inline bool hex(const string& s, size_t length) {
    return s.size()==length && s.find_first_not_of("0123456789abcdef")==string::npos;
}
inline bool parse(const string& line, const Target& t, Manifest& m) {
    if(line.size()>512 || t.env.empty()) return false;
    string f[13];
    size_t pos=0;
    for(unsigned i=0;i<13;i++) {
        const auto end=line.find('|',pos);
        if((i<12)==(end==string::npos)) return false;
        f[i]=line.substr(pos,end-pos);
        pos=end+1;
    }
    uint32_t chip,lo,hi;
    if(f[0]!="OH1" || f[1]!=t.env || !newer(f[2],t.version) || !decimal(f[3],chip) || chip!=t.chip ||
       !decimal(f[4],lo) || !decimal(f[5],hi) || lo>t.revision || hi<t.revision || hi>65535 ||
       !decimal(f[6],m.bootSize) || m.bootSize<32 || m.bootSize>32768 || !hex(f[7],64) ||
       !decimal(f[8],m.tableSize) || m.tableSize<32 || m.tableSize>4096 || !hex(f[9],64) ||
       !decimal(f[10],m.size) || m.size<256 || m.size>t.room || !hex(f[11],64) || !hex(f[12],128)) return false;
    if(chip==18 && !((lo==1 && hi==199) || (lo==301 && hi==399))) return false;
    m.version=f[2]; m.bootSha=f[7]; m.tableSha=f[9]; m.sha=f[11]; m.signature=f[12];
    return true;
}
} // namespace GithubOta
