#include <d3d12.h>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <optional>
#include <memory>
#include <new>
#include <stdexcept>

// The production declaration is used directly; only pointed-to types are inert.
namespace descriptor_mirrors { struct Pool { struct Slot {}; }; }
struct ResourceLifetime { std::atomic<bool> retired{false}; };
#include "../src/discovery/d3d12_downstream_view.inl"

struct Counts { unsigned allocations=0,frees=0;std::size_t bytes=0; };
static thread_local bool measuring=false;
static thread_local Counts counts;
void* operator new(std::size_t bytes) {
    auto* value=std::malloc(bytes?bytes:1);
    if(!value)throw std::bad_alloc();
    if(measuring){++counts.allocations;counts.bytes+=bytes;}
    return value;
}
void operator delete(void* value) noexcept {if(measuring && value)++counts.frees;std::free(value);}
void operator delete(void* value,std::size_t) noexcept {::operator delete(value);}
static void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
template<class Action> Counts measure(Action action) {
    counts={};
    struct Scope {Scope(){measuring=true;}~Scope(){measuring=false;}};
    {Scope scope;action();}
    return counts;
}
int main() {
    try {
        // Missing footprint remains an explicit empty selection, not nullptr/all.
        require(View{}.writes().empty(),"An absent write footprint is not empty");
        const auto local=measure([]{View value;value.kind=2;});
        require(!local.allocations && !local.frees,"An empty read-only View allocated a range");
        const auto publication=measure([]{View value;value.kind=2;auto published=std::make_shared<View>(std::move(value));published.reset();});
        require(publication.allocations==1 && publication.frees==1,"Read-only publication allocated more than its View/control block");

        View writable;writable.kind=3;writable.write_parts=View::WriteParts{{3,D3D12_RESOURCE_STATE_UNORDERED_ACCESS},{5,D3D12_RESOURCE_STATE_RENDER_TARGET}};
        auto published=std::make_shared<View>(std::move(writable));
        bool independent=false;
        const auto copying=measure([&]{View copied=*published;independent=&copied.writes()!=&published->writes() && copied.writes().at(3)==D3D12_RESOURCE_STATE_UNORDERED_ACCESS;});
        require(independent && copying.allocations==copying.frees,"Copying a View changed its value footprint or leaked its range");
        View frozen=*published;published.reset();
        require(frozen.writes().at(5)==D3D12_RESOURCE_STATE_RENDER_TARGET,"Retirement invalidated a copied write footprint");
        View empty_write;empty_write.write_parts.emplace();
        require(empty_write.writes().empty(),"An explicit empty footprint changed meaning");
        std::printf("{\"emptyViewAllocations\":%u,\"readOnlyPublicationAllocations\":%u,\"readOnlyPublicationBytes\":%zu,\"viewCopyAllocations\":%u,\"valueFootprint\":true,\"snapshotRetirement\":true,\"emptySelectionPreserved\":true}\n",local.allocations,publication.allocations,publication.bytes,copying.allocations);
    }catch(const std::exception& error){std::fprintf(stderr,"%s\n",error.what());return 1;}
}
