#include "../src/discovery/d3d12_root_signature_layout.hpp"

#include <cstdlib>
#include <iostream>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
}

void run_d3d12_root_signature_layout_tests()
{
    using layout = twinmeleon::d3d12_root_signature_layout;
    D3D12_DESCRIPTOR_RANGE ranges[2] = {};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = 5;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = 2;
    ranges[1].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER parameter = {};
    parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameter.DescriptorTable = { 2, ranges };
    const layout parsed = layout::from_parameters(&parameter, 1);
    require(parsed.state() == layout::status::complete, "v1.0 root layout was not parsed");
    require(parsed.classify(0, 4, 2) == layout::slot_match::declared, "SRV slot was not declared");
    require(parsed.classify(0, 5, 3) == layout::slot_match::declared, "appended UAV slot was not declared");
    require(parsed.classify(0, 5, 2) == layout::slot_match::type_mismatch, "wrong descriptor type was accepted");
    require(parsed.classify(0, 7, 3) == layout::slot_match::outside_range, "out-of-range slot was accepted");

    D3D12_DESCRIPTOR_RANGE1 range1 = {};
    range1.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range1.NumDescriptors = 3;
    range1.OffsetInDescriptorsFromTableStart = 9;
    D3D12_ROOT_PARAMETER1 parameter1 = {};
    parameter1.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameter1.DescriptorTable = { 1, &range1 };
    const layout parsed1 = layout::from_parameters(&parameter1, 1);
    require(parsed1.classify(0, 9, 2) == layout::slot_match::declared, "v1.1 explicit offset failed");
    require(parsed1.classify(0, 8, 2) == layout::slot_match::outside_range, "v1.1 early slot accepted");

    D3D12_DESCRIPTOR_RANGE many[65] = {};
    for (auto &range : many)
    {
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 1;
        range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    }
    parameter.DescriptorTable = { 65, many };
    const layout capped = layout::from_parameters(&parameter, 1);
    require(capped.state() == layout::status::capacity_exceeded, "range capacity was not reported");
    require(capped.classify(0, 0, 2) == layout::slot_match::unknown, "partial layout was trusted");
}
