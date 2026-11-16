#include "../src/ui/workspace_runtime_files.hpp"
#include <stdexcept>

void run_workspace_runtime_files_tests() {
    using namespace twinmeleon::ui::workspace_files;
    const auto parent=fs::current_path()/L"Temp/product/build/workspace-file-tests";
    fs::create_directories(parent);
    const auto fixture=parent/(std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if(!fs::create_directory(fixture))throw std::runtime_error("Workspace test fixture already exists");
    const auto source=fixture/L"old",target=fixture/L"new",external=fixture/L"external";
    auto require=[](bool yes,const char* reason){if(!yes)throw std::runtime_error(reason);};
    auto write=[](const fs::path& path,const std::string& value){fs::create_directories(path.parent_path());std::ofstream out(path,std::ios::binary);out<<value;if(!out)throw std::runtime_error("Workspace fixture write failed");};
    auto read=[](const fs::path& path){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Workspace fixture read failed");return std::string(std::istreambuf_iterator<char>(in),{});};
    write(source/L"environments/demo/environment.ini","[Environment]\npackageDirectory="+utf8((source/L"custompkg").native())+"\nstateDirectory="+utf8((source/L"state").native())+"\n");
    write(source/L"custompkg/model.dll","new-model");
    write(source/L"custompkg/config.ini","parameter=75\n");
    write(source/L"custompkg/OptiScaler.log","history");
    write(source/L"custompkg/READ ME.txt","not-runtime");
    write(source/L"custompkg/setup_windows.bat","not-executed");
    write(source/L"custompkg/Twinmeleon.Test.exe","test-only");
    const auto original_reshade="[ADDON]\nAddonPath="+utf8((source/L"custompkg").native())+"\nPrivateLabel="+utf8(source.native())+"\n";
    write(source/L"state/ReShade.ini",original_reshade);
    write(source/L"runtimes/dxgi.dll","runtime");
    write(source/L"ngx-probe/Twinmeleon.NgxHost.exe","helper");
    write(source/L"ngx-probe/unrelated-test.exe","test");
    write(source/L"compatibility/driver-info.bin","map");
    write(source/L"logs/Twinmeleon.Logging.ini","[Logging]\nlevel=info\n");
    write(source/L"logs/twmn-previous.jsonl","history");
    write(source/L"acceptance/report.json","evidence");
    write(external/L"keep.dll","external");
    write(target/L"unrelated.txt","keep");
    write(fixture/L"foreign.dll","old-model");fs::create_directories(target/L"custompkg");
    fs::create_hard_link(fixture/L"foreign.dll",target/L"custompkg/model.dll");
    const auto planned=make_plan(source,target,{source/L"custompkg",source/L"state",external});
    require(planned.files.size()==5,"Workspace manifest included public program files or omitted plugin files");
    require(equal(L"S:/Root",L"s:\\root"),"Workspace path comparison is not slash/case independent");
    bool rejected=false;
    try{make_plan(source,source/L"nested",{});}catch(const std::runtime_error&){rejected=true;}
    require(rejected,"Nested workspace was accepted");
    rejected=false;
    try{transfer(planned,[]{throw std::runtime_error("expected validation rejection");});}
    catch(const std::runtime_error& error){rejected=std::string(error.what())=="expected validation rejection";}
    require(rejected && read(source/L"custompkg/model.dll")=="new-model","Workspace validation failure deleted the original or lost the original error");
    require(read(fixture/L"foreign.dll")=="old-model","Workspace overwrite modified a shared hard-link inode");
    bool committed=false;
    const auto moved=transfer(planned,[&]{
        require(read(target/L"custompkg/model.dll")=="new-model","Workspace target was not populated before commit");
        committed=true;
    });
    require(committed && moved.files==5 && moved.cleanup_error.empty(),"Workspace move did not complete");
    require(fs::exists(source/L"ngx-probe/Twinmeleon.NgxHost.exe")&&fs::exists(source/L"compatibility/driver-info.bin")&&fs::exists(source/L"runtimes/dxgi.dll"),"Workspace migration moved public program files");
    require(fs::is_directory(source) && fs::is_directory(source/L"runtimes"),"Workspace move deleted original empty directories");
    require(!fs::exists(source/L"custompkg/model.dll") && fs::exists(source/L"custompkg/OptiScaler.log"),"Workspace did not cut runtime files while retaining logs");
    require(read(target/L"unrelated.txt")=="keep" && fs::exists(source/L"acceptance/report.json") && fs::exists(external/L"keep.dll"),"Workspace move touched unrelated contents");
    const auto config=read(target/L"state/ReShade.ini");
    require(config.find("AddonPath="+utf8(fs::weakly_canonical(target/L"custompkg").native()))!=config.npos,"Workspace ReShade path was not retargeted");
    require(config.find("PrivateLabel="+utf8(source.native()))!=config.npos,"Workspace move rewrote a plugin-private field");
    require(read(target/L"environments/demo/environment.ini").find(utf8(fs::weakly_canonical(target/L"custompkg").native()))!=std::string::npos,"Workspace environment absolute path was not retargeted");
    require(within(parent,fixture) && fixture!=parent,"Workspace fixture cleanup escaped its root");
    fs::remove_all(fixture);
}
