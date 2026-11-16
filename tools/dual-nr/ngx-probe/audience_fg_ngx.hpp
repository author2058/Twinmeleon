#pragma once
#include "host_contract.hpp"
#include "audience_fg_contract.hpp"

namespace twmn_audience_fg {
using Microsoft::WRL::ComPtr;
struct InputFrame {
    CommonConstants constants;
    std::uint64_t source=0,constants_serial=0,ready_value=0;
    unsigned view_width=0,view_height=0;
    ComPtr<ID3D12Resource> depth,motion;
    ComPtr<ID3D12Fence> ready;
    ComPtr<ID3D12CommandQueue> native_queue,application_queue;
};
struct NgxApi {
    ngx_abi::ParameterFactory parameters=nullptr;
    ngx_abi::DestroyParameters destroy=nullptr;
    ngx_abi::CreateFeature create=nullptr;
    ngx_abi::EvaluateFeature evaluate=nullptr;
    ngx_abi::ReleaseFeature release=nullptr;
    explicit operator bool()const{return parameters&&destroy&&create&&evaluate&&release;}
};
inline NgxApi native_api;
class GenerationFailure:public std::runtime_error {public:using std::runtime_error::runtime_error;};
inline void CheckFg(HRESULT result,const char* operation) {
    if(FAILED(result))throw GenerationFailure(std::string(operation)+" HRESULT="+std::to_string(static_cast<unsigned>(result)));
}
inline void CheckNgxFg(ngx_abi::Result result,const char* operation) {
    if(ngx_abi::Failed(result))throw GenerationFailure(std::string(operation)+" NGX="+std::to_string(result));
}
struct NgxGenerator {
    NgxApi api;
    ngx_abi::Parameters* parameters=nullptr;
    ngx_abi::Handle* feature=nullptr;
    HANDLE input_event=nullptr;
    std::uint64_t previous_source=0;
    NgxGenerator()=default;
    NgxGenerator(const NgxGenerator&)=delete;
    void Shutdown() noexcept {
        if(feature){const auto status=api.release(feature);feature=nullptr;
            if(ngx_abi::Failed(status) && report)report("audience_fg_error",",\"operation\":\"release_feature\",\"result\":"+std::to_string(status));}
        if(parameters){const auto status=api.destroy(parameters);parameters=nullptr;
            if(ngx_abi::Failed(status) && report)report("audience_fg_error",",\"operation\":\"destroy_parameters\",\"result\":"+std::to_string(status));}
        if(input_event){CloseHandle(input_event);input_event=nullptr;}
    }
    ~NgxGenerator(){Shutdown();}
    void Initialize(const NgxApi& functions,ID3D12GraphicsCommandList* commands,unsigned width,unsigned height) {
        api=functions;
        CheckNgxFg(api.parameters(&parameters),"Audience FG parameters");
        input_event=CreateEventW(nullptr,TRUE,TRUE,nullptr);
        if(!input_event)throw GenerationFailure("Audience FG input event win32="+std::to_string(GetLastError()));
        parameters->Set("CreationNodeMask",1u);parameters->Set("VisibilityNodeMask",1u);
        parameters->Set("Width",static_cast<int>(width));parameters->Set("Height",static_cast<int>(height));
        parameters->Set("DLSSG.BackbufferFormat",static_cast<unsigned>(DXGI_FORMAT_R8G8B8A8_UNORM));
        parameters->Set("Enable.OFA",1u);parameters->Set("DLSSG.EnableInterp",1u);
        parameters->Set("DLSSG.DynamicResolution",0u);
        parameters->Set("DLSSG.InternalWidth",0u);parameters->Set("DLSSG.InternalHeight",0u);
        constexpr const char* rectangles[][4]={
            {"DLSSG.MVecsSubrectBaseX","DLSSG.MVecsSubrectBaseY","DLSSG.MVecsSubrectWidth","DLSSG.MVecsSubrectHeight"},
            {"DLSSG.DepthSubrectBaseX","DLSSG.DepthSubrectBaseY","DLSSG.DepthSubrectWidth","DLSSG.DepthSubrectHeight"},
            {"DLSSG.OutputInterpolatedSubrectBaseX","DLSSG.OutputInterpolatedSubrectBaseY","DLSSG.OutputInterpolatedSubrectWidth","DLSSG.OutputInterpolatedSubrectHeight"},
            {"DLSSG.BackbufferSubrectBaseX","DLSSG.BackbufferSubrectBaseY","DLSSG.BackbufferSubrectWidth","DLSSG.BackbufferSubrectHeight"}};
        for(const auto& keys:rectangles){parameters->Set(keys[0],0u);parameters->Set(keys[1],0u);parameters->Set(keys[2],width);parameters->Set(keys[3],height);}
        CheckNgxFg(api.create(commands,ngx_abi::frame_generation,parameters,&feature),"Audience FG create");
    }
    void Evaluate(ID3D12GraphicsCommandList* commands,ID3D12CommandQueue* queue,ID3D12CommandAllocator* allocator,
        const InputFrame& input,ID3D12Resource* color,ID3D12Resource* depth,ID3D12Resource* motion,
        ID3D12Resource* generated,ID3D12Resource* real) {
        auto* p=parameters;
        p->Set("DLSSG.CmdQueue",static_cast<void*>(queue));p->Set("DLSSG.CmdAlloc",static_cast<void*>(allocator));
        ResetEvent(input_event);p->Set("DLSSG.FenceEvent",input_event);
        p->Set("DLSSG.Backbuffer",color);p->Set("DLSSG.HUDLess",static_cast<ID3D12Resource*>(nullptr));
        p->Set("DLSSG.UI",static_cast<ID3D12Resource*>(nullptr));
        p->Set("DLSSG.Depth",depth);p->Set("DLSSG.MVecs",motion);
        p->Set("DLSSG.OutputInterpolated",generated);p->Set("DLSSG.OutputReal",real);
        p->Set("DLSSG.ColorBuffersHDR",0u);
        const auto& c=input.constants;const auto scale=FullSbsMotion(c,input.view_width,input.view_height);
        p->Set("DLSSG.MvecScaleX",scale.pixel_x);p->Set("DLSSG.MvecScaleY",scale.pixel_y);
        p->Set("DLSSG.MvecDilated",static_cast<unsigned>(c.dilated==1));
        p->Set("DLSSG.CameraMotionIncluded",static_cast<unsigned>(c.camera_motion==1));
        p->Set("DLSSG.DepthInverted",static_cast<unsigned>(c.depth_inverted==1));
        p->Set("DLSSG.OrthoProjection",static_cast<unsigned>(c.orthographic==1));
        const char* matrices[]={"DLSSG.CameraViewToClip","DLSSG.ClipToCameraView","DLSSG.ClipToPrevClip","DLSSG.PrevClipToClip"};
        const unsigned indices[]={0,1,3,4};
        for(unsigned i=0;i<4;++i)p->Set(matrices[i],const_cast<float*>(c.transforms[indices[i]].data()));
        const char* vectors[][3]={{"DLSSG.CameraPosX","DLSSG.CameraPosY","DLSSG.CameraPosZ"},
            {"DLSSG.CameraUpX","DLSSG.CameraUpY","DLSSG.CameraUpZ"},
            {"DLSSG.CameraRightX","DLSSG.CameraRightY","DLSSG.CameraRightZ"},
            {"DLSSG.CameraForwardX","DLSSG.CameraForwardY","DLSSG.CameraForwardZ"}};
        const std::array<float,3>* values[]={&c.position,&c.up,&c.right,&c.forward};
        for(unsigned i=0;i<4;++i)for(unsigned axis=0;axis<3;++axis)
            p->Set(vectors[i][axis],(*values[i])[axis]);
        p->Set("DLSSG.CameraNear",c.near_plane);p->Set("DLSSG.CameraFar",c.far_plane);
        p->Set("DLSSG.CameraFOV",c.fov);p->Set("DLSSG.CameraAspectRatio",c.aspect);
        p->Set("DLSSG.CameraPinholeOffsetX",c.pinhole[0]);p->Set("DLSSG.CameraPinholeOffsetY",c.pinhole[1]);
        const auto mv=input.motion->GetDesc();
        p->Set("DLSSG.JitterOffsetX",c.jitter[0]*input.view_width/static_cast<float>(mv.Width));
        p->Set("DLSSG.JitterOffsetY",c.jitter[1]*input.view_height/mv.Height);
        p->Set("DLSSG.NumFrames",1);p->Set("DLSSG.NotRenderingGameFrames",0u);
        p->Set("DLSSG.MultiFrameCount",1u);p->Set("DLSSG.MultiFrameIndex",1u);
        p->Set("DLSSG.IsRecording",1u);
        p->Set("DLSSG.Reset",static_cast<unsigned>(!previous_source || input.source!=previous_source+1 || c.reset==1));
        CheckNgxFg(api.evaluate(commands,feature,p,nullptr),"Audience FG evaluate");previous_source=input.source;
    }
};
}
