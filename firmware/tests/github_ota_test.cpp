#include "github_ota.h"
#include <cassert>
#include <iostream>
using namespace GithubOta;
int main() {
    const std::string h(64, 'a');
    auto record = [&](std::string version, std::string env, std::string size) {
        return "OH1|" + env + "|" + version + "|18|301|399|22000|" + h + "|3072|" + h + "|" + size + "|" + h + "|" + h + h;
    };
    Target t{"ethermesh_1w_v3", "v1.9.9", 18, 302, 1100000};
    auto good = record("v1.10.0",t.env,"1000000");
    Manifest m;
    assert(parse(good,t,m));
    assert(m.size==1000000 && m.sha==h && m.bootSize==22000);
    for(auto bad:{"v1.9.9","v1.9.8","v1.10.0-rc1","v01.11.0","v1.20.0 ","v1.2","v2.1.1.2","v1.900000000000.0"})
        assert(!parse(record(bad,t.env,"1000000"),t,m));
    for(auto env:{"ethermesh_1w","esp32_p4_nano_v3","ethermesh_duo",""})assert(!parse(record("v1.10.0",env,"1000000"),t,m));
    for(auto size:{"-1","","0","1100001","01000000","4294967297","12x"})assert(!parse(record("v1.10.0",t.env,size),t,m));
    assert(!parse(good+"x",t,m) && !parse(good.substr(0,good.size()-1),t,m));
    t.revision=199;assert(!parse(good,t,m));t.revision=302;t.chip=9;assert(!parse(good,t,m));
    std::cout<<"OTA target, numeric version, bounds and malformed metadata PASS\n";
}
