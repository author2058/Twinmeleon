#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace twinmeleon {
enum class screenshot_source { display,audience };
inline std::atomic<bool> screenshot_in_flight=false;
inline void screenshot_check(HRESULT result,const char* operation) {
    if(FAILED(result))throw std::runtime_error(std::string(operation)+" HRESULT="+std::to_string(static_cast<unsigned long>(result)));
}
inline std::wstring screenshot_filename(const std::wstring& executable,const SYSTEMTIME& time,
    const wchar_t* suffix,unsigned duplicate=0) {
    wchar_t stamp[32]{};
    swprintf_s(stamp,L"%04u%02u%02u-%02u%02u%02u",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond);
    return executable+L"_"+stamp+(duplicate?L"_"+std::to_wstring(duplicate):L"")+suffix+L".png";
}
// Reserve the whole output set together so a same-second collision cannot give
// the three files different sequence numbers or overwrite an existing image.
class screenshot_files {
    std::array<HANDLE,3> files_{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE};
    DWORD close(bool discard) noexcept {
        DWORD failure=0;
        for(auto& file:files_)if(file!=INVALID_HANDLE_VALUE) {
            if(discard){FILE_DISPOSITION_INFO info{TRUE};
                if(!SetFileInformationByHandle(file,FileDispositionInfo,&info,sizeof(info)) && !failure)failure=GetLastError();}
            CloseHandle(file);file=INVALID_HANDLE_VALUE;
        }
        return failure;
    }
public:
    std::array<std::filesystem::path,3> paths;
    const unsigned count;
    screenshot_files(const std::filesystem::path& directory,const std::wstring& executable,const SYSTEMTIME& time,screenshot_source source)
        :count(source==screenshot_source::display?1u:3u) {
        if(!directory.is_absolute())throw std::invalid_argument("Screenshot destination is invalid");
        std::filesystem::create_directories(directory);
        for(unsigned duplicate=0;;++duplicate) {
            bool collision=false;
            for(unsigned i=0;i<count;++i) {
                const auto suffix=source==screenshot_source::display?L"_screen":i==0?L"_output":i==1?L"_output_A":L"_output_B";
                paths[i]=directory/screenshot_filename(executable,time,suffix,duplicate);
            }
            for(unsigned i=0;i<count;++i) {
                files_[i]=CreateFileW(paths[i].c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(files_[i]!=INVALID_HANDLE_VALUE)continue;
                const auto error=GetLastError();const auto cleanup=close(true);
                if(!cleanup && (error==ERROR_FILE_EXISTS || error==ERROR_ALREADY_EXISTS)){collision=true;break;}
                throw std::runtime_error("Screenshot file creation failed win32="+std::to_string(error)+
                    (cleanup?"; reservation cleanup failed win32="+std::to_string(cleanup):""));
            }
            if(!collision)break;
        }
    }
    screenshot_files(const screenshot_files&)=delete;
    screenshot_files& operator=(const screenshot_files&)=delete;
    ~screenshot_files(){close(false);}
    HANDLE file(unsigned index)const{return files_.at(index);}
};
inline void write_screenshot_png(HANDLE file,unsigned width,unsigned height,const std::vector<unsigned char>& bgra) {
    using Microsoft::WRL::ComPtr;
    if(file==INVALID_HANDLE_VALUE || !width || !height || bgra.size()!=static_cast<size_t>(width)*height*4)
        throw std::invalid_argument("Screenshot destination or pixel dimensions are invalid");
    screenshot_check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Screenshot COM initialization");
    struct apartment {~apartment(){CoUninitialize();}} apartment_scope;
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IStream> stream;
    screenshot_check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)),"Screenshot PNG factory");
    screenshot_check(CreateStreamOnHGlobal(nullptr,TRUE,&stream),"Screenshot PNG stream");
    screenshot_check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder),"Screenshot PNG encoder");
    screenshot_check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Screenshot PNG initialization");
    screenshot_check(encoder->CreateNewFrame(&frame,nullptr),"Screenshot PNG frame");
    screenshot_check(frame->Initialize(nullptr),"Screenshot PNG frame initialization");
    screenshot_check(frame->SetSize(width,height),"Screenshot PNG dimensions");
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    screenshot_check(frame->SetPixelFormat(&format),"Screenshot PNG pixel format");
    if(!IsEqualGUID(format,GUID_WICPixelFormat32bppBGRA))throw std::runtime_error("Screenshot PNG encoder changed the pixel format");
    screenshot_check(frame->WritePixels(height,width*4,static_cast<UINT>(bgra.size()),const_cast<BYTE*>(bgra.data())),"Screenshot PNG pixels");
    screenshot_check(frame->Commit(),"Screenshot PNG frame commit");
    screenshot_check(encoder->Commit(),"Screenshot PNG commit");
    STATSTG info{};screenshot_check(stream->Stat(&info,STATFLAG_NONAME),"Screenshot PNG byte count");
    HGLOBAL memory{};screenshot_check(GetHGlobalFromStream(stream.Get(),&memory),"Screenshot PNG memory");
    const auto* bytes=static_cast<const BYTE*>(GlobalLock(memory));
    if(!bytes)throw std::runtime_error("Screenshot PNG memory lock failed");
    struct unlock {HGLOBAL memory;~unlock(){GlobalUnlock(memory);}} unlocked{memory};
    for(ULONGLONG offset=0;offset<info.cbSize.QuadPart;) {
            const auto count=static_cast<DWORD>(std::min<ULONGLONG>(info.cbSize.QuadPart-offset,MAXDWORD));DWORD written=0;
            if(!WriteFile(file,bytes+static_cast<size_t>(offset),count,&written,nullptr) || !written) {
                const auto error=GetLastError();FILE_DISPOSITION_INFO discard{TRUE};
                const bool removed=SetFileInformationByHandle(file,FileDispositionInfo,&discard,sizeof(discard))!=FALSE;
                throw std::runtime_error("Screenshot write failed win32="+std::to_string(error)+(removed?"":"; incomplete file could not be removed"));
            }
            offset+=written;
    }
}

