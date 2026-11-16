struct State;
struct Image;
struct WritableTarget { ID3D12Resource* resource; bool allocated=false; };
WritableTarget acquire_writable(State&,ID3D12GraphicsCommandList*,Image&,ID3D12Resource*,D3D12_RESOURCE_STATES,bool=false);

struct Image {
    d3d12_replay_writes::BufferRange immediate_range;
    unsigned long long epoch=0,presentation=0,pending_seed=0;
    bool forgotten=false;
    std::set<UINT> initialized;
    std::set<ID3D12GraphicsCommandList*> diagnostic_use_lists;
    unsigned long long state_source=0;
    ID3D12GraphicsCommandList* state_list=nullptr;
    D3D12_RESOURCE_STATES state_before=D3D12_RESOURCE_STATE_COMMON,state_after=D3D12_RESOURCE_STATE_COMMON;
    const char* state_origin="created";
    UINT state_pending_index=UINT_MAX,state_part=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    std::array<void*,8> state_stack{};
    USHORT state_stack_frames=0;
    std::string diagnostic_writer,diagnostic_first_writer;

    ID3D12Resource* read() const noexcept { return resource_.Get(); }
    ComPtr<ID3D12Resource> retain() const noexcept { return resource_; }
    bool borrowed() const noexcept { return borrowed_; }
    ID3D12Resource* writable() const {
        if(borrowed_ || !resource_)throw std::runtime_error("Private write requires an acquired owned image");
        return resource_.Get();
    }
    D3D12_RESOURCE_STATES current_state(UINT part) const noexcept {
        const auto found=parts_.find(part);return found==parts_.end()?base_state_:found->second;
    }
    image_surface publish(UINT part=0) const { return {resource_,current_state(part)}; }
    D3D12_RESOURCE_STATES base_state() const noexcept { return base_state_; }
    const auto& parts() const noexcept { return parts_; }
    void set_base_state(D3D12_RESOURCE_STATES state) noexcept { base_state_=state; }
    void reset_state(D3D12_RESOURCE_STATES state) noexcept { base_state_=state;parts_.clear(); }
    void set_part(UINT part,D3D12_RESOURCE_STATES state) { parts_[part]=state; }
    void adopt_owned(ComPtr<ID3D12Resource> resource,D3D12_RESOURCE_STATES state) {
        resource_=std::move(resource);borrowed_=false;reset_state(state);
    }
    void copy_parts(ID3D12GraphicsCommandList* list,ID3D12Resource* original,const d3d12_replay_resource_parts::States& selected) {
        d3d12_replay_resource_parts::copy(list,original,writable(),base_state_,parts_,selected);
    }
    void borrow_native(ComPtr<ID3D12Resource> resource,unsigned long long source_epoch,unsigned long long next_presentation) {
        auto spare=std::move(borrowed_?spare_:resource_);
        const auto state=borrowed_?spare_state_:current_state(0);
        *this=Image{};spare_=std::move(spare);spare_state_=state;
        resource_=std::move(resource);borrowed_=true;epoch=source_epoch;presentation=next_presentation;
    }
    void release_borrow() {
        auto spare=std::move(spare_);const auto state=spare_state_;
        *this=Image{};resource_=std::move(spare);base_state_=state;
    }
private:
    ComPtr<ID3D12Resource> resource_,spare_;
    D3D12_RESOURCE_STATES base_state_=D3D12_RESOURCE_STATE_COMMON,spare_state_=D3D12_RESOURCE_STATE_COMMON;
    d3d12_replay_resource_parts::States parts_;
    bool borrowed_=false;
    friend WritableTarget acquire_writable(State&,ID3D12GraphicsCommandList*,Image&,ID3D12Resource*,D3D12_RESOURCE_STATES,bool);
};
