#include "../src/discovery/d3d12_replay_table_updates.hpp"
#include "../src/discovery/d3d12_recording_resource_states.hpp"
#include <iostream>
#include <stdexcept>

void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main() {
    using namespace twinmeleon::d3d12_replay_table_updates;
    try {
        constexpr unsigned count=131072;
        Values<bool> mask;mask.resize(count);
        const std::set<unsigned> selected{0,63,64,255,256,16383,16384,count-1};
        for(auto slot:selected)mask.set(slot,true);
        auto frozen_mask=mask;
        std::set<unsigned> visited;mask.for_each_set([&](unsigned slot){visited.insert(slot);});
        require(visited==selected,"Sparse mask skipped a word/page/root boundary");
        const auto stable=mask.identity();mask.set(256,true);
        require(mask.identity()==stable,"Unchanged declaration copied its snapshot");
        mask.set(256,false);mask.set(16384,false);mask.set(4096,true);
        visited.clear();frozen_mask.for_each_set([&](unsigned slot){visited.insert(slot);});
        require(visited==selected && frozen_mask[256] && !mask[256],"Declaration update changed recorded drawing");
        for(auto slot:selected)mask.set(slot,false);mask.set(4096,false);
        visited.clear();mask.for_each_set([&](unsigned slot){visited.insert(slot);});
        require(visited.empty(),"Last cleared bit retained a nonempty page");
        Values<bool,65> unaligned;unaligned.resize(131);unaligned.set(64,true);unaligned.set(65,true);unaligned.set(130,true);
        visited.clear();unaligned.for_each_set([&](unsigned slot){visited.insert(slot);});
        require(visited==std::set<unsigned>{64,65,130},"Partial page changed slot indices");
        Values<unsigned> values;values.resize(count);
        for(unsigned i=0;i<count;++i)values.set(i,i+1);
        const auto old=values;const auto old_root=old.identity();
        const auto untouched=old.page_identity(4000),changed=old.page_identity(9000);
        values.set(9000,42);
        require(old.identity()==old_root && old[9000]==9001 && values[9000]==42,"Recorded table snapshot changed");
        require(values.page_identity(4000)==untouched && values.page_identity(9000)!=changed,"Single-slot update copied unrelated pages");
        auto first=std::make_shared<Changes>();*first={0x100000,count,32,{}};
        auto overlapping=std::make_shared<Changes>();*overlapping={0x100000+32*8990,32,32,{}};
        auto unrelated=std::make_shared<Changes>();*unrelated={0x900000,16,32,{}};
        Notifications notifications;notifications.watch(first);notifications.watch(overlapping);notifications.watch(unrelated);
        notifications.changed(0x100000+32*9000);
        notifications.changed(0x100000+32*9000);
        notifications.changed(0x100001+32*9000);
        require(first->slots==std::set<std::uint32_t>{9000} && overlapping->slots==std::set<std::uint32_t>{10} && unrelated->slots.empty(),"Exact descriptor changes were not isolated/deduplicated");
        overlapping.reset();notifications.changed(0x100000+32*9001);notifications.prune();
        require(first->slots.size()==2,"Expired subscriber interfered with a live table");
        first->slots.clear();notifications.changed(0x100000+std::uintptr_t(count)*32);
        require(first->slots.empty(),"Range endpoint dirtied a slot outside the table");
        struct ResourceLess {
            std::shared_ptr<unsigned> calls;
            bool operator()(int* a,int* b)const{++*calls;return std::less<int*>{}(a,b);}
        };
        int a=0,b=0,c=0;auto index_lookups=std::make_shared<unsigned>(0);
        std::map<int*,std::set<unsigned>,ResourceLess> links(ResourceLess{index_lookups});
        links[&a]={7,99};links[&b]={7};*index_lookups=0;
        update_resource_links(links,7U,&a,&b,&a,&b);
        update_resource_links(links,7U,&a,&b,&b,&a);
        require(*index_lookups==0,"Unchanged or reordered resource membership touched the reverse index");
        update_resource_links(links,7U,&a,&b,&a,&c);
        require(links[&a]==std::set<unsigned>{7,99} && !links.contains(&b) && links[&c]==std::set<unsigned>{7},"Resource replacement lost a neighbour or retained a retired member");
        update_resource_links(links,7U,&a,&c,static_cast<int*>(nullptr),static_cast<int*>(nullptr));
        require(links.size()==1 && links[&a]==std::set<unsigned>{99},"Clearing a descriptor removed another descriptor's resource link");
        update_resource_links(links,7U,static_cast<int*>(nullptr),static_cast<int*>(nullptr),&a,&a);
        update_resource_links(links,7U,&a,&a,&b,&b);
        require(links[&a]==std::set<unsigned>{99} && links[&b]==std::set<unsigned>{7},"Resource/counter alias changed membership more than once");
        update_resource_links(links,7U,&b,&b,static_cast<int*>(nullptr),static_cast<int*>(nullptr));
        require(links.size()==1 && links[&a]==std::set<unsigned>{99},"Final reverse index did not retain its unrelated descriptor");
        struct CountedLess {
            std::shared_ptr<std::size_t> calls;
            bool operator()(const std::pair<ID3D12Resource*,UINT>& a,const std::pair<ID3D12Resource*,UINT>& b)const {
                ++*calls;if(a.first!=b.first)return std::less<ID3D12Resource*>{}(a.first,b.first);return a.second<b.second;
            }
        };
        auto compares=std::make_shared<std::size_t>(0);
        std::map<std::pair<ID3D12Resource*,UINT>,unsigned,CountedLess> states(CountedLess{compares});
        for(unsigned i=1;i<=65536;++i)states[{reinterpret_cast<ID3D12Resource*>(std::uintptr_t(i)*256),0}]=i;
        auto* target=reinterpret_cast<ID3D12Resource*>(std::uintptr_t(30000)*256);
        states[{target,1}]=7;states[{target,UINT_MAX}]=8;*compares=0;
        twinmeleon::d3d12_recording_resource_states::erase_resource(states,target);
        require(*compares<100 && states.size()==65535,"Resource update scanned the whole state table");
        require(states.contains({reinterpret_cast<ID3D12Resource*>(std::uintptr_t(29999)*256),0}) &&
            states.contains({reinterpret_cast<ID3D12Resource*>(std::uintptr_t(30001)*256),0}),"Neighbour resource states changed");
        states[{target,UINT_MAX}]=D3D12_RESOURCE_STATE_COMMON;
        D3D12_RESOURCE_STATES current{};*compares=0;
        require(twinmeleon::d3d12_recording_resource_states::uniform(states,target,&current) && current==D3D12_RESOURCE_STATE_COMMON && *compares<100,"Uniform state query scanned the resource table");
        states[{target,1}]=D3D12_RESOURCE_STATE_COPY_DEST;*compares=0;
        require(!twinmeleon::d3d12_recording_resource_states::uniform(states,target,&current) && *compares<100,"Mixed subresources were treated as uniform or scanned");
        require(twinmeleon::d3d12_recording_resource_states::resolve(states,target,1,&current) && current==D3D12_RESOURCE_STATE_COPY_DEST,"Exact submitted subresource override was lost");
        require(twinmeleon::d3d12_recording_resource_states::resolve(states,target,2,&current) && current==D3D12_RESOURCE_STATE_COMMON,"Submitted ALL fallback was lost");
        require(!twinmeleon::d3d12_recording_resource_states::resolve(states,reinterpret_cast<ID3D12Resource*>(std::uintptr_t(9999999)),0,&current),"Missing resource state was invented");
        std::cout<<"{\"slots\":131072,\"singlePageCopy\":true,\"oldVersionPreserved\":true,\"exactNotifications\":true,\"overlappingTables\":true,\"expiredSubscribers\":true,\"resourceScopedErase\":true,\"stateTableSize\":65536,\"unchangedResourceIndexUntouched\":true,\"resourceCounterAliasing\":true,\"neighbourLinksPreserved\":true}\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