// One request owns both the GPU snapshot and background writer. No work or
// framebuffer readback occurs while idle, and other runtimes share the busy flag.
class user_screenshot {
    using texture=Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    struct request_state {
        screenshot_source source;SYSTEMTIME time{};std::filesystem::path directory;std::array<std::filesystem::path,3> paths;std::string error;
        std::atomic<bool> done=false;
        explicit request_state(screenshot_source value):source(value){GetLocalTime(&time);}
        ~request_state(){screenshot_in_flight.store(false,std::memory_order_release);}
    };
    struct image {std::vector<unsigned char> pixels;unsigned width{},height{};};
    struct write_job {
        std::shared_ptr<request_state> request;std::array<image,3> images;HMODULE module;
    };
    struct snapshot {texture staging;D3D11_TEXTURE2D_DESC desc{};};
    std::shared_ptr<request_state> request_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11Query> copied_;
    std::array<snapshot,3> snapshots_;
    unsigned captured_=0;
    bool submitted_=false;
    static DWORD WINAPI write_thread(void* value) noexcept {
        auto job=std::unique_ptr<write_job>(static_cast<write_job*>(value));const auto module=job->module;
        try {
            wchar_t image[32768]{};const auto count=GetModuleFileNameW(nullptr,image,static_cast<DWORD>(std::size(image)));
            if(!count || count>=std::size(image))throw std::runtime_error("Screenshot executable name is unavailable");
            screenshot_files files(job->request->directory,std::filesystem::path(image).stem().native(),job->request->time,job->request->source);
            for(unsigned i=0;i<files.count;++i) {
                const auto& pixels=job->images[i];write_screenshot_png(files.file(i),pixels.width,pixels.height,pixels.pixels);
                job->request->paths[i]=files.paths[i];
            }
        } catch(const std::exception& error){job->request->error=error.what();}
        job->request->done.store(true,std::memory_order_release);
        job.reset();
        // Keep our code mapped through normal add-on unload; never join a disk
        // writer from runtime destruction or the Windows loader lock.
        FreeLibraryAndExitThread(module,0);
    }
    void release_gpu(){copied_.Reset();for(auto& image:snapshots_)image.staging.Reset();context_.Reset();}
public:
    struct result {std::array<std::filesystem::path,3> paths;std::string error;};
    bool request(screenshot_source source) {
        if(request_)return false;
        bool idle=false;if(!screenshot_in_flight.compare_exchange_strong(idle,true,std::memory_order_acq_rel))return false;
        try{request_=std::make_shared<request_state>(source);submitted_=false;captured_=0;}
        catch(...){screenshot_in_flight.store(false,std::memory_order_release);throw;}
        return true;
    }
    void destination(const std::filesystem::path& value) {
        if(value.empty() || !value.is_absolute())throw std::runtime_error("Screenshot workspace is unavailable");
        request_->directory=value;
    }
    bool pending(screenshot_source source)const{return request_ && !submitted_ && !request_->done.load(std::memory_order_acquire) && request_->source==source;}
    bool pending_audience_lanes()const{return pending(screenshot_source::audience) && (captured_&6u)!=6u;}
    void fail(const std::string& error){if(request_){release_gpu();request_->error=error;request_->done.store(true,std::memory_order_release);}}
    void capture(ID3D11DeviceContext* context,ID3D11Texture2D* source,unsigned index=0) {
        if(!request_ || submitted_ || request_->done.load(std::memory_order_acquire))return;
        try {
            if(!context || !source)throw std::runtime_error("Screenshot final surface is unavailable");
            if(index>2 || (request_->source==screenshot_source::display && index))throw std::invalid_argument("Screenshot image index is invalid");
            if(captured_&(1u<<index))return;
            if(context_ && context_.Get()!=context)throw std::runtime_error("Screenshot batch changed its graphics context");
            auto& snapshot=snapshots_[index];auto& desc=snapshot.desc;
            source->GetDesc(&desc);
            if(desc.SampleDesc.Count!=1 || desc.MipLevels!=1 || desc.ArraySize!=1)
                throw std::runtime_error("Screenshot requires a single-sample final surface");
            switch(desc.Format) {
            case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            case DXGI_FORMAT_R10G10B10A2_UNORM:break;
            default:throw std::runtime_error("Unsupported screenshot surface format="+std::to_string(desc.Format));
            }
            Microsoft::WRL::ComPtr<ID3D11Device> device;source->GetDevice(&device);
            auto staging_desc=desc;staging_desc.Usage=D3D11_USAGE_STAGING;staging_desc.BindFlags=staging_desc.MiscFlags=0;staging_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            screenshot_check(device->CreateTexture2D(&staging_desc,nullptr,&snapshot.staging),"Screenshot staging texture");
            context_=context;context_->CopyResource(snapshot.staging.Get(),source);captured_|=1u<<index;
            if(captured_==(request_->source==screenshot_source::display?1u:7u)) {
                const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};screenshot_check(device->CreateQuery(&query,&copied_),"Screenshot copy marker");
                context_->End(copied_.Get());context_->Flush();submitted_=true;
            }
        } catch(const std::exception& error){fail(error.what());}
    }
    void poll() {
        if(!copied_)return;
        try {
            const auto ready=context_->GetData(copied_.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(ready==S_FALSE)return;screenshot_check(ready,"Screenshot copy completion");
            auto job=std::make_unique<write_job>();job->request=request_;
            const unsigned count=request_->source==screenshot_source::display?1u:3u;
            for(unsigned i=0;i<count;++i) {
            const auto& snapshot=snapshots_[i];const auto& desc=snapshot.desc;auto& output=job->images[i];
            D3D11_MAPPED_SUBRESOURCE mapped{};const auto available=context_->Map(snapshot.staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(available==DXGI_ERROR_WAS_STILL_DRAWING)return;screenshot_check(available,"Screenshot pixel mapping");
            struct unmap {ID3D11DeviceContext* context;ID3D11Texture2D* texture;~unmap(){context->Unmap(texture,0);}} unmapped{context_.Get(),snapshot.staging.Get()};
            output.width=desc.Width;output.height=desc.Height;output.pixels.resize(static_cast<size_t>(desc.Width)*desc.Height*4);
            const bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || desc.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS;
            for(unsigned y=0;y<desc.Height;++y)for(unsigned x=0;x<desc.Width;++x) {
                const auto* source=static_cast<const unsigned char*>(mapped.pData)+static_cast<size_t>(y)*mapped.RowPitch+x*4;
                auto* pixel=output.pixels.data()+(static_cast<size_t>(y)*desc.Width+x)*4;
                if(desc.Format==DXGI_FORMAT_R10G10B10A2_UNORM) {
                    uint32_t packed;std::memcpy(&packed,source,4);
                    for(unsigned channel=0;channel<3;++channel)pixel[channel]=static_cast<unsigned char>((((packed>>((2-channel)*10))&1023)*255+511)/1023);
                } else {pixel[0]=source[bgra?0:2];pixel[1]=source[1];pixel[2]=source[bgra?2:0];}
                pixel[3]=255;
            }
            }
            if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(&write_thread),&job->module))
                throw std::runtime_error("Screenshot writer module could not be retained win32="+std::to_string(GetLastError()));
            const auto module=job->module;const auto thread=CreateThread(nullptr,0,write_thread,job.get(),0,nullptr);
            if(!thread){const auto error=GetLastError();FreeLibrary(module);throw std::runtime_error("Screenshot writer could not start win32="+std::to_string(error));}
            job.release();CloseHandle(thread);
            // All maps are released before their resources; the writer owns only CPU pixels.
            release_gpu();
        } catch(const std::exception& error){fail(error.what());}
    }
    std::optional<result> collect() {
        if(!request_ || !request_->done.load(std::memory_order_acquire))return std::nullopt;
        result value{request_->paths,request_->error};request_.reset();return value;
    }
};
}
