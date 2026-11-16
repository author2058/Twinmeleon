// Included with ResourceLifetime and descriptor_mirrors in scope.
struct View {
    UINT64 content_signature=0;
    UINT kind = 0;
    std::shared_ptr<descriptor_mirrors::Pool::Slot> descriptor;
    ID3D12Resource *resource = nullptr, *counter = nullptr;
    std::shared_ptr<ResourceLifetime> lifetime, counter_lifetime;
    bool retired() const {
        return (lifetime && lifetime->retired) || (counter_lifetime && counter_lifetime->retired);
    }
    bool implicit = false;
    bool description_known = true;
    D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    D3D12_RENDER_TARGET_VIEW_DESC rtv{};
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    using WriteParts=std::map<UINT,D3D12_RESOURCE_STATES>;
    // Read-only views need no range allocation; writable copies keep value semantics.
    std::optional<WriteParts> write_parts;
    const WriteParts& writes() const {
        static const WriteParts empty;
        return write_parts?*write_parts:empty;
    }
};
