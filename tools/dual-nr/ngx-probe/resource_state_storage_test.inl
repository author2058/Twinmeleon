namespace resource_state_storage_test {
inline size_t allocations=0;
template<class T> struct Allocator {
    using value_type=T;
    Allocator()=default;
    template<class U> Allocator(const Allocator<U>&){}
    T* allocate(size_t count){allocations+=count;return std::allocator<T>{}.allocate(count);}
    void deallocate(T* value,size_t count){std::allocator<T>{}.deallocate(value,count);}
    template<class U> bool operator==(const Allocator<U>&)const noexcept{return true;}
};
// COM-prefix mock: the tested state bookkeeping invokes only AddRef/Release.
struct Resource final:IUnknown {
    ULONG references=1,adds=0,releases=0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**)override{return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef()override{++adds;return ++references;}
    ULONG STDMETHODCALLTYPE Release()override{++releases;return --references;}
};
inline void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
}
void ResourceStateStorageTest(){
    using namespace resource_state_storage_test;
    using namespace twinmeleon::d3d12_recording_resource_states;
    Resource a,b;auto* resource=reinterpret_cast<ID3D12Resource*>(&a);auto* other=reinterpret_cast<ID3D12Resource*>(&b);
    constexpr UINT all=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    using Key=std::pair<ID3D12Resource*,UINT>;
    using Value=std::pair<const Key,D3D12_RESOURCE_STATES>;
    std::map<Key,D3D12_RESOURCE_STATES,std::less<Key>,Allocator<Value>> counted;
    auto [base,inserted]=retain_all(counted,resource);
    Require(inserted,"missing ALL node was not inserted");base->second=D3D12_RESOURCE_STATE_COMMON;
    const auto warmed=allocations;
    for(unsigned i=0;i<10000;++i){auto value=retain_all(counted,resource);Require(!value.second,"ALL node replaced");value.first->second=(i%2)?D3D12_RESOURCE_STATE_COPY_SOURCE:D3D12_RESOURCE_STATE_COMMON;}
    Require(allocations==warmed,"warm ALL update still allocated");
    counted[{resource,2}]=D3D12_RESOURCE_STATE_COPY_DEST;
    counted[{other,0}]=D3D12_RESOURCE_STATE_COPY_SOURCE;
    auto result=retain_all(counted,resource);
    Require(!result.second && result.first==base && counted.count({resource,2})==0 && counted.count({other,0})==1,"ALL failed to clear only its own overrides");
    counted.erase({resource,all});counted[{resource,1}]=D3D12_RESOURCE_STATE_COPY_DEST;
    Require(retain_all(counted,resource).second && !counted.count({resource,1}),"override-only resource failed to acquire ALL");

    continuation::State recording;
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource=resource;barrier.Transition.Subresource=all;
    barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_DEST;
    continuation::TrackBarriers(recording,1,&barrier);
    Require(a.adds==1 && a.references==2,"recording did not retain initial resource");
    for(unsigned i=0;i<10000;++i){barrier.Transition.StateAfter=(i%2)?D3D12_RESOURCE_STATE_COPY_SOURCE:D3D12_RESOURCE_STATE_COPY_DEST;continuation::TrackBarriers(recording,1,&barrier);}
    Require(a.adds==1 && !a.releases && recording.resources.at({resource,all}).state==D3D12_RESOURCE_STATE_COPY_SOURCE,"ALL update churned ownership or lost changed state");
    barrier.Transition.Subresource=1;continuation::TrackBarriers(recording,1,&barrier);
    Require(a.adds==2 && recording.resources.size()==2,"partial override missing");
    continuation::TrackBarriers(recording,1,&barrier);
    Require(a.adds==2 && !a.releases,"partial update churned ownership");
    barrier.Transition.Subresource=all;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    continuation::TrackBarriers(recording,1,&barrier);
    Require(recording.resources.size()==1 && a.releases==1 && a.references==2,"ALL override retirement changed");
    barrier.Flags=D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_DEST;
    continuation::TrackBarriers(recording,1,&barrier);
    Require(recording.resources.at({resource,all}).state==D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,"BEGIN_ONLY became committed state");
    barrier.Flags=D3D12_RESOURCE_BARRIER_FLAG_END_ONLY;continuation::TrackBarriers(recording,1,&barrier);
    Require(recording.resources.at({resource,all}).state==D3D12_RESOURCE_STATE_COPY_DEST,"END_ONLY state missing");
    recording.resources.clear();Require(a.references==1,"recording reference leaked");

    const auto previous=std::move(continuation::submitted_states);
    continuation::submitted_states.clear();
    {
        ComPtr<ID3D12Resource> owned(resource),peer(other);
        continuation::InitialState(resource,D3D12_RESOURCE_STATE_COMMON);
        continuation::InitialState(other,D3D12_RESOURCE_STATE_COPY_DEST);
        Require(continuation::FindResourceByAddress(reinterpret_cast<uintptr_t>(resource))==resource,"registered resource address was not resolved");
        Require(!continuation::FindResourceByAddress(0x1234),"unknown address became a resource");
        continuation::CommitStates({{owned,2,D3D12_RESOURCE_STATE_COPY_SOURCE},{owned,all,D3D12_RESOURCE_STATE_COMMON},{owned,0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE}});
        D3D12_RESOURCE_STATES value{};
        Require(resolve(continuation::submitted_states,resource,0,&value) && value==D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,"partial override order changed");
        Require(resolve(continuation::submitted_states,resource,1,&value) && value==D3D12_RESOURCE_STATE_COMMON,"ALL fallback missing");
        const auto* node=&continuation::submitted_states.at({resource,all});
        continuation::CommitStates({{owned,all,D3D12_RESOURCE_STATE_COPY_DEST}});
        Require(node==&continuation::submitted_states.at({resource,all}) && continuation::submitted_states.size()==2,"commit replaced ALL node or retained overrides");
        Require(resolve(continuation::submitted_states,other,0,&value) && value==D3D12_RESOURCE_STATE_COPY_DEST,"commit touched peer resource");
        continuation::InitialState(resource,D3D12_RESOURCE_STATE_COPY_SOURCE);
        continuation::ForgetResource(resource);
        Require(!resolve(continuation::submitted_states,resource,0,&value),"resource removal stopped working");
        Require(!continuation::FindResourceByAddress(reinterpret_cast<uintptr_t>(resource)),"retired address still resolved");
        Require(continuation::FindResourceByAddress(reinterpret_cast<uintptr_t>(other))==other,"resource retirement touched peer lookup");
    }
    continuation::submitted_states=previous;
    Require(a.references==1 && b.references==1,"state fixture leaked resource ownership");
    std::cout<<"{\"resourceStateStorage\":true,\"warmAllUpdates\":10000,\"warmNodeAllocations\":0,\"warmReferenceChurn\":0,\"actualCommitAndTrack\":true,\"allAndPartialOrdering\":true,\"splitBarriers\":true,\"removal\":true}\n";
}
