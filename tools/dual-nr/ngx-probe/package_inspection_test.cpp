#define NOMINMAX
#include "package_inspection.hpp"
#include "environment.hpp"
#include <imgui.h>
#include "environment_panel.hpp"
#include "lane_input_contract.hpp"
#include <cassert>
#include <cstring>
#include "../../../tests/installation_fixture.hpp"

namespace {
void CheckComparisonOutputStages() {
    ngx_host::ComparisonOutputStages stages;
    assert(stages.NeedsNgxLayout(3,3));
    stages.NgxReturned(3);
    stages.BeginScene();
    stages.PresentReturned(2);
    stages.CompleteScene(1);
    // Base NGX returns from either lane do not put layout into a late-only frame.
    assert(!stages.NeedsNgxLayout(3,3));
    assert(!stages.NeedsNgxLayout(3,2)); // Native / Present
    stages.NgxReturned(3);
    stages.NgxReturned(3);
    assert(!stages.NeedsNgxLayout(3,3));
    stages.BeginScene();
    stages.PresentReturned(2);
    stages.NgxReturned(1); // A new early return can arrive during the FX continuation.
    stages.CompleteScene(1);
    assert(!stages.NeedsNgxLayout(3,3));
    stages.BeginScene();
    stages.PresentReturned(2);
    stages.CompleteScene(0); // A switched to an early result; B still returns at Present.
    assert(stages.NeedsNgxLayout(3,3));
    assert(stages.NeedsNgxLayout(1,1));
    assert(!stages.NeedsNgxLayout(2,2));
    assert(!stages.NeedsNgxLayout(0,3)); // A packet completed without a usable image.
    stages.ResetLane(1);
    assert(stages.NeedsNgxLayout(2,2)); // A new lane does not inherit the old route.
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        CheckComparisonOutputStages();
        for(bool owned:{false,true}) {
            assert(ngx_replay::Enabled(ngx_replay::Policy::automatic,owned)==!owned);
            assert(ngx_replay::Enabled(ngx_replay::Policy::always,owned));
            assert(!ngx_replay::Enabled(ngx_replay::Policy::never,owned));
        }
        auto native_output=ngx_host::LaneInputContract::Ngx();
        assert(native_output.UsesReturnedOutput(ngx_host::ngx_stage,0));
        native_output.replay_ngx=false;
        assert(!native_output.UsesReturnedOutput(ngx_host::ngx_stage,0));
        assert(native_output.UsesReturnedOutput(ngx_host::ngx_stage,1));
        ngx_environment::Session first,second;
        first.workspace=second.workspace=L"S:/isolated-test";
        ngx_environment::SessionLane a,b;a.slot=0;b.slot=1;a.id="first";b.id="second";
        a.working_directory=L"lane-a";b.working_directory=L"lane-b";
        first.lanes={a,b};second=first;
        second.lanes[0].label="Changed display name";
        assert(first.Changes(second)==0);
        second.replay[1]=ngx_replay::Policy::never;assert(first.Changes(second)==2);
        second=first;second.replay[0]=ngx_replay::Policy::always;assert(first.Changes(second)==1);
        second=first;second.lanes[1].compatibility.native_object_query=false;assert(first.Changes(second)==2);
        second=first;second.lanes[0].compatibility.replay=ngx_replay::Policy::never;assert(first.Changes(second)==1);
        second=first;
        second.lanes[1].device_proxy=L"new-provider.dll";assert(first.Changes(second)==2);
        second=first;second.lanes.erase(second.lanes.begin());assert(first.Changes(second)==1);
        second.workspace=L"S:/other-workspace";assert(first.Changes(second)==3);
        if(argc!=2)throw std::runtime_error("Expected an explicit test output directory");
        const auto root=std::filesystem::path(argv[1])/L"package-inspection-test";
        std::filesystem::create_directories(root);
        twinmeleon::test::installation_fixture context(root/L"common",root,root);
        ngx_environment::Session empty{root,{},{ngx_replay::Policy::never,ngx_replay::Policy::always}};
        const auto session_path=root/L"replay-session.ini";
        ngx_environment::Save(session_path,empty);
        const auto loaded=ngx_environment::ReadSession(session_path);
        assert((loaded.lanes.empty() && loaded.replay==std::array<ngx_replay::Policy,2>{} && empty.Changes(loaded)==0));
        {std::ofstream legacy(session_path,std::ios::binary|std::ios::trunc);legacy<<"[Session]\nformat=1\nworkspace="<<input_probe::Utf8(root.native())<<"\nlaneA=\nlaneB=\n";}
        assert((ngx_environment::ReadSession(session_path).replay==std::array<ngx_replay::Policy,2>{}));
        const std::string debug_section="[TwinmeleonDebug]\nPixelCaptureDirectory=采集目录\nPixelCaptureFrames=16\n";
        {std::ofstream append(session_path,std::ios::binary|std::ios::app);append<<debug_section;}
        assert(ngx_environment::ReadSession(session_path).lanes.empty());
        ngx_environment::Save(session_path,empty);
        std::string saved_text;assert(twinmeleon::read_preset_text(session_path.c_str(),saved_text));
        assert(saved_text.find(debug_section)!=std::string::npos);
        assert((ngx_environment::ReadSession(session_path).replay==std::array<ngx_replay::Policy,2>{}));
        {std::ofstream rewrite(session_path,std::ios::binary);rewrite<<debug_section<<saved_text.substr(0,saved_text.find(debug_section));}
        assert(ngx_environment::ReadSession(session_path).lanes.empty());
        ngx_environment::Save(session_path,empty);
        assert(twinmeleon::read_preset_text(session_path.c_str(),saved_text) && saved_text.starts_with(debug_section));
        {std::ofstream duplicate(session_path,std::ios::binary|std::ios::app);duplicate<<"[Session]\nformat=1\n";}
        bool duplicate_section=false;try{ngx_environment::ReadSession(session_path);}catch(const std::runtime_error&){duplicate_section=true;}assert(duplicate_section);
        {std::ofstream rewrite(session_path,std::ios::binary);rewrite<<saved_text;}
        std::cout<<"{\"sessionSectionsIndependent\":true,\"debugSectionPreservedOnSave\":true,\"sectionOrderIndependent\":true,\"duplicateSessionRejected\":true}"<<std::endl;
        bool invalid_replay=false;try{ngx_replay::Parse("unknown");}catch(const std::runtime_error&){invalid_replay=true;}assert(invalid_replay);
        assert(ngx_environment::Compatibility::Parse({})==ngx_environment::Compatibility{});
        const auto compatibility_path=root/L"environments"/L"settings"/L"environment.ini";
        std::filesystem::create_directories(compatibility_path.parent_path());
        std::map<std::string,std::string> environment_fields{{"format","2"},{"id","settings"},{"packageDirectory","原插件目录"}};
        ngx_environment::WriteEnvironmentFields(compatibility_path,environment_fields);
        ngx_environment::Panel panel;panel.a="settings";
        ngx_environment::Session applied;applied.workspace=root;applied.lanes.emplace_back();applied.lanes.back().id=panel.a;
        panel.entries.push_back(applied.lanes.back());
        assert(panel.SameChoices(applied));
        const ngx_environment::Compatibility settings{ngx_replay::Policy::never,false};
        ngx_environment::SaveCompatibility(compatibility_path,settings);
        const auto saved_fields=ngx_environment::Fields(compatibility_path,"Environment");
        assert(ngx_environment::ReadCompatibility(compatibility_path)==settings && saved_fields.at("packageDirectory")=="原插件目录");
        assert(!panel.SameChoices(applied)); // A stale list cannot hide a newly saved setting.
        applied.lanes.back().compatibility=settings;
        assert(panel.SameChoices(applied));
        bool bad_query=false;try{ngx_environment::Compatibility::Parse({{"nativeObjectQuery","auto"}});}catch(const std::runtime_error&){bad_query=true;}assert(bad_query);
        const auto profile=root/L"environments"/L"override";std::filesystem::create_directories(profile);
        for(const auto* key:{"inputInterface","apiInterface","helperExe","deviceProxy","apiRuntime","driverMap","driverShutdownAbi","reshadeBasePath","workingDirectory","bootstrapEntry","graphicsApi"}) {
            {std::ofstream out(profile/L"environment.ini",std::ios::binary);out<<"[Environment]\nformat=2\nid=override\npackageDirectory=package\n"<<key<<"=hidden\n";}
            bool rejected=false;try{ngx_environment::Read(root,"override");}catch(const std::runtime_error& error){rejected=std::string(error.what()).find(std::string("unsupported override: ")+key)!=std::string::npos;}assert(rejected);
        }
        wchar_t system[MAX_PATH]{};
        if(!GetSystemDirectoryW(system,MAX_PATH))throw std::runtime_error("System directory read failed");
        const auto original=ngx_package::Image(std::filesystem::path(system)/L"kernel32.dll").Inspect(std::filesystem::path(system)/L"kernel32.dll");
        assert(original && original->dll && original->machine==IMAGE_FILE_MACHINE_AMD64 && original->Has("LoadLibraryExW"));
        const auto renamed=root/L"未知入口.custom";
        std::filesystem::copy_file(original->path,renamed,std::filesystem::copy_options::overwrite_existing);
        std::ofstream(root/L"readme.txt",std::ios::binary)<<"This is not a PE image.\n";
        const auto modules=ngx_package::Inspect(root);
        assert(modules.size()==1 && modules[0].path==renamed && modules[0].exports==original->exports && modules[0].imports==original->imports);
        assert(!modules[0].NgxCallerInterface() && !modules[0].ReShadeRuntime());
        const auto invalid=root/L"broken.dll";
        {std::ofstream output(invalid,std::ios::binary);output.write("MZ",2);}
        bool rejected=false;
        try {ngx_package::Inspect(root);}
        catch(const std::runtime_error& error) {const std::string message=error.what();rejected=message.find("broken.dll")!=std::string::npos && message.find("range exceeds")!=std::string::npos;}
        assert(rejected);
        std::filesystem::remove(invalid);
        input_probe::ReportHostEnvironment("package_inspection_module_identity");
        std::cout<<"{\"packageInspectionTest\":true,\"renamedUnicodeEntry\":true,\"textIgnored\":true,\"malformedPeDiagnostic\":true,\"pluginExecution\":false}"<<std::endl;
        return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<std::endl;return 1;}
}
