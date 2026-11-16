#pragma once

#include <d3d12.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace twinmeleon
{

// Capture-time evidence only. A declared descriptor range does not prove that
// a shader actually accesses every descriptor in that range.
class d3d12_root_signature_layout
{
public:
    enum class status : std::uint8_t
    {
        unavailable,
        complete,
        invalid,
        capacity_exceeded,
        deserialize_failed,
        unsupported_version,
    };

    enum class slot_match : std::uint8_t
    {
        unknown,
        declared,
        outside_range,
        type_mismatch,
    };

    static constexpr std::size_t maximum_ranges = 64;

    static d3d12_root_signature_layout with_status(status value) noexcept
    {
        d3d12_root_signature_layout result;
        result.status_ = value;
        return result;
    }

    template <typename Parameter>
    static d3d12_root_signature_layout from_parameters(
        const Parameter *parameters, UINT parameter_count) noexcept
    {
        d3d12_root_signature_layout result;
        if (parameter_count != 0 && parameters == nullptr)
        {
            result.status_ = status::invalid;
            return result;
        }
        for (UINT parameter_index = 0; parameter_index < parameter_count; ++parameter_index)
        {
            const Parameter &parameter = parameters[parameter_index];
            if (parameter.ParameterType != D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)
                continue;
            const auto &table = parameter.DescriptorTable;
            if (table.NumDescriptorRanges != 0 && table.pDescriptorRanges == nullptr)
            {
                result.status_ = status::invalid;
                return result;
            }
            std::uint64_t next_offset = 0;
            for (UINT range_index = 0; range_index < table.NumDescriptorRanges; ++range_index)
            {
                if (result.range_count_ == result.ranges_.size())
                {
                    result.status_ = status::capacity_exceeded;
                    return result;
                }
                const auto &range = table.pDescriptorRanges[range_index];
                const std::uint64_t start =
                    range.OffsetInDescriptorsFromTableStart == D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND
                    ? next_offset
                    : range.OffsetInDescriptorsFromTableStart;
                if (range.NumDescriptors == 0 || start >= (std::numeric_limits<UINT>::max)())
                {
                    result.status_ = status::invalid;
                    return result;
                }
                const bool unbounded = range.NumDescriptors == (std::numeric_limits<UINT>::max)();
                const std::uint64_t end = unbounded
                    ? static_cast<std::uint64_t>((std::numeric_limits<UINT>::max)()) + 1
                    : start + range.NumDescriptors;
                if (end > static_cast<std::uint64_t>((std::numeric_limits<UINT>::max)()) + 1)
                {
                    result.status_ = status::invalid;
                    return result;
                }
                result.ranges_[result.range_count_++] = {
                    parameter_index, static_cast<UINT>(start), range.NumDescriptors,
                    range.RangeType,range.BaseShaderRegister,range.RegisterSpace,parameter.ShaderVisibility,
                };
                next_offset = end;
            }
        }
        result.status_ = status::complete;
        return result;
    }

    slot_match classify(UINT parameter_index, UINT offset, std::uint8_t view_kind) const noexcept
    {
        if (status_ != status::complete)
            return slot_match::unknown;
        bool position_declared = false;
        for (std::size_t index = 0; index < range_count_; ++index)
        {
            const range_entry &range = ranges_[index];
            if (range.parameter_index != parameter_index || offset < range.start)
                continue;
            if (range.count != (std::numeric_limits<UINT>::max)() &&
                static_cast<std::uint64_t>(offset) >=
                    static_cast<std::uint64_t>(range.start) + range.count)
            {
                continue;
            }
            position_declared = true;
            if ((view_kind == 2 && range.type == D3D12_DESCRIPTOR_RANGE_TYPE_SRV) ||
                (view_kind == 3 && range.type == D3D12_DESCRIPTOR_RANGE_TYPE_UAV))
            {
                return slot_match::declared;
            }
        }
        return position_declared ? slot_match::type_mismatch : slot_match::outside_range;
    }

    status state() const noexcept { return status_; }
    std::size_t range_count() const noexcept { return range_count_; }

public:
    struct range_entry
    {
        UINT parameter_index = 0;
        UINT start = 0;
        UINT count = 0;
        D3D12_DESCRIPTOR_RANGE_TYPE type = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        UINT shader_register=0,space=0;
        D3D12_SHADER_VISIBILITY visibility=D3D12_SHADER_VISIBILITY_ALL;
    };

    const range_entry *ranges() const noexcept { return ranges_.data(); }

private:

    std::array<range_entry, maximum_ranges> ranges_ = {};
    std::size_t range_count_ = 0;
    status status_ = status::unavailable;
};

} // namespace twinmeleon
