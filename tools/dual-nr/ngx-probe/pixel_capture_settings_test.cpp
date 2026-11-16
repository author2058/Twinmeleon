#include "../../../src/discovery/d3d12_pixel_capture_settings.hpp"
#include "../../../src/backends/reshade/audience_controls.hpp"
#include <iostream>

using namespace twinmeleon;
void Require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
void Write(const std::filesystem::path& file,const std::string& text) {
    std::ofstream output(file,std::ios::binary);output.exceptions(std::ios::failbit|std::ios::badbit);output<<text;
}
int wmain(int argc,wchar_t** argv) {
    try {
        Require(argc==2,"Expected a temporary test directory");
        const std::filesystem::path root=std::filesystem::absolute(argv[1]);
        std::filesystem::create_directories(root);
        const auto ini=root/L"Twinmeleon.ini";
        const std::string valid="[Session]\nworkspace=ignored\n[TwinmeleonDebug]\nPixelCaptureDirectory=\xE6\xB5\x8B\xE8\xAF\x95-output\nPixelCaptureFrames=16\n";
        Write(ini,valid);
        const auto config=pixel_capture::read(ini);
        Require(config.frames==16,"Frame count was not read");
        Require(config.directory==root/L"测试-output","Relative UTF-8 capture path was not resolved from the config directory");
        Require(!std::filesystem::exists(config.directory),"Reading settings created a capture folder");
        for(unsigned i=0;i<20;++i)(void)pixel_capture::read(ini);
        Require(!std::filesystem::exists(config.directory),"Idle settings reads started capture or created output");
        const auto first=pixel_capture::begin(config),second=pixel_capture::begin(config);
        Require(first!=second,"Repeated requests reused an earlier capture folder");
        Require(std::filesystem::is_regular_file(first/L"capture-ready.json"),"Explicit request did not record its trigger");
        std::ifstream ready(first/L"capture-ready.json",std::ios::binary);
        const std::string marker((std::istreambuf_iterator<char>(ready)),{});
        ready.close();
        Require(marker.starts_with("{\"armedAt\":\"") && marker.find("\"trigger\":\"explicit-command\"")!=marker.npos &&
            marker.find("\"sample_target\":16")!=marker.npos,"Capture trigger JSON contract differs");
        for(const std::string value:{"0","-1","1.5","4junk","18446744073709551616",""}) {
            Write(ini,"[TwinmeleonDebug]\nPixelCaptureDirectory=invalid-request\nPixelCaptureFrames="+value+'\n');
            bool rejected=false;try{(void)pixel_capture::read(ini);}catch(const std::runtime_error&){rejected=true;}
            Require(rejected,"Invalid frame count was accepted");
            Require(!std::filesystem::exists(root/L"invalid-request"),"Rejected settings created output");
        }
        for(const std::string text:{std::string("[TwinmeleonDebug]\nPixelCaptureFrames=16\n"),
            std::string("\xEF\xBB\xBF")+valid,std::string("[TwinmeleonDebug]\nPixelCaptureDirectory=\xFF\n")}) {
            Write(ini,text);bool rejected=false;try{(void)pixel_capture::read(ini);}catch(const std::runtime_error&){rejected=true;}
            Require(rejected,"Missing directory or invalid UTF-8/BOM was accepted");
        }
        Write(ini,"[TwinmeleonDebug]\r\nPixelCaptureDirectory=relative-output\r\n[Other]\r\nPixelCaptureFrames=0\r\n");
        Require(pixel_capture::read(ini).frames==16,"Default frames or INI section isolation differs");
        const auto prefix=L"Local\\Twinmeleon.PixelCapture.Test."+std::to_wstring(GetCurrentProcessId());
        audience_controls controls;Require(controls.initialize(prefix),"Control events could not be created");
        Require(controls.poll()==audience_controls::request::none,"Idle command channel produced a request");
        HANDLE event=OpenEventW(EVENT_MODIFY_STATE,FALSE,(prefix+L".PixelCapture").c_str());
        Require(event!=nullptr,"Pixel capture command is unavailable");
        const bool sent=SetEvent(event)!=FALSE;CloseHandle(event);Require(sent,"Capture command failed");
        Require(controls.poll()==audience_controls::request::pixel_capture,"Command did not reach capture");
        Require(controls.poll()==audience_controls::request::none,"Capture command repeated without another trigger");
        std::filesystem::remove_all(root);
        std::cout<<"{\"configUtf8\":true,\"relativePath\":true,\"idleNoCaptureFiles\":true,\"finiteFrameConfiguration\":true,\"invalidInputRejected\":true,\"explicitTrigger\":true,\"repeatFoldersIndependent\":true,\"eventOneShot\":true}\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
