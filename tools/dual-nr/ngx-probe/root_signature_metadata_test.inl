#include "source_root_signature.hpp"
void RootSignatureMetadataTest(ID3D12Device *device) {
    namespace api=reshade::api;
    D3D12_DESCRIPTOR_RANGE native_ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,2,7,4},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,7,9}};
    D3D12_ROOT_PARAMETER native[4]{};
    native[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;native[0].DescriptorTable={2,native_ranges};
    native[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;native[1].Descriptor={0,0};
    native[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;native[2].Descriptor={0,0};
    native[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;native[3].Descriptor={0,1};
    D3D12_ROOT_SIGNATURE_DESC description{4,native};ComPtr<ID3DBlob> bytes,error;ComPtr<ID3D12RootSignature> signature;
    Check(D3D12SerializeRootSignature(&description,D3D_ROOT_SIGNATURE_VERSION_1,&bytes,&error),"public metadata native serialization");
    Check(device->CreateRootSignature(0,bytes->GetBufferPointer(),bytes->GetBufferSize(),IID_PPV_ARGS(&signature)),"public metadata native root");
    twinmeleon::d3d12_root_signature_metadata::Metadata empty;
    if(twinmeleon::d3d12_root_signature_metadata::Read(signature.Get(),empty))throw std::runtime_error("Unobserved root metadata appeared");
    using RootLayout=twinmeleon::d3d12_root_signature_layout;
    if(twinmeleon::d3d12_root_signature_metadata::ResolveTables(signature.Get(),{}).state()!=RootLayout::status::unavailable)
        throw std::runtime_error("Missing root metadata was invented");
    {
        api::descriptor_range_with_flags ranges[2]{};
        ranges[0].binding=4;ranges[0].dx_register_index=2;ranges[0].dx_register_space=7;ranges[0].count=3;ranges[0].type=api::descriptor_type::texture_shader_resource_view;
        ranges[1].binding=9;ranges[1].dx_register_space=7;ranges[1].count=1;ranges[1].type=api::descriptor_type::texture_unordered_access_view;
        api::descriptor_range srv{};srv.type=api::descriptor_type::buffer_shader_resource_view;srv.count=1;
        api::descriptor_range_with_flags uav{};uav.type=api::descriptor_type::buffer_unordered_access_view;uav.count=1;
        api::pipeline_layout_param parameters[4]{};
        parameters[0]=api::pipeline_layout_param(2,ranges);
        parameters[1].type=api::pipeline_layout_param_type::push_descriptors;parameters[1].push_descriptors.type=api::descriptor_type::constant_buffer;
        parameters[2].type=api::pipeline_layout_param_type::push_descriptors_with_ranges;parameters[2].descriptor_table={1,&srv};
        parameters[3].type=api::pipeline_layout_param_type::push_descriptors_with_ranges_and_flags;parameters[3].descriptor_table_with_flags={1,&uav};
        const auto metadata=ngx_source_root_signature::Describe(4,parameters);
        Check(twinmeleon::d3d12_root_signature_metadata::Store(signature.Get(),metadata),"public metadata root ownership");
        ranges[0].count=777;
    }
    twinmeleon::d3d12_root_signature_metadata::Metadata read;
    if(!twinmeleon::d3d12_root_signature_metadata::Read(signature.Get(),read) || read.parameter_count!=4 ||
        read.cbv_parameters!=2 || read.srv_parameters!=4 || read.uav_parameters!=8 ||
        read.tables.classify(0,4,2)!=twinmeleon::d3d12_root_signature_layout::slot_match::declared ||
        read.tables.classify(0,7,2)!=twinmeleon::d3d12_root_signature_layout::slot_match::outside_range ||
        read.tables.classify(0,9,3)!=twinmeleon::d3d12_root_signature_layout::slot_match::declared ||
        read.tables.ranges()[0].shader_register!=2 || read.tables.ranges()[0].space!=7)
        throw std::runtime_error("Native/public root metadata or lifetime differs");
    const auto recovered=twinmeleon::d3d12_root_signature_metadata::ResolveTables(signature.Get(),{});
    if(recovered.state()!=RootLayout::status::complete || recovered.classify(0,9,3)!=RootLayout::slot_match::declared)
        throw std::runtime_error("Public root metadata did not recover an absent observer entry");
    if(twinmeleon::d3d12_root_signature_metadata::ResolveTables(signature.Get(),RootLayout::with_status(RootLayout::status::invalid)).state()!=RootLayout::status::invalid)
        throw std::runtime_error("Public root metadata hid an observed invalid layout");
    std::cout<<"{\"publicRootMetadata\":true,\"nativeRootObject\":true,\"allRootDescriptorForms\":true,\"callerStorageIndependent\":true}"<<std::endl;
}
