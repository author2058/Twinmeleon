#define NOMINMAX
#include "environment_usage.hpp"
#include <cassert>
#include <iostream>

namespace fs=std::filesystem;
using ngx_environment::usage::Handle;
std::wstring Quote(const fs::path& path){return L"\""+path.native()+L"\"";}
struct Child {
    HANDLE process=nullptr,stop=nullptr,ready=nullptr;
    Child(const fs::path& image,const std::wstring& arguments) {
        auto command=Quote(image)+L" "+arguments;
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION info{};Sleep(500);
        if(!CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&info))
            throw std::runtime_error("Fixture CreateProcess failed");
        process=info.hProcess;CloseHandle(info.hThread);
    }
    Child(const Child&)=delete;
    ~Child(){if(stop)SetEvent(stop);if(process){Sleep(500);WaitForSingleObject(process,10000);CloseHandle(process);}if(stop)CloseHandle(stop);if(ready)CloseHandle(ready);}
};
int Hold(const wchar_t* stop_name,const wchar_t* ready_name) {
    Handle stop(OpenEventW(SYNCHRONIZE,FALSE,stop_name)),ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,ready_name));
    if(!stop.value || !ready.value || !SetEvent(ready.value))throw std::runtime_error("Fixture events failed");
    if(WaitForSingleObject(stop.value,30000)!=WAIT_OBJECT_0)throw std::runtime_error("Fixture was not released");
    return 0;
}
struct Fixture {
    std::wstring stop_name,ready_name;
    HANDLE stop=nullptr,ready=nullptr;
    Fixture(const wchar_t* label) {
        const auto prefix=L"Local\\Twmn.EnvironmentUsage."+std::to_wstring(GetCurrentProcessId())+L"."+label;
        stop_name=prefix+L".stop";ready_name=prefix+L".ready";
        stop=CreateEventW(nullptr,TRUE,FALSE,stop_name.c_str());ready=CreateEventW(nullptr,TRUE,FALSE,ready_name.c_str());
        if(!stop || !ready)throw std::runtime_error("Fixture event creation failed");
    }
    ~Fixture(){SetEvent(stop);CloseHandle(ready);CloseHandle(stop);}
    std::wstring Arguments()const{return L"\""+stop_name+L"\" \""+ready_name+L"\"";}
    void Wait(){if(WaitForSingleObject(ready,10000)!=WAIT_OBJECT_0)throw std::runtime_error("Fixture did not become ready");}
};
ngx_environment::Environment Environment(const fs::path& root) {
    ngx_environment::Environment env;env.id="selected";env.label="独立插件环境";env.working_directory=root;env.reshade_base=root;return env;
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==4 && wcscmp(argv[1],L"--hold")==0)return Hold(argv[2],argv[3]);
        if(argc==5 && wcscmp(argv[1],L"--owner")==0) {
            Child host(argv[2],L"--hold \""+std::wstring(argv[3])+L"\" \""+argv[4]+L"\"");
            Handle stop(OpenEventW(SYNCHRONIZE,FALSE,argv[3]));
            if(!stop.value || WaitForSingleObject(stop.value,30000)!=WAIT_OBJECT_0)throw std::runtime_error("Owner fixture was not released");
            return 0;
        }
        if(argc==4 && wcscmp(argv[1],L"--probe")==0) {
            const auto env=Environment(argv[2]);
            try {ngx_environment::usage::Check(env);std::cout<<"available\n";return 0;}
            catch(const ngx_environment::usage::Conflict& error) {
                std::cout<<error.Message(wcscmp(argv[3],L"zh")==0)<<'\n';return 2;
            }
        }
        if(argc!=2)throw std::runtime_error("Expected fixture directory or --probe directory en/zh");
        const auto root=fs::absolute(argv[1]),self=fs::absolute(argv[0]);
        const auto own=root/L"own",other=root/L"other",unused=root/L"unused";
        for(const auto& directory:{own,other,unused})fs::create_directories(directory);
        const auto own_image=own/L"Twinmeleon.NgxHost.exe",other_image=other/L"Twinmeleon.NgxHost.exe";
        fs::copy_file(self,own_image,fs::copy_options::overwrite_existing);
        fs::copy_file(self,other_image,fs::copy_options::overwrite_existing);
        ngx_environment::usage::Check(Environment(unused));
        ngx_environment::usage::Check(ngx_environment::Session{});
        {
            Fixture own_events(L"own");Child own_host(own_image,L"--hold "+own_events.Arguments());own_events.Wait();
            ngx_environment::usage::Check(Environment(own)); // Own game's live host is not a conflict.
            {
                Fixture other_events(L"other");Child owner(self,L"--owner "+Quote(other_image)+L" "+other_events.Arguments());other_events.Wait();
                ngx_environment::usage::Check(Environment(own));
                ngx_environment::usage::Check(Environment(unused));
                auto alias=Environment(other/L".");alias.id="another-id";alias.label="另一个名称";
                bool rejected=false;
                try {ngx_environment::usage::Check(alias);}
                catch(const ngx_environment::usage::Conflict& error) {
                    rejected=true;
                    assert(error.game==input_probe::Utf8(self.filename().native()));
                    assert(error.environment==alias.label && error.host_pid!=GetCurrentProcessId());
                    assert(error.Message(true).find("正被")!=std::string::npos);
                    assert(error.Message(false).find("is in use by "+error.game)!=std::string::npos);
                    assert(error.Message(true).find(error.game)!=std::string::npos);
                }
                assert(rejected);
                SetEvent(other_events.stop);
            }
            ngx_environment::usage::Check(Environment(other)); // Exit releases occupancy without stale state.
            ngx_environment::usage::Check(Environment(own));
            SetEvent(own_events.stop);
        }
        ngx_environment::usage::Conflict unknown(Environment(other),"",123);
        assert(unknown.Message(true).find("其他游戏")!=std::string::npos);
        std::cout<<"environment usage: own game, other game, directory aliases, independent roots, localized owner and exit release passed\n";
        return 0;
    } catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
