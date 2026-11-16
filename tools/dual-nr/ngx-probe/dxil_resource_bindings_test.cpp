#include "../../../src/discovery/dxil_resource_bindings.hpp"
#include <array>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

using twinmeleon::dxil_resource_bindings::Read;
using twinmeleon::dxil_resource_bindings::Result;
using Bytes=std::vector<uint8_t>;
using Binding=std::array<uint32_t,4>;
static void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
static void Put(Bytes& code,size_t at,uint32_t value){std::memcpy(code.data()+at,&value,4);}
static std::vector<Binding> Bindings(const Bytes& code) {
    std::vector<Binding> bindings;
    Require(Read(code,[&](auto first,auto count,auto space,auto kind){bindings.push_back({first,count,space,kind});})==Result::Ready,
        "DXIL resource table was not readable");
    return bindings;
}
static Bytes Container(uint32_t stride) {
    Bytes code(92+stride*4);
    Put(code,0,0x43425844);Put(code,24,static_cast<uint32_t>(code.size()));Put(code,28,2);
    Put(code,32,40);Put(code,36,48);Put(code,40,0x4c495844);
    Put(code,48,0x30565350);Put(code,52,static_cast<uint32_t>(code.size()-56));
    Put(code,56,24);Put(code,84,4);Put(code,88,stride);
    const Binding records[]={{1,8,4,4},{2,7,2,2},{3,2,5,7},{9,1,3,UINT32_MAX}};
    for(size_t i=0;i<4;++i)for(size_t j=0;j<4;++j)Put(code,92+i*stride+j*4,records[i][j]);
    return code;
}
static void FormatCases() {
    const std::vector<Binding> expected={{5,3,2,2},{3,UINT32_MAX,1,3}};
    auto code=Container(16);Require(Bindings(code)==expected,"PSV0 v0 register/range/space differs");
    Require(Bindings(Container(24))==expected,"Additive PSV0 records differ");
    auto bad=code;Put(bad,88,12);
    Require(Read(bad,[](auto...){})==Result::InvalidTable,"Short resource records accepted");
    bad=code;Put(bad,84,UINT32_MAX);
    Require(Read(bad,[](auto...){})==Result::InvalidTable,"Out of bounds resource count accepted");
    bad=code;Put(bad,92+2*16+12,4);
    Require(Read(bad,[](auto...){})==Result::InvalidTable,"Reversed register range accepted");
    bad=code;Put(bad,56,UINT32_MAX);
    Require(Read(bad,[](auto...){})==Result::InvalidTable,"Out of bounds runtime record accepted");
    bad=code;Put(bad,36,UINT32_MAX);
    Require(Read(bad,[](auto...){})==Result::InvalidTable,"Out of bounds container part accepted");
    bad=code;Put(bad,28,1);
    Require(Read(bad,[](auto...){})==Result::MissingTable,"Missing PSV0 reported as no bindings");
    bad=code;Put(bad,40,0x52444853);
    Require(Read(bad,[](auto...){})==Result::NotDxil,"DXBC declaration path was replaced");
    bad=code;Put(bad,84,0);Require(Bindings(bad).empty(),"Resource-free shader rejected");
    for(size_t length=32;length<code.size();++length)
        Require(Read(std::span(code).first(length),[](auto...){})!=Result::Ready,"Truncated container accepted");
    std::cout<<"{\"dxilPsvFormat\":true,\"registerArraySpace\":true,\"unbounded\":true,\"additiveRecords\":true,\"malformedRejected\":true,\"emptyResources\":true}"<<std::endl;
}
static Bytes Load(const char* path) {
    std::ifstream input(path,std::ios::binary);Require(bool(input),"DXIL fixture file missing");
    return Bytes(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
}
int main(int argc,char** argv) {try {
    Require(argc==1 || argc==3,"Expected no fixtures or a compute/vertex fixture pair");
    FormatCases();
    if(argc==3) {
        const auto bindings=Bindings(Load(argv[1]));
        Require(bindings==std::vector<Binding>{{5,3,2,2},{3,1,1,3}},"Compiled SM6 bindings differ");
        Require(Bindings(Load(argv[2])).empty(),"Compiled resource-free SM6 shader differs");
        std::cout<<"{\"compiledSm6\":true,\"strippedReflection\":true,\"shaderInputs\":true}"<<std::endl;
    }
    return 0;
} catch(const std::exception& error){std::cerr<<error.what()<<std::endl;return 1;}}
