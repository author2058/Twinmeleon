#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <vector>
#include <algorithm>
#include <bit>

namespace twinmeleon::d3d12_replay_table_updates {
// Descriptor versions can change without changing their resource membership.
// Update only the difference between the old/new resource and counter pairs.
template<class Index,class Slot,class Resource> void update_resource_links(Index& index,Slot slot,
    Resource* before,Resource* before_counter,Resource* after,Resource* after_counter) {
    const auto detach=[&](Resource* resource) {
        if(!resource || resource==after || resource==after_counter)return;
        const auto found=index.find(resource);if(found==index.end())return;
        found->second.erase(slot);if(found->second.empty())index.erase(found);
    };
    const auto attach=[&](Resource* resource) {
        if(resource && resource!=before && resource!=before_counter)index[resource].insert(slot);
    };
    detach(before);if(before_counter!=before)detach(before_counter);
    attach(after);if(after_counter!=after)attach(after_counter);
}
// CPU metadata snapshots share unchanged pages. A changed descriptor copies
// only its page; recorded drawings keep their previous immutable version.
template<class T, std::size_t PageSize=256> class Values {
    using Page=std::array<T,PageSize>;
    struct Root {std::size_t size=0;std::vector<std::shared_ptr<Page>> pages;};
    std::shared_ptr<Root> root_;
public:
    void resize(std::size_t size) {
        root_=std::make_shared<Root>();root_->size=size;
        root_->pages.resize((size+PageSize-1)/PageSize);
        for(auto& page:root_->pages)page=std::make_shared<Page>();
    }
    std::size_t size()const noexcept{return root_?root_->size:0;}
    bool empty()const noexcept{return size()==0;}
    const T& operator[](std::size_t index)const{return (*root_->pages[index/PageSize])[index%PageSize];}
    void set(std::size_t index,const T& value) {
        if(root_.use_count()!=1)root_=std::make_shared<Root>(*root_);
        auto& page=root_->pages[index/PageSize];
        if(page.use_count()!=1)page=std::make_shared<Page>(*page);
        (*page)[index%PageSize]=value;
    }
    const void* identity()const noexcept{return root_.get();}
    const void* page_identity(std::size_t index)const{return root_->pages[index/PageSize].get();}
};
// A declaration mask is sparse even when its bindless table is large. Preserve
// the same copy-on-write snapshot contract, with an index of nonempty pages so
// each draw visits used slots instead of scanning all unreferenced descriptors.
template<std::size_t PageSize> class Values<bool,PageSize> {
    static constexpr std::size_t words=(PageSize+63)/64;
    using Page=std::array<std::uint64_t,words>;
    struct Root {
        std::size_t size=0;
        std::vector<std::shared_ptr<Page>> pages;
        std::vector<std::uint64_t> nonempty;
    };
    std::shared_ptr<Root> root_;
public:
    void resize(std::size_t size) {
        root_=std::make_shared<Root>();root_->size=size;
        root_->pages.resize((size+PageSize-1)/PageSize);
        root_->nonempty.resize((root_->pages.size()+63)/64);
        for(auto& page:root_->pages)page=std::make_shared<Page>();
    }
    std::size_t size()const noexcept{return root_?root_->size:0;}
    bool empty()const noexcept{return size()==0;}
    bool operator[](std::size_t index)const {
        return ((*root_->pages[index/PageSize])[(index%PageSize)/64]>>(index%PageSize%64))&1;
    }
    void set(std::size_t index,bool value) {
        if((*this)[index]==value)return;
        if(root_.use_count()!=1)root_=std::make_shared<Root>(*root_);
        const auto p=index/PageSize;
        auto& page=root_->pages[p];
        if(page.use_count()!=1)page=std::make_shared<Page>(*page);
        auto& word=(*page)[(index%PageSize)/64];
        const auto mask=std::uint64_t{1}<<(index%PageSize%64);
        if(value)word|=mask;else word&=~mask;
        std::uint64_t any=0;for(auto bits:*page)any|=bits;
        const auto page_mask=std::uint64_t{1}<<(p%64);
        if(any)root_->nonempty[p/64]|=page_mask;else root_->nonempty[p/64]&=~page_mask;
    }
    template<class Receiver> void for_each_set(Receiver receive)const {
        if(!root_)return;
        for(std::size_t group=0;group<root_->nonempty.size();++group) {
            auto pages=root_->nonempty[group];
            while(pages) {
                const auto p=group*64+std::countr_zero(pages);pages&=pages-1;
                const auto& page=*root_->pages[p];
                for(std::size_t w=0;w<words;++w) {
                    auto slots=page[w];
                    while(slots) {
                        const auto index=p*PageSize+w*64+std::countr_zero(slots);slots&=slots-1;
                        receive(static_cast<std::uint32_t>(index));
                    }
                }
            }
        }
    }
    const void* identity()const noexcept{return root_.get();}
    const void* page_identity(std::size_t index)const{return root_->pages[index/PageSize].get();}
};
struct Changes {
    std::uintptr_t first=0;std::uint32_t count=0,stride=0;
    std::set<std::uint32_t> slots;
    void mark(std::uintptr_t address) {
        if(address<first || !stride)return;
        const auto bytes=address-first;
        if(bytes%stride==0 && bytes/stride<count)slots.insert(static_cast<std::uint32_t>(bytes/stride));
    }
};
// This is an address lookup index, not a descriptor-count limit. Creation and
// copy callbacks visit only subscribers overlapping the written address.
class Notifications {
    static constexpr std::uintptr_t page_bytes=4096;
    std::map<std::uintptr_t,std::vector<std::weak_ptr<Changes>>> pages_;
public:
    void watch(const std::shared_ptr<Changes>& changes) {
        if(!changes->count)return;
        const auto last=changes->first+std::uintptr_t(changes->count-1)*changes->stride;
        for(auto page=changes->first/page_bytes;page<=last/page_bytes;++page) {
            auto& watchers=pages_[page];
            std::erase_if(watchers,[](const auto& weak){return weak.expired();});
            watchers.push_back(changes);
        }
    }
    void changed(std::uintptr_t address) {
        const auto found=pages_.find(address/page_bytes);if(found==pages_.end())return;
        auto& watchers=found->second;
        for(auto it=watchers.begin();it!=watchers.end();) {
            if(auto changes=it->lock()){changes->mark(address);++it;}else it=watchers.erase(it);
        }
        if(watchers.empty())pages_.erase(found);
    }
    void clear(){pages_.clear();}
    void prune() {
        for(auto it=pages_.begin();it!=pages_.end();) {
            std::erase_if(it->second,[](const auto& weak){return weak.expired();});
            if(it->second.empty())it=pages_.erase(it);else ++it;
        }
    }
};
}
