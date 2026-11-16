#include "../src/capture/user_screenshot.hpp"
#include "../src/capture/audience_screenshot.hpp"
#include "../src/compositor/audience_fallback.hpp"
#include "../src/ui/comparison_output_status.hpp"
#include "../src/installation/preference_fields.hpp"
#include <exception>
#include <thread>

namespace {
std::vector<unsigned char> decode_screenshot(const std::filesystem::path& path,unsigned expected_width,unsigned expected_height) {
    using Microsoft::WRL::ComPtr;
    using twinmeleon::screenshot_check;
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICFormatConverter> converter;
    screenshot_check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)),"Screenshot test decoder");
    screenshot_check(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder),"Screenshot test PNG");
    screenshot_check(decoder->GetFrame(0,&frame),"Screenshot test frame");
    UINT width=0,height=0;screenshot_check(frame->GetSize(&width,&height),"Screenshot test size");
    if(width!=expected_width || height!=expected_height)throw std::runtime_error("Screenshot image dimensions changed");
    screenshot_check(factory->CreateFormatConverter(&converter),"Screenshot test converter");
    screenshot_check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom),"Screenshot test BGRA");
    std::vector<unsigned char> pixels(static_cast<size_t>(width)*height*4);
    screenshot_check(converter->CopyPixels(nullptr,width*4,static_cast<UINT>(pixels.size()),pixels.data()),"Screenshot test pixels");
    return pixels;
}
}

void run_user_screenshot_tests() {
    using namespace twinmeleon;
    using namespace twinmeleon::installation;
    for(const auto* name:{"ScreenshotKey","ScreenshotModifiers","OutputScreenshotKey","OutputScreenshotModifiers"})
        if(scope_of("TwinmeleonUI",name)!=preference_scope::settings)throw std::runtime_error("Screenshot shortcut is missing from settings/defaults");
    {
        user_screenshot first,second;
        if(!first.request(screenshot_source::display) || first.request(screenshot_source::audience) || second.request(screenshot_source::audience))
            throw std::runtime_error("Screenshot requests queued while another request was active");
    }
    if(screenshot_in_flight.load())throw std::runtime_error("Abandoned screenshot retained the global busy flag");
    struct output_case {unsigned pair,selected,available,black;};
    constexpr output_case cases[]{
        {0,3,0,3},{0,3,1,2},{0,3,2,1},{0,3,3,0},{0,0,0,0},
        {0,2,0,2},{0,1,0,1},{2,2,0,2},{2,2,2,0},{1,1,0,1},{1,1,1,0}
    };
    for(const auto& value:cases)for(const auto state:{ui::lane_output_state::starting,ui::lane_output_state::waiting_input,
        ui::lane_output_state::preparing_image,ui::lane_output_state::no_image,ui::lane_output_state::error,ui::lane_output_state::ready}) {
        ui::comparison_output_status status;status.selected=value.selected;status.audience=value.available;
        status.spectator={state,state};
        if(status.missing_output_sides(value.pair,true)!=value.black)
            throw std::runtime_error("Screenshot availability used a status label or blacked out a native side");
    }
    std::exception_ptr failure;
    std::thread worker([&]{try {
        SYSTEMTIME time{};time.wYear=2026;time.wMonth=1;time.wDay=2;time.wHour=3;time.wMinute=4;time.wSecond=5;
        const auto directory=std::filesystem::current_path()/L"Temp/ui-screenshots/runs"/
            (L"png-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        const std::vector<unsigned char> pixels{10,20,30,255,200,150,100,255};
        std::filesystem::path first;
        {
        screenshot_files screen(directory,L"测试.game",time,screenshot_source::display);
        write_screenshot_png(screen.file(0),2,1,pixels);
        screenshot_files repeated_screen(directory,L"测试.game",time,screenshot_source::display);
        write_screenshot_png(repeated_screen.file(0),2,1,pixels);
        first=screen.paths[0];
        if(first.filename()!=L"测试.game_20260102-030405_screen.png" || repeated_screen.paths[0].filename()!=L"测试.game_20260102-030405_1_screen.png")
            throw std::runtime_error("Screenshot timestamp or same-second numbering changed");
        screenshot_files output(directory,L"测试.game",time,screenshot_source::audience);
        for(unsigned i=0;i<3;++i)write_screenshot_png(output.file(i),2,1,pixels);
        if(output.paths[0].filename()!=L"测试.game_20260102-030405_output.png" ||
           output.paths[1].filename()!=L"测试.game_20260102-030405_output_A.png" ||
           output.paths[2].filename()!=L"测试.game_20260102-030405_output_B.png")throw std::runtime_error("Audience screenshot names differ");
        // An orphaned lane file must advance the entire next set, including
        // its combined output, without overwriting the existing lane image.
        const auto orphan=directory/screenshot_filename(L"测试.game",time,L"_output_A",1);
        {const auto handle=CreateFileW(orphan.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
         if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Screenshot collision fixture failed");CloseHandle(handle);}
        screenshot_files repeated_output(directory,L"测试.game",time,screenshot_source::audience);
        for(unsigned i=0;i<3;++i)write_screenshot_png(repeated_output.file(i),2,1,pixels);
        if(repeated_output.paths[0].filename()!=L"测试.game_20260102-030405_2_output.png" ||
           repeated_output.paths[1].filename()!=L"测试.game_20260102-030405_2_output_A.png" ||
           repeated_output.paths[2].filename()!=L"测试.game_20260102-030405_2_output_B.png")throw std::runtime_error("Audience screenshot set used inconsistent duplicate numbers");
        if(std::filesystem::exists(directory/screenshot_filename(L"测试.game",time,L"_output",1)))
            throw std::runtime_error("Screenshot collision left an empty combined image");
        }
        screenshot_check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Screenshot decoder COM");
        struct apartment {~apartment(){CoUninitialize();}} apartment_scope;
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
        Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
        screenshot_check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)),"Screenshot test decoder factory");
        screenshot_check(factory->CreateDecoderFromFilename(first.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder),"Screenshot test PNG decode");
        screenshot_check(decoder->GetFrame(0,&frame),"Screenshot test image frame");
        UINT width=0,height=0;screenshot_check(frame->GetSize(&width,&height),"Screenshot test dimensions");
        if(width!=2 || height!=1)throw std::runtime_error("Screenshot PNG dimensions changed");
        screenshot_check(factory->CreateFormatConverter(&converter),"Screenshot test format converter");
        screenshot_check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom),"Screenshot test BGRA conversion");
        std::vector<unsigned char> decoded(pixels.size());
        screenshot_check(converter->CopyPixels(nullptr,8,static_cast<UINT>(decoded.size()),decoded.data()),"Screenshot test pixels");
        if(decoded!=pixels)throw std::runtime_error("Screenshot PNG altered pixel channels");
    }catch(...){failure=std::current_exception();}});
    worker.join();if(failure)std::rethrow_exception(failure);
}

