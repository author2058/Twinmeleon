#pragma once
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

namespace twinmeleon::dxil_resource_bindings {
// DXIL containers retain the pipeline validation resource table even when
// compiler reflection was stripped. Read its versioned record prefix only.
// Format reference: Microsoft DirectXShaderCompiler,
// include/dxc/DxilContainer/DxilPipelineStateValidation.h (PSVResourceBindInfo0).
enum class Result {NotDxil, MissingTable, InvalidTable, Ready};
inline uint32_t Word(std::span<const uint8_t> data,size_t at) {
    uint32_t value;std::memcpy(&value,data.data()+at,sizeof(value));return value;
}
template<class Sink> Result Read(std::span<const uint8_t> code,Sink&& sink) {
    if(code.size()<32 || Word(code,0)!=0x43425844)return Result::NotDxil; // DXBC container
    const size_t length=Word(code,24),parts=Word(code,28);
    if(length<32 || length>code.size() || parts>(length-32)/4)return Result::InvalidTable;
    bool dxil=false;std::span<const uint8_t> table;
    for(size_t i=0;i<parts;++i) {
        const size_t at=Word(code,32+i*4);
        if(at>length || length-at<8)return Result::InvalidTable;
        const auto tag=Word(code,at);const size_t size=Word(code,at+4);
        if(size>length-at-8)return Result::InvalidTable;
        dxil|=tag==0x4c495844; // DXIL
        if(tag==0x30565350)table=code.subspan(at+8,size); // PSV0
    }
    if(!dxil)return Result::NotDxil;
    if(table.empty())return Result::MissingTable;
    if(table.size()<8)return Result::InvalidTable;
    const size_t runtime=Word(table,0);
    if(runtime<24 || runtime>table.size()-8)return Result::InvalidTable;
    const size_t count=Word(table,4+runtime);
    if(!count)return Result::Ready;
    const size_t start=8+runtime;
    if(table.size()-start<4)return Result::InvalidTable;
    const size_t stride=Word(table,start);
    if(stride<16 || count>(table.size()-start-4)/stride)return Result::InvalidTable;
    for(size_t i=0;i<count;++i) {
        const auto at=start+4+i*stride;
        const auto type=Word(table,at),space=Word(table,at+4);
        const auto first=Word(table,at+8),last=Word(table,at+12);
        // PSV resource types: sampler=1, CBV=2, SRV=3..5, UAV=6..9.
        if(type<1 || type>9 || last<first)return Result::InvalidTable;
        if(type<=2)continue;
        const uint32_t binding_count=last==std::numeric_limits<uint32_t>::max()?last:last-first+1;
        sink(first,binding_count,space,type<=5?2u:3u);
    }
    return Result::Ready;
}
}
