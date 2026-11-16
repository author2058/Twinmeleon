#include "../src/discovery/d3d12_descriptor_versions.hpp"
#include <barrier>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

static void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
struct CountedMutex {
    std::mutex value;
    inline static std::atomic<unsigned> acquisitions{0};
    inline static thread_local unsigned held=0;
    inline static thread_local unsigned maximum_held=0;
    void lock(){value.lock();++held;maximum_held=std::max(maximum_held,held);acquisitions.fetch_add(1,std::memory_order_relaxed);}
    void unlock(){--held;value.unlock();}
};
int main() {
    using Version=std::shared_ptr<const unsigned>;
    using Catalog=twinmeleon::descriptor_versions::Catalog<Version,CountedMutex>;
    try {
        Catalog catalog;
        auto a=std::make_shared<const unsigned>(1),b=std::make_shared<const unsigned>(2);
        Catalog::CopyScratch retired;
        // Different cached pages: exactly two page acquisitions for 32 slots.
        constexpr std::uintptr_t source=0x900000,destination=0x901000;
        for(unsigned i=0;i<32;++i){catalog.set(source+i*32,a);catalog.set(destination+i*32,b);}
        catalog.get(source);catalog.get(destination);
        auto watch=catalog.watch(destination,32,32);
        CountedMutex::acquisitions=0;
        auto copied=catalog.copy_range(destination,source,32,32,retired);
        const auto separate_locks=CountedMutex::acquisitions.load();
        require(!copied.source_missing && separate_locks==2 && retired.sources.empty() && retired.retired.empty() &&
            CountedMutex::maximum_held==1,"Range copy held two pages together, failed coalescing or retained old versions");
        const auto capacity=std::pair{retired.sources.capacity(),retired.retired.capacity()};
        auto frozen=catalog.get(destination);
        catalog.set(source,b);
        require(catalog.get(destination)==a && frozen==a,"Copied version followed a later source overwrite");
        std::map<unsigned,Version> changed;
        catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==32 && changed[0]==a && changed[31]==a,"Batch publication lost consumer changes");
        catalog.copy_range(destination,source,32,32,retired);
        require(std::pair{retired.sources.capacity(),retired.retired.capacity()}==capacity && retired.sources.empty() && retired.retired.empty(),"Repeated copy allocated new scratch capacity or retained a version");
        changed.clear();catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==1 && changed[0]==b,"Unchanged batch entries dirtied the consumer");

        // The same page needs one lock and preserves the scalar copy order.
        catalog.get(source);CountedMutex::acquisitions=0;
        catalog.copy_range(source+2048,source,32,32,retired);
        const auto same_locks=CountedMutex::acquisitions.load();
        require(same_locks==1 && catalog.get(source+2048)==b && catalog.get(source+2048+31*32)==a,"Same-page copy did not coalesce or changed values");

        // Source/destination page boundaries do not have to line up.
        constexpr std::uintptr_t split_source=0xa00fa0,split_destination=0xb00fe0;
        for(unsigned i=0;i<260;++i)catalog.set(split_source+i*32,(i&1)?a:b);
        auto split_watch=catalog.watch(split_destination,260,32);
        catalog.copy_range(split_destination,split_source,260,32,retired);
        for(unsigned i=0;i<260;++i)require(catalog.get(split_destination+i*32)==((i&1)?a:b),"Cross-page span changed a source value");
        unsigned visited=0;
        catalog.poll(split_watch,[&](unsigned slot,Version value){require(value==((slot&1)?a:b),"Cross-page consumer got an old value");++visited;});
        require(visited==260 && retired.sources.empty() && retired.retired.empty(),"Cross-page publication lost changes or retirement survived the call");
        // Native multi-range traversal may split a single source across calls.
        catalog.copy_range(0xc00000,split_source,3,32,retired);
        catalog.copy_range(0xc01000,split_source+3*32,5,32,retired);
        for(unsigned i=0;i<8;++i)require(catalog.get((i<3?0xc00000+i*32:0xc01000+(i-3)*32))==((i&1)?a:b),"Multi-range continuation copied the wrong offset");

        // Thirty-two discontiguous one-slot ranges in ONE native request must
        // not become thirty-two independently published copies.
        constexpr std::uintptr_t sparse_destination=0x902000;
        catalog.get(source);catalog.get(sparse_destination);
        unsigned source_index=0;
        CountedMutex::acquisitions=0;
        catalog.copy_batch([&](Catalog::CopyAddress& address) {
            if(source_index==32)return false;
            address={source+((source_index*7)%32)*32,sparse_destination+source_index*64};
            ++source_index;return true;
        },32,retired);
        const auto sparse_locks=CountedMutex::acquisitions.load();
        require(sparse_locks==2,"Sparse source ranges were not coalesced within the native request");
        for(unsigned i=0;i<32;++i)require(catalog.get(sparse_destination+i*64)==(i==0?b:a),"Sparse request changed native range order");

        // Mixed source/destination aliasing retains earlier scalar writes.
        catalog.set(0x1200000,a);catalog.set(0x1200020,b);catalog.set(0x1201000,b);
        const std::array<Catalog::CopyAddress,3> alias_steps{{
            {0x1200000,0x1200020},{0x1201000,0x1200040},{0x1200020,0x1200060}}};
        unsigned alias_index=0;
        catalog.copy_batch([&](Catalog::CopyAddress& address) {
            if(alias_index==alias_steps.size())return false;
            address=alias_steps[alias_index++];return true;
        },32,retired);
        require(catalog.get(0x1200060)==a && catalog.get(0x1200040)==b,"Mixed alias sources ignored an earlier write in the request");

        catalog.set(0xd00000,b);catalog.set(0xd00020,b);
        copied=catalog.copy_range(0xd00000,0xe00000,2,32,retired);
        require(copied.source_missing && copied.source==0xe00000 && copied.destination==0xd00000 &&
            !catalog.get(0xd00000) && !catalog.get(0xd00020),"Missing source did not clear destinations or preserve its first location");

        bool destroyed_under_lock=false;
        {Version value(new unsigned(3),[&](const unsigned* p){destroyed_under_lock|=CountedMutex::held!=0;delete p;});catalog.set(0xf01000,std::move(value));}
        catalog.set(0xf00000,a);catalog.set(0xf00020,b);catalog.set(0xf01020,a);
        catalog.copy_range(0xf01000,0xf00000,2,32,retired);
        require(!destroyed_under_lock && retired.sources.empty() && retired.retired.empty(),"An overwritten object was destroyed while a page was locked");

        // Reverse-direction copies touch disjoint entries in the same pages.
        // Neither producer may keep a source page locked during publication.
        constexpr std::uintptr_t left=0x1100000,right=0x1101000;
        for(unsigned i=0;i<32;++i){catalog.set(left+i*32,a);catalog.set(right+2048+i*32,b);}
        std::barrier start(3);
        std::thread first([&]{Catalog::CopyScratch scratch;start.arrive_and_wait();for(unsigned i=0;i<10000;++i)catalog.copy_range(right,left,32,32,scratch);});
        std::thread second([&]{Catalog::CopyScratch scratch;start.arrive_and_wait();for(unsigned i=0;i<10000;++i)catalog.copy_range(left+2048,right+2048,32,32,scratch);});
        start.arrive_and_wait();first.join();second.join();
        require(catalog.get(right)==a && catalog.get(right+31*32)==a && catalog.get(left+2048)==b && catalog.get(left+2048+31*32)==b,"Opposite-direction parallel copies lost an independent write");
        catalog.clear_range(destination,4096);
        require(!catalog.get(destination) && frozen==a,"Heap reuse retained a copied slot or destroyed an immutable snapshot");
        catalog.clear();catalog.set(source,b);catalog.copy_range(destination,source,1,32,retired);
        require(catalog.get(destination)==b && retired.sources.empty() && retired.retired.empty(),"Retirement left a stale cached batch page");
        std::cout<<"{\"twoPageLocksFor32Slots\":"<<separate_locks<<",\"samePageLocksFor32Slots\":"<<same_locks
            <<",\"locksFor32SparseSources\":"<<sparse_locks<<",\"maxSimultaneousPageLocks\":"<<CountedMutex::maximum_held<<",\"crossPageSlots\":260,\"oppositeDirectionCopies\":20000,\"immutableVersions\":true,\"retirementOutsideLocks\":true,\"scratchReused\":true}\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
