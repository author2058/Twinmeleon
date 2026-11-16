#include "../src/discovery/descriptor_index_table.hpp"
#include "../src/discovery/capture_writeback_policy.hpp"
#include <cstdlib>
#include <iostream>
#include <unordered_map>
#include <random>
#include <limits>

namespace {
struct entry { std::size_t cpu_handle=0; unsigned state=0; unsigned value=0; };
using table = twinmeleon::descriptor_index_table<entry>;
void require(bool ok) { if (!ok) { std::cerr << "descriptor index invariant failed\n"; std::exit(1); } }
std::size_t locate(const table &t, std::size_t key) {
    auto at=table::hash(key)&(t.size()-1);
    for (std::size_t n=0;n<t.size();++n) {
        if (!t[at].state || t[at].cpu_handle==key) return at;
        at=(at+1)&(t.size()-1);
    }
    require(false); return 0;
}
}
void run_descriptor_index_table_tests() {
    using twinmeleon::capture_writeback_enabled;
    require(capture_writeback_enabled(true, false, false));
    require(!capture_writeback_enabled(true, true, false));
    require(!capture_writeback_enabled(true, false, true));
    require(!capture_writeback_enabled(true, true, true));
    // End/failure/cancel leaves active states; restore only the requested value.
    require(capture_writeback_enabled(true, false, false));
    require(!capture_writeback_enabled(false, false, false));
    require(!capture_writeback_enabled(false, true, false));
    require(!capture_writeback_enabled(false, false, true));
    table t(8);
    std::unordered_map<std::size_t,unsigned> reference;
    auto insert=[&](std::size_t key,unsigned value) {
        auto at=locate(t,key);
        if (!t[at].state && reference.size()>=t.size()/2) { t.grow(); at=locate(t,key); }
        t[at]={key,1,value}; reference[key]=value;
    };
    // Exercise wraparound collision-chain deletion, including a zero key.
    for (std::size_t key=0;reference.size()<4;++key)
        if ((table::hash(key)&7)==7) insert(key,static_cast<unsigned>(key));
    const auto removed=t[7].cpu_handle;
    t.erase(7); reference.erase(removed);
    for (auto [key,value]:reference) { const auto &e=t[locate(t,key)]; require(e.state==1 && e.value==value); }
    insert(0,42);
    // More valid records than the old fixed 32768 limit; all must survive growth.
    for (std::size_t key=1;key<=70000;++key) insert(key,static_cast<unsigned>(key));
    require(t.size()>=262144);
    std::mt19937 random(731);
    for (unsigned i=0;i<300000;++i) {
        const std::size_t key=random()%100000;
        if (random()&1) insert(key,i);
        else { const auto at=locate(t,key); if(t[at].state) t.erase(at); reference.erase(key); }
        const auto at=locate(t,key);
        const auto expected=reference.find(key);
        require((t[at].state==1)==(expected!=reference.end()));
        if(expected!=reference.end()) require(t[at].value==expected->second);
    }
    std::size_t count=0;
    for(const auto &e:t) { require(e.state==0 || e.state==1); if(e.state) ++count; }
    require(count==reference.size());
    for(auto [key,value]:reference) { const auto &e=t[locate(t,key)]; require(e.state==1 && e.value==value); }
}
