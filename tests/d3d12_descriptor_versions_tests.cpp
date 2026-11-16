#include "../src/discovery/d3d12_descriptor_versions.hpp"
#include "../src/discovery/d3d12_descriptor_addresses.hpp"
#include <barrier>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

static void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
int main() {
    using Version=std::shared_ptr<const unsigned>;
    using Catalog=twinmeleon::descriptor_versions::Catalog<Version>;
    try {
        twinmeleon::descriptor_addresses::Directory addresses;
        require(addresses.cpu(0x100100)==0x100100,"Empty alias directory changed a native address");
        addresses.set({0x100000,0x400000,4096,0x800000,0x900000});
        require(addresses.cpu(0x100100)==0x400100 && addresses.cpu(0x101000)==0x101000,"Positive/negative CPU interval invalidation failed");
        require(addresses.gpu(0x800100)==0x900100,"GPU alias translation changed");
        std::barrier alias_order(2);
        std::uintptr_t observed=0;
        std::thread alias_reader([&]{addresses.cpu(0x100100);alias_order.arrive_and_wait();alias_order.arrive_and_wait();observed=addresses.cpu(0x100100);});
        alias_order.arrive_and_wait();addresses.set({0x100000,0x500000,4096,0,0});alias_order.arrive_and_wait();alias_reader.join();
        require(observed==0x500100,"Cross-thread cache retained replaced alias");
        addresses.set({0x102000,0x600000,4096,0,0});
        require(addresses.cpu(0x101fff)==0x101fff && addresses.cpu(0x102000)==0x600000 && addresses.cpu(0x103000)==0x103000,"Cached hole crossed an alias boundary");
        addresses.clear();require(addresses.cpu(0x100100)==0x100100,"Clear retained translated interval");
        Catalog catalog;
        auto a=std::make_shared<const unsigned>(1),b=std::make_shared<const unsigned>(2);
        auto watch=catalog.watch(0x100000,256,32);
        catalog.set(0x100000,a);
        const auto frozen=catalog.get(0x100000);
        std::barrier order(2);
        std::thread copy([&]{order.arrive_and_wait();catalog.set(0x101000,catalog.get(0x100000));order.arrive_and_wait();});
        order.arrive_and_wait();order.arrive_and_wait();catalog.set(0x100000,b);copy.join();
        require(catalog.get(0x101000)==a && catalog.get(0x100000)==b && frozen==a,"Cross-thread copy or retained version changed after overwrite");
        std::map<unsigned,Version> changed;
        catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==2 && changed[0]==b && changed[128]==a,"First pull lost exact source/destination versions");
        changed.clear();catalog.set(0x100000,b);
        catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.empty(),"Publishing identical immutable version dirtied the table");
        catalog.set(0x100000,{});catalog.set(0x100020,a);catalog.set(0x100020,b);
        catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==2 && !changed[0] && changed[1]==b,"Clear or coalesced last write was lost");
        auto overlapping=catalog.watch(0x100020,16,32);
        catalog.set(0x100020,a);changed.clear();
        catalog.poll(overlapping,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==1 && changed[0]==a,"Overlapping consumer lost its independent cursor");
        changed.clear();catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==1 && changed[1]==a,"One consumer consumed another consumer's changes");
        constexpr unsigned writers=6,iterations=10000;
        std::array<std::thread,writers> threads;
        for(unsigned worker=0;worker<writers;++worker)threads[worker]=std::thread([&,worker]{
            for(unsigned i=0;i<iterations;++i)catalog.set(0x200000+std::uintptr_t(worker)*4096+std::uintptr_t(i%128)*32,((i/128)&1)?a:b);
        });
        for(auto& thread:threads)thread.join();
        for(unsigned worker=0;worker<writers;++worker)
            require(catalog.get(0x200000+std::uintptr_t(worker)*4096+std::uintptr_t((iterations-1)%128)*32)==(((iterations-1)/128)&1?a:b),"Independent page publication lost a write");
        auto dense=catalog.watch(0x300000,2048,1);
        for(unsigned i=0;i<2048;++i)catalog.set(0x300000+i,a);
        // Touch the newest, oldest and middle nodes after several map rehashes.
        for(unsigned i:{2047U,0U,1024U,0U,2047U}) {
            catalog.set(0x300000+i,b);catalog.set(0x300000+i,a);
        }
        unsigned visited=0;
        catalog.poll(dense,[&](unsigned,Version value){require(value==a,"Reordered node lost its latest value");++visited;});
        require(visited==2048,"Rehash or node relocation broke the change chain");
        catalog.set(0x300000+1024,b);catalog.set(0x300000,b);visited=0;
        catalog.poll(dense,[&](unsigned,Version value){require(value==b,"Incremental pull returned a stale version");++visited;});
        require(visited==2,"Incremental pull revisited unchanged entries");
        // These unaligned addresses share a direct-mapped node index entry.
        constexpr std::uintptr_t indexed=0x380000;
        catalog.set(indexed+1,a);catalog.set(indexed+128,b);
        for(unsigned i=0;i<1000;++i) {
            require(catalog.get(indexed+1)==a && catalog.get(indexed+128)==b,"Node index collision returned a different address");
            catalog.set(indexed+1,((i&1)?a:b));
            require(catalog.get(indexed+1)==((i&1)?a:b),"Colliding node index lost an immediate publication");
            catalog.set(indexed+1,a);
        }
        const auto entries_before_missing=catalog.size();
        require(!catalog.get(indexed+2) && catalog.size()==entries_before_missing,"Node lookup created a missing source slot");
        catalog.set(indexed+2,b);require(catalog.get(indexed+2)==b,"A previous index miss concealed a new source version");
        const auto indexed_snapshot=catalog.get(indexed+128);
        catalog.clear_range(indexed,4096);
        require(!catalog.get(indexed+1) && !catalog.get(indexed+128) && indexed_snapshot==b,"Range clear retained an indexed version or retired a snapshot");
        std::map<std::uintptr_t,Version> adopted;
        catalog.visit([&](auto address,const Version& value){if(value)adopted[address]=value;});
        require(adopted.at(0x100020)==a && adopted.at(0x101000)==a,"Consumer handoff lost the current copied version");
        catalog.clear_range(0x100000,4096);changed.clear();
        catalog.poll(watch,[&](unsigned slot,Version value){changed[slot]=std::move(value);});
        require(changed.size()==1 && !changed[1] && catalog.get(0x101000)==a && frozen==a,"New heap inherited old slots or destroyed the adjacent/in-flight version");
        catalog.clear();require(!catalog.get(0x100020) && frozen==a,"Retirement kept stale live catalog or destroyed in-flight snapshot");
        catalog.set(0x100020,b);require(catalog.get(0x100020)==b,"Reused address inherited retired page cache");
        std::barrier retirement(2);
        Version after_clear;
        std::thread retained_cache([&]{
            require(catalog.get(0x100020)==b,"Worker failed to cache the old page");
            retirement.arrive_and_wait();retirement.arrive_and_wait();
            after_clear=catalog.get(0x100020);
        });
        retirement.arrive_and_wait();catalog.clear();catalog.set(0x100020,a);
        retirement.arrive_and_wait();retained_cache.join();
        require(after_clear==a,"Cross-thread retirement reused a stale cached page");
        std::weak_ptr<const unsigned> retired;
        {auto value=std::make_shared<const unsigned>(3);retired=value;catalog.set(0x700000,value);catalog.get(0x700000);}
        catalog.clear();require(retired.expired(),"Thread-local page cache retained retired descriptor resources");
        std::cout<<"{\"crossThreadCopyVersion\":true,\"immutableSnapshots\":true,\"coalescedChanges\":true,\"independentConsumers\":true,\"parallelWrites\":60000,\"clearAndAddressReuse\":true}\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