void run_user_screenshot_gpu_tests() {
    using namespace twinmeleon;
    using Microsoft::WRL::ComPtr;
    screenshot_check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Screenshot WARP test COM");
    struct apartment {~apartment(){CoUninitialize();}} apartment_scope;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    screenshot_check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Screenshot WARP device");
    d3d11_pair_renderer renderer;
    if(!renderer.initialize(device.Get()))throw std::runtime_error("Screenshot WARP renderer failed");
    constexpr unsigned width=4,height=2;
    const std::array<std::array<unsigned char,4>,3> colors{{{10,20,30,255},{200,150,100,255},{80,60,40,255}}};
    std::array<ComPtr<ID3D11Texture2D>,3> textures;std::array<ComPtr<ID3D11ShaderResourceView>,3> views;
    for(unsigned i=0;i<3;++i) {
        std::vector<unsigned char> pixels(width*height*4);
        for(size_t p=0;p<pixels.size();p+=4)std::copy(colors[i].begin(),colors[i].end(),pixels.begin()+p);
        D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data{pixels.data(),width*4,0};
        screenshot_check(device->CreateTexture2D(&desc,&data,&textures[i]),"Screenshot WARP input");
        screenshot_check(device->CreateShaderResourceView(textures[i].Get(),nullptr,&views[i]),"Screenshot WARP input view");
    }
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width*2;desc.Height=height;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> output;ComPtr<ID3D11RenderTargetView> target;
    screenshot_check(device->CreateTexture2D(&desc,nullptr,&output),"Screenshot WARP full output");
    screenshot_check(device->CreateRenderTargetView(output.Get(),nullptr,&target),"Screenshot WARP full target");
    const auto directory=std::filesystem::current_path()/L"Temp/ui-screenshots/runs"/
        (L"warp-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    struct output_case {unsigned selected,available;};
    constexpr output_case cases[]{{3,3},{3,1},{3,2},{3,0},{2,0},{2,2},{1,1},{0,0}};
    for(const auto& value:cases) {
        user_screenshot capture;
        if(!capture.request(screenshot_source::audience))throw std::runtime_error("Screenshot WARP request rejected while idle");
        capture.destination(directory);
        ui::comparison_output_status status;status.selected=value.selected;status.audience=value.available;
        const auto black=status.missing_output_sides(0,true);
        const auto inputs=select_audience_inputs(views[0].Get(),views[1].Get(),views[2].Get(),value.available);
        capture_audience_screenshot_lanes(capture,renderer,context.Get(),inputs.a,inputs.b,width,height,desc.Format,black);
        if(capture.pending_audience_lanes())throw std::runtime_error("Screenshot lane snapshots were not captured");
        pair_render_settings settings;settings.layout=pair_layout::side_by_side;settings.show_divider=false;
        if(!renderer.render(context.Get(),target.Get(),inputs.a,inputs.b,width*2,height,settings))throw std::runtime_error("Screenshot combined output failed");
        capture.capture(context.Get(),output.Get());
        // Reusing the render target must not change an already captured frame.
        const float overwritten[]{1,0,1,1};context->ClearRenderTargetView(target.Get(),overwritten);
        std::optional<user_screenshot::result> result;const auto deadline=GetTickCount64()+10000;
        while(!(result=capture.collect())) {
            capture.poll();if(GetTickCount64()>deadline)throw std::runtime_error("Screenshot WARP async save did not complete");
            Sleep(1);
        }
        if(!result->error.empty())throw std::runtime_error(result->error);
        if(screenshot_in_flight.load())throw std::runtime_error("Completed screenshot retained busy flag");
        const auto full=decode_screenshot(result->paths[0],width*2,height);
        for(unsigned side=0;side<2;++side) {
            const auto lane=decode_screenshot(result->paths[side+1],width,height);
            const auto combined=(value.available&(1u<<side))?colors[side]:colors[2];
            const auto expected=(black&(1u<<side))?std::array<unsigned char,4>{0,0,0,255}:combined;
            for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x)for(unsigned c=0;c<4;++c) {
                if(lane[(y*width+x)*4+c]!=expected[c])throw std::runtime_error("Screenshot separate lane pixels differ");
                if(full[(y*width*2+x+side*width)*4+c]!=combined[c])throw std::runtime_error("Screenshot full output did not preserve native fallback");
            }
        }
    }
}
