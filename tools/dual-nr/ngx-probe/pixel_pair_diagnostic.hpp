#pragma once
#include "host_contract.hpp"
#include <filesystem>
#include <fstream>
#include <vector>
#include <cmath>
#include <bit>
#include <iomanip>
#include <limits>
#include <algorithm>

// Opt-in, finite raw-format evidence at the existing source boundary. This is
// not a display/capture backend and is never enabled by saved user settings.
namespace ngx_pixels {
using namespace ngx_host;
struct Settings {
    std::filesystem::path directory;
    std::string model_tag;
    std::string model_reset_key;
    unsigned limit=8,completed=0;
    ULONGLONG capture_after_ms=35000;
    unsigned long long first_source=0;
    struct Window { unsigned long long offset=0,first_source=0; };
    std::vector<Window> windows{{0,0}};
    bool synchronous_startup=false;
    struct History { unsigned long long first=0,last=0,count=0,gaps=0; } history;
    History model_history;
    unsigned long long model_reset_frames=0,last_model_reset_source=0;
    unsigned long long model_digest=14695981039346656037ull;
    struct ModelField {char kind;std::string name;};
    std::vector<ModelField> model_fields;
    bool trace_early_models=false;
    ULONGLONG started=GetTickCount64();
    Settings() {
        std::wstring path(32768,L'\0');
        const auto length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE",path.data(),static_cast<DWORD>(path.size()));
        if(!length)return;
        if(length>=path.size())throw std::runtime_error("Pixel comparison path exceeds Windows environment capacity");
        path.resize(length);directory=path;
        wchar_t tag[256]{};const auto tag_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_MODEL_TAG",tag,256);
        if(tag_length>=256)throw std::runtime_error("Pixel model tag exceeds diagnostic key capacity");
        if(tag_length){const auto bytes=WideCharToMultiByte(CP_UTF8,0,tag,tag_length,nullptr,0,nullptr,nullptr);model_tag.resize(bytes);WideCharToMultiByte(CP_UTF8,0,tag,tag_length,model_tag.data(),bytes,nullptr,nullptr);}
        const auto reset_key_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_MODEL_RESET_KEY",tag,256);
        if(reset_key_length>=256)throw std::runtime_error("Pixel model reset key exceeds diagnostic capacity");
        if(reset_key_length){const auto bytes=WideCharToMultiByte(CP_UTF8,0,tag,reset_key_length,nullptr,0,nullptr,nullptr);model_reset_key.resize(bytes);WideCharToMultiByte(CP_UTF8,0,tag,reset_key_length,model_reset_key.data(),bytes,nullptr,nullptr);}
        wchar_t after[32]{};const auto after_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_AFTER_MS",after,32);
        if(after_length>=32)throw std::runtime_error("Pixel capture time exceeds diagnostic capacity");
        if(after_length){size_t parsed=0;capture_after_ms=std::stoull(after,&parsed);if(parsed!=after_length)throw std::runtime_error("Pixel capture time is not an integer");}
        wchar_t synchronous[2]{};
        const auto synchronous_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_SYNCHRONOUS_STARTUP",synchronous,2);
        if(synchronous_length && (synchronous_length!=1 || synchronous[0]!=L'1'))throw std::runtime_error("Pixel synchronous startup requires 1");
        synchronous_startup=synchronous_length!=0;
        wchar_t early[2]{};const auto early_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_EARLY_MODELS",early,2);
        if(early_length && (early_length!=1 || early[0]!=L'1'))throw std::runtime_error("Early model trace requires 1");
        trace_early_models=early_length!=0;
        std::wstring fields(32768,L'\0');
        const auto fields_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_MODEL_FIELDS",fields.data(),static_cast<DWORD>(fields.size()));
        if(fields_length>=fields.size())throw std::runtime_error("Model field list exceeds Windows environment capacity");
        if(fields_length){fields.resize(fields_length);size_t begin=0;
            while(begin<fields.size()){
                const auto end=fields.find(L',',begin),field_length=(end==std::wstring::npos?fields.size():end)-begin;
                const auto field=fields.substr(begin,field_length);
                if(field.size()<3 || field[1]!=L':' || std::wstring_view(L"ufr").find(field[0])==std::wstring_view::npos)throw std::runtime_error("Model field requires u:, f: or r: and its actual interface name");
                const auto bytes=WideCharToMultiByte(CP_UTF8,0,field.data()+2,static_cast<int>(field.size()-2),nullptr,0,nullptr,nullptr);
                std::string name(bytes,'\0');WideCharToMultiByte(CP_UTF8,0,field.data()+2,static_cast<int>(field.size()-2),name.data(),bytes,nullptr,nullptr);
                model_fields.push_back({static_cast<char>(field[0]),std::move(name)});if(end==std::wstring::npos)break;begin=end+1;
                if(begin==fields.size())throw std::runtime_error("Model field list has an empty last field");
            }
        }
        std::wstring offsets(32768,L'\0');
        const auto offsets_length=GetEnvironmentVariableW(L"TWINMELEON_PIXEL_COMPARE_WINDOWS",offsets.data(),static_cast<DWORD>(offsets.size()));
        if(offsets_length>=offsets.size())throw std::runtime_error("Pixel window schedule exceeds Windows environment capacity");
        if(offsets_length){
            offsets.resize(offsets_length);windows.clear();size_t begin=0;
            while(begin<offsets.size()){
                const auto end=offsets.find(L',',begin),field_length=(end==std::wstring::npos?offsets.size():end)-begin;
                const auto field=offsets.substr(begin,field_length);
                if(field.empty() || field.find_first_not_of(L"0123456789")!=std::wstring::npos)throw std::runtime_error("Pixel window offsets must be decimal frame counts");
                const auto offset=std::stoull(field);
                if((windows.empty() && offset!=0) || (!windows.empty() && offset<windows.back().offset+limit))throw std::runtime_error("Pixel windows must start at zero and not overlap");
                windows.push_back({offset,0});if(end==std::wstring::npos)break;begin=end+1;
                if(begin==offsets.size())throw std::runtime_error("Pixel window schedule has an empty last offset");
            }
        }
        if(!directory.is_absolute())throw std::runtime_error("Pixel comparison requires an absolute evidence directory");
        std::filesystem::create_directories(directory);
    }
    size_t Capacity() const {return windows.size()*limit;}
};
inline Settings& Config(){static Settings value;return value;}
// Natural reset/creation events are retained across the complete finite run,
// independently of the much smaller raw-pixel windows. Reset=0 is covered by
// the existing contiguous-history counters, without writing a per-call trace.
inline void LifecycleEvent(const char* phase,unsigned long long source,bool host,unsigned reset,
    ngx_abi::Result result,uintptr_t argument=0) {
    auto& settings=Config();if(settings.directory.empty())return;
    const auto name=std::string(host?"host-reset-events-":"native-reset-events-")+std::to_string(GetCurrentProcessId())+".jsonl";
    std::ofstream file(settings.directory/name,std::ios::binary|std::ios::app);
    file.exceptions(std::ios::failbit|std::ios::badbit);
    file<<"{\"tick_ms\":"<<GetTickCount64()<<",\"source_sequence\":"<<source<<",\"phase\":\""<<phase
        <<"\",\"reset\":"<<reset<<",\"getter_result\":"<<static_cast<unsigned>(result)
        <<",\"argument\":"<<argument<<",\"parameters_modified\":false}\n";
}
inline void TrackHistory(unsigned long long source) {
    auto& settings=Config();if(settings.directory.empty())return;
    auto& history=settings.history;
    if(!history.count)history.first=source;
    else if(source!=history.last+1)++history.gaps;
    history.last=source;++history.count;
}
inline void InputBoundary(unsigned long long source,unsigned stage,ID3D12GraphicsCommandList* commands){
    const auto& settings=Config();if(!settings.trace_early_models || stage!=ngx_stage || source>settings.limit)return;
    std::ofstream file(settings.directory/"source-order.jsonl",std::ios::binary|std::ios::app);file.exceptions(std::ios::failbit|std::ios::badbit);
    file<<"{\"source_sequence\":"<<source<<",\"last_recorded_source\":"<<settings.history.last<<",\"command_list\":"<<reinterpret_cast<uintptr_t>(commands)<<",\"tick_ms\":"<<GetTickCount64()<<",\"boundary\":\"GPU input capture after command recording\"}\n";
}
inline bool ModelReady(unsigned pid){const auto& settings=Config();return settings.model_tag.empty() || std::filesystem::exists(settings.directory/("model-ready-"+std::to_string(pid)+".json"));}
inline void BeginCapture(ngx_abi::Parameters* parameters,bool synchronized,unsigned long long source) {
    auto& settings=Config();
    if(settings.directory.empty() || !synchronized || !ModelReady(GetCurrentProcessId()) || GetTickCount64()-settings.started<settings.capture_after_ms)return;
    auto next=std::find_if(settings.windows.begin(),settings.windows.end(),[](const auto& window){return !window.first_source;});
    if(next==settings.windows.end() || (settings.first_source && source-settings.first_source<next->offset))return;
    if(!settings.first_source)settings.first_source=source;
    next->first_source=source;
    unsigned reset=0;const auto result=parameters->Get("Reset",&reset);
    FILETIME now{};GetSystemTimePreciseAsFileTime(&now);
    const auto timestamp=(static_cast<unsigned long long>(now.dwHighDateTime)<<32)|now.dwLowDateTime;
    std::ofstream file(settings.directory/"capture.json",std::ios::binary);file.exceptions(std::ios::failbit|std::ios::badbit);
    file<<"{\"source_sequence\":"<<settings.first_source<<",\"reset\":"<<reset<<",\"getter_result\":"<<static_cast<unsigned>(result)
        <<",\"parameters_modified\":false,\"recorded_filetime_utc\":"<<timestamp<<",\"synchronous_startup\":"<<(settings.synchronous_startup?"true":"false")
        <<",\"scope\":\"natural source calls; read-only capture\",\"windows\":[";
    bool comma=false;for(const auto& window:settings.windows){if(comma)file<<',';comma=true;file<<"{\"offset\":"<<window.offset<<",\"first_source\":"<<window.first_source<<",\"limit\":"<<settings.limit<<'}';}file<<"]}\n";
}
inline size_t WindowIndex(unsigned long long source){
    const auto& settings=Config();
    for(size_t i=0;i<settings.windows.size();++i){const auto first=settings.windows[i].first_source;if(first && source>=first && source-first<settings.limit)return i;}
    return settings.windows.size();
}
inline bool Selected(unsigned long long source) {
    const auto& settings=Config();
    return WindowIndex(source)<settings.windows.size();
}
inline bool ParameterEvidence(ngx_abi::Parameters* parameters,const ngx_parameters::Block& block,unsigned long long source,bool host,bool selected) {
    auto& settings=Config();if(settings.directory.empty())return false;
    const bool startup=settings.trace_early_models && settings.history.count<=settings.limit;
    unsigned reset=0;const auto reset_result=parameters->Get("Reset",&reset);
    if(ngx_abi::Succeeded(reset_result) && reset)LifecycleEvent("public_reset",source,host,reset,reset_result);
    static size_t count=0;if((!selected && !startup) || (selected && count>=settings.Capacity()))return false;
    if(selected)++count;
    const auto filename=std::string(host?"host-parameters-":"native-parameters-")+std::to_string(GetCurrentProcessId())+".jsonl";
    std::ofstream file(settings.directory/filename,std::ios::binary|std::ios::app);file.exceptions(std::ios::failbit|std::ios::badbit);
    const auto& history=settings.history;
    const auto& model=settings.model_history;
    file<<"{\"source_sequence\":"<<source<<",\"reset\":"<<reset<<",\"reset_result\":"<<static_cast<unsigned>(reset_result)
        <<",\"history\":{\"first\":"<<history.first<<",\"last\":"<<history.last<<",\"count\":"<<history.count<<",\"gaps\":"<<history.gaps<<"},\"model_history\":{\"first\":"<<model.first<<",\"last\":"<<model.last<<",\"count\":"<<model.count<<",\"gaps\":"<<model.gaps<<",\"digest\":\""<<settings.model_digest<<"\",\"reset_frames\":"<<settings.model_reset_frames<<",\"last_reset_source\":"<<settings.last_model_reset_source<<"},\"values\":[";
    bool comma=false;
    for(const auto& wire:block.values){const auto& value=wire.value;if(value.kind>=ngx_parameters::Kind::d3d11)continue;
        unsigned long long actual=0;ngx_abi::Result result{};
        const auto read=[&]<class T>(){T queried{};result=parameters->Get(value.name.c_str(),&queried);actual=ngx_parameters::Bits(queried);};
        switch(value.kind){case ngx_parameters::Kind::ull:read.operator()<unsigned long long>();break;
        case ngx_parameters::Kind::floating:read.operator()<float>();break;case ngx_parameters::Kind::real:read.operator()<double>();break;
        case ngx_parameters::Kind::uint:read.operator()<unsigned>();break;case ngx_parameters::Kind::integer:read.operator()<int>();break;default:break;}
        if(comma)file<<',';comma=true;
        file<<"{\"name_hex\":\""<<ngx_parameters::NameBytes(value.name)<<"\",\"kind\":\""<<ngx_parameters::KindName(value.kind)<<"\",\"expected_hex\":\""<<std::hex<<value.bits<<"\",\"actual_hex\":\""<<actual<<"\",\"result\":"<<std::dec<<static_cast<unsigned>(result)<<'}';
    }
    file<<"]}\n";
    return true;
}
inline D3D12_RESOURCE_BARRIER Change(ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER result{};result.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    result.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};return result;
}
inline double Half(unsigned short value) {
    const auto sign=(value&0x8000)?-1.0:1.0;const auto exponent=(value>>10)&31,part=value&1023;
    if(exponent==31)return part?std::numeric_limits<double>::quiet_NaN():sign*std::numeric_limits<double>::infinity();
    return sign*std::ldexp(exponent?1.0+part/1024.0:part/1024.0,exponent?int(exponent)-15:-14);
}
struct Metrics {
    size_t unequal_bytes=0,unequal_pixels=0,unequal_components=0,nonfinite=0,first=~size_t{};
    double maximum=0,total=0;size_t components=0;
    double rgb_total=0,rgb_squared=0,native_rgb_squared=0,rgb_maximum=0;size_t rgb_components=0;
    void Rgb(double a,double b){const auto delta=std::abs(a-b);rgb_total+=delta;rgb_squared+=delta*delta;native_rgb_squared+=a*a;rgb_maximum=std::max(rgb_maximum,delta);++rgb_components;}
};
inline Metrics Compare(const std::vector<unsigned char>& a,const std::vector<unsigned char>& b,DXGI_FORMAT format,unsigned pixel_bytes) {
    if(a.size()!=b.size() || !pixel_bytes || a.size()%pixel_bytes)throw std::runtime_error("Pixel comparison byte shape mismatch");
    Metrics result;
    for(size_t at=0;at<a.size();at+=pixel_bytes) {
        bool different=false;
        for(unsigned byte=0;byte<pixel_bytes;++byte)if(a[at+byte]!=b[at+byte]){++result.unequal_bytes;different=true;}
        if(different){++result.unequal_pixels;if(result.first==~size_t{})result.first=at/pixel_bytes;}
        const unsigned step=(format==DXGI_FORMAT_R16G16B16A16_FLOAT || format==DXGI_FORMAT_R16G16_FLOAT || format==DXGI_FORMAT_R16_FLOAT)?2:
            (format==DXGI_FORMAT_R32G32B32A32_FLOAT || format==DXGI_FORMAT_R32G32_FLOAT || format==DXGI_FORMAT_R32_FLOAT)?4:1;
        if(format==DXGI_FORMAT_R10G10B10A2_UNORM) {
            unsigned va=0,vb=0;std::memcpy(&va,a.data()+at,4);std::memcpy(&vb,b.data()+at,4);
            for(unsigned component=0;component<4;++component) {
                const auto shift=component*10,mask=component==3?3u:1023u;
                const double a_value=double((va>>shift)&mask)/mask,b_value=double((vb>>shift)&mask)/mask;
                const double delta=std::abs(a_value-b_value);
                if(component<3)result.Rgb(a_value,b_value);
                result.maximum=std::max(result.maximum,delta);result.total+=delta;++result.components;if(delta)++result.unequal_components;
            }
        } else for(unsigned byte=0;byte<pixel_bytes;byte+=step) {
            double va=0,vb=0;
            if(step==2){unsigned short ha=0,hb=0;std::memcpy(&ha,a.data()+at+byte,2);std::memcpy(&hb,b.data()+at+byte,2);va=Half(ha);vb=Half(hb);}
            else if(step==4){float fa=0,fb=0;std::memcpy(&fa,a.data()+at+byte,4);std::memcpy(&fb,b.data()+at+byte,4);va=fa;vb=fb;}
            else {va=a[at+byte]/255.0;vb=b[at+byte]/255.0;}
            ++result.components;
            if(!std::isfinite(va)||!std::isfinite(vb)){++result.nonfinite;continue;}
            const auto delta=std::abs(va-vb);result.maximum=std::max(result.maximum,delta);result.total+=delta;if(delta)++result.unequal_components;
            if(byte/step<3)result.Rgb(va,vb);
        }
    }
    return result;
}
struct Readback {
    ComPtr<ID3D12Resource> data;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT rows=0;UINT64 row_bytes=0,total_bytes=0;
    void Record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* texture,D3D12_RESOURCE_STATES before) {
        const auto desc=texture->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.MipLevels!=1 || desc.DepthOrArraySize!=1 || desc.SampleDesc.Count!=1)
            throw std::runtime_error("Pixel evidence requires a single-subresource non-MSAA texture");
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&row_bytes,&total_bytes);
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=total_bytes;
        buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
        Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&data)),"Pixel readback allocation");
        if(before!=D3D12_RESOURCE_STATE_COPY_SOURCE){auto barrier=Change(texture,before,D3D12_RESOURCE_STATE_COPY_SOURCE);list->ResourceBarrier(1,&barrier);}
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=texture;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=data.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        if(before!=D3D12_RESOURCE_STATE_COPY_SOURCE){auto barrier=Change(texture,D3D12_RESOURCE_STATE_COPY_SOURCE,before);list->ResourceBarrier(1,&barrier);}
    }
    std::vector<unsigned char> Read() {
        unsigned char* mapped=nullptr;const D3D12_RANGE read{0,static_cast<SIZE_T>(total_bytes)};
        Check(data->Map(0,&read,reinterpret_cast<void**>(&mapped)),"Pixel evidence Map");
        std::vector<unsigned char> result(static_cast<size_t>(rows*row_bytes));
        for(UINT row=0;row<rows;++row)std::memcpy(result.data()+row*row_bytes,mapped+footprint.Offset+row*footprint.Footprint.RowPitch,static_cast<size_t>(row_bytes));
        const D3D12_RANGE empty{};data->Unmap(0,&empty);return result;
    }
};
struct Pair {std::string role;unsigned lane=0;D3D12_RESOURCE_DESC shape{};DXGI_FORMAT native_format{},host_format{};Readback native,host;ComPtr<ID3D12Resource> normalized_depth;};
class Probe {
    std::vector<Pair> pairs_;
    std::unique_ptr<ngx_host::Kernel> depth24_;
    unsigned sequence_=0,generation_=0;unsigned long long source_=0;
    bool active_=false;
    size_t window_=0;
public:
    bool Active() const { return active_; }
    void Begin(unsigned generation,unsigned sequence,unsigned long long source,unsigned stage) {
        auto& settings=Config();
        active_=!settings.directory.empty() && settings.completed<settings.Capacity() && stage==ngx_stage && Selected(source);
        if(!active_)return;
        if(!pairs_.empty())throw std::runtime_error("Pixel evidence frame was not completed");
        generation_=generation;sequence_=sequence;source_=source;window_=WindowIndex(source);
    }
    void Record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* native,D3D12_RESOURCE_STATES native_state,
                ID3D12Resource* host,D3D12_RESOURCE_STATES host_state,unsigned lane,const char* role) {
        if(!active_)return;
        if(!native || !host){
            if(native || host || std::strcmp(role,"output")==0)throw std::runtime_error("Pixel evidence source/host input presence differs role="+std::string(role));
            Pair pair;pair.role=role;pair.lane=lane;pairs_.push_back(std::move(pair));return;
        }
        const auto a=native->GetDesc(),b=host->GetDesc();
        const bool depth24=std::strcmp(role,"input_depth")==0 && a.Format==DXGI_FORMAT_R24G8_TYPELESS && b.Format==DXGI_FORMAT_R32_FLOAT;
        const bool depth_plane=std::strcmp(role,"input_depth")==0 && (a.Format==DXGI_FORMAT_R32G8X24_TYPELESS || depth24) && b.Format==DXGI_FORMAT_R32_FLOAT;
        if(a.Width!=b.Width || a.Height!=b.Height || (a.Format!=b.Format && !depth_plane))
            throw std::runtime_error("Pixel evidence source/host shapes differ role="+std::string(role));
        Pair pair;pair.role=role;pair.lane=lane;pair.shape=a;pair.native_format=a.Format;pair.host_format=b.Format;
        if(depth24){
            auto converted=b;converted.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            pair.normalized_depth=ngx_host::Texture(device,converted,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            if(!depth24_){depth24_=std::make_unique<ngx_host::Kernel>();depth24_->Init(device,ngx_host::depth_copy_shader);}
            const auto reading=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            if(native_state!=reading){auto barrier=Change(native,native_state,reading);list->ResourceBarrier(1,&barrier);}
            depth24_->Draw(device,list,native,DXGI_FORMAT_R24_UNORM_X8_TYPELESS,pair.normalized_depth.Get(),static_cast<unsigned>(a.Width),a.Height,static_cast<unsigned>(a.Width),a.Height);
            if(native_state!=reading){auto barrier=Change(native,reading,native_state);list->ResourceBarrier(1,&barrier);}
            pair.native.Record(device,list,pair.normalized_depth.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }else pair.native.Record(device,list,native,native_state);
        pair.host.Record(device,list,host,host_state);
        if(depth_plane){
            if(pair.native.row_bytes!=b.Width*sizeof(float) || pair.host.row_bytes!=pair.native.row_bytes || pair.native.rows!=pair.host.rows)
                throw std::runtime_error("Depth plane evidence footprint is not one float per pixel");
            pair.shape.Format=DXGI_FORMAT_R32_FLOAT;
        }
        pairs_.push_back(std::move(pair));
    }
    void Complete() {
        if(!active_)return;
        auto& settings=Config();bool output=false;
        std::ofstream log(settings.directory/"pairs.jsonl",std::ios::binary|std::ios::app);log.exceptions(std::ios::failbit|std::ios::badbit);log<<std::setprecision(17);
        for(auto& pair:pairs_) {
            if(!pair.shape.Width){log<<"{\"window\":"<<window_<<",\"generation\":"<<generation_<<",\"source_sequence\":"<<source_<<",\"lane\":"<<pair.lane<<",\"role\":\""<<pair.role<<"\",\"input_present\":false,\"unequal_bytes\":0}\n";continue;}
            auto a=pair.native.Read(),b=pair.host.Read();
            const auto pixel_bytes=static_cast<unsigned>(pair.native.row_bytes/pair.shape.Width);
            auto metrics=Compare(a,b,pair.shape.Format,pixel_bytes);
            const bool dump=pair.role=="output" && source_==settings.windows[window_].first_source;
            std::string stem="g"+std::to_string(generation_)+"-s"+std::to_string(source_)+"-lane"+std::to_string(pair.lane);
            if(dump)for(unsigned i=0;i<2;++i){std::ofstream file(settings.directory/(stem+(i?"-host.bin":"-native.bin")),std::ios::binary);file.exceptions(std::ios::failbit|std::ios::badbit);const auto& bytes=i?b:a;file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
            log<<"{\"window\":"<<window_<<",\"generation\":"<<generation_<<",\"transport_sequence\":"<<sequence_<<",\"source_sequence\":"<<source_<<",\"stage\":0,\"lane\":"<<pair.lane<<",\"role\":\""<<pair.role<<"\",\"width\":"<<pair.shape.Width<<",\"height\":"<<pair.shape.Height<<",\"format\":"<<pair.shape.Format<<",\"bytes_per_pixel\":"<<pixel_bytes<<",\"bytes\":"<<a.size()<<",\"unequal_bytes\":"<<metrics.unequal_bytes<<",\"unequal_pixels\":"<<metrics.unequal_pixels<<",\"unequal_components\":"<<metrics.unequal_components<<",\"nonfinite_components\":"<<metrics.nonfinite<<",\"max_absolute\":"<<metrics.maximum<<",\"mean_absolute\":"<<(metrics.components?metrics.total/metrics.components:0)
                <<",\"mean_rgb\":"<<(metrics.rgb_components?metrics.rgb_total/metrics.rgb_components:0)<<",\"rms_rgb\":"<<(metrics.rgb_components?std::sqrt(metrics.rgb_squared/metrics.rgb_components):0)
                <<",\"max_rgb\":"<<metrics.rgb_maximum<<",\"relative_rms_rgb\":";
            if(metrics.native_rgb_squared)log<<std::sqrt(metrics.rgb_squared/metrics.native_rgb_squared);else log<<"null";
            log<<",\"first_unequal_pixel\":";
            if(metrics.first==~size_t{})log<<"null";else log<<metrics.first;
            log<<",\"native_resource_format\":"<<pair.native_format<<",\"host_resource_format\":"<<pair.host_format
                <<",\"raw_dump\":"<<(dump?"true":"false")<<",\"native_passthrough\":false}\n";
            output|=pair.role=="output";
        }
        if(!output)log<<"{\"source_sequence\":"<<source_<<",\"error\":\"no_observed_plugin_output\"}\n";
        pairs_.clear();active_=false;++settings.completed;
    }
};
}
