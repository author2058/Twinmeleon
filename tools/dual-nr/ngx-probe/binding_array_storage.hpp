#pragma once
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <type_traits>
#include <vector>

// Immutable binding payloads share a recording lease. Reset reuses memory only
// after every copied binding/tape has released that generation.
namespace ngx_binding_arrays {
class Storage {
    struct Block { std::unique_ptr<std::byte[]> data; size_t bytes; };
    std::vector<Block> blocks_;
    size_t block_=0,offset_=0;
public:
    void Reset() noexcept {block_=offset_=0;}
    void* Allocate(size_t bytes,size_t alignment) {
        for(;;){
            if(block_==blocks_.size()){
                const size_t capacity=std::max(size_t{4096},bytes+alignment-1);
                blocks_.push_back({std::make_unique<std::byte[]>(capacity),capacity});
            }
            auto& block=blocks_[block_];
            const size_t aligned=(offset_+alignment-1)&~(alignment-1);
            if(aligned<=block.bytes && bytes<=block.bytes-aligned){
                offset_=aligned+bytes;return block.data.get()+aligned;
            }
            ++block_;offset_=0;
        }
    }
};
template<class T> struct Saved {
    std::shared_ptr<Storage> owner;
    const T* values=nullptr;
    size_t count=0;
    const T* data()const noexcept{return values;}
    size_t size()const noexcept{return count;}
    bool empty()const noexcept{return !count;}
};
class Cache {
    std::shared_ptr<Storage> storage_;
public:
    void Reset() noexcept {
        if(storage_ && storage_.use_count()==1)storage_->Reset();
        else storage_.reset();
    }
    template<class T> Saved<T> Copy(size_t count,const T* data) {
        static_assert(std::is_trivially_copyable_v<T>);
        static_assert(alignof(T)<=alignof(std::max_align_t));
        if(!data || !count)return {};
        if(!storage_)storage_=std::make_shared<Storage>();
        auto* values=static_cast<T*>(storage_->Allocate(count*sizeof(T),alignof(T)));
        std::memcpy(values,data,count*sizeof(T));
        return {storage_,values,count};
    }
};
}
