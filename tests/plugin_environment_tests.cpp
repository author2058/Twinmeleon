#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../tools/dual-nr/ngx-probe/environment_files.hpp"
#include "../tools/dual-nr/ngx-probe/environment_diagnostics.hpp"
#include <stdexcept>
#include "installation_fixture.hpp"
#include "../tools/dual-nr/ngx-probe/environment_usage.hpp"
#include <imgui.h>
#include "../tools/dual-nr/ngx-probe/environment_panel.hpp"

void run_plugin_environment_tests() {
    using namespace ngx_environment;
    using namespace ngx_environment::files;
    auto require=[](bool condition,const char* text){if(!condition)throw std::runtime_error(text);};
    FocusScan focus;
    require(!focus.Update(false)&&!focus.Update(true),"Unarmed environment scan fired");
    focus.Arm();require(!focus.Update(true)&&!focus.Update(true),"Create scanned before the game lost focus");
    require(!focus.Update(false)&&!focus.Update(false)&&focus.Update(true)&&!focus.Update(true),"Environment scan did not fire exactly once on return");
    focus.Arm();require(!focus.Update(false)&&focus.Update(true),"Second create did not arm another focus scan");
    const auto parent=fs::current_path()/L"Temp/product/build/environment-tests";
    const auto root=parent/(std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    require(fs::create_directories(root),"Environment fixture already exists");
    auto write=[](const fs::path& path,const std::string& bytes){fs::create_directories(path.parent_path());std::ofstream out(path,std::ios::binary);out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));if(!out)throw std::runtime_error("Environment fixture write failed");};
    auto read=[](const fs::path& path){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Environment fixture read failed");return std::string(std::istreambuf_iterator<char>(in),{});};
    twinmeleon::test::installation_fixture context(root/L"common",root,root);
    const auto other_workspace=parent/L"another-workspace";
    usage::CheckWorkspace(root,other_workspace,{});
    for(const auto& busy_root:{root,other_workspace}) {
        bool conflict=false;
        try{usage::CheckWorkspace(root,other_workspace,{{busy_root/L"environments/busy","other.exe",123}});}
        catch(const usage::Conflict& error){conflict=error.host_pid==123;}
        require(conflict,"Workspace migration ignored another game's writable environment");
    }
    usage::CheckWorkspace(root,other_workspace,{{parent/L"unrelated/environments/free","other.exe",123}});
    Session startup;
    startup.workspace=root;
    require(!startup.synchronous_startup&&startup.AsynchronousStartup(),"Plugin startup must default to asynchronous");
    require(!startup.AsynchronousStartup(true),"Explicit synchronous diagnostic startup was lost");
    const auto startup_path=root/L"startup-session.ini";
    Save(startup_path,startup);
    require(!ReadSession(startup_path).synchronous_startup,"Disabled synchronous startup did not round trip");
    startup.synchronous_startup=true;Save(startup_path,startup);
    require(ReadSession(startup_path).synchronous_startup&&!startup.AsynchronousStartup(),"Enabled synchronous startup did not round trip");
    write(startup_path,"[Session]\nformat=1\nworkspace="+input_probe::Utf8(root.native())+"\nlaneA=\nlaneB=\n");
    require(ReadSession(startup_path).AsynchronousStartup(),"Missing startup setting must retain the disabled default");
    write(startup_path,read(startup_path)+"synchronousStartup=bad\n");
    bool bad_startup=false;try{ReadSession(startup_path);}catch(const std::runtime_error& error){bad_startup=std::string(error.what())=="synchronousStartup requires 0 or 1";}
    require(bad_startup,"Malformed startup settings were silently accepted");
    Session readable;
    try{ReadSession(startup_path,readable);}catch(const std::runtime_error&){}
    require(readable.workspace==root,"A bad startup option discarded the readable workspace");
    SessionLane lane_a,lane_b;lane_a.slot=0;lane_a.id="a";lane_b.slot=1;lane_b.id="b";
    startup.synchronous_startup=false;startup.lanes={lane_a,lane_b};
    auto changed=startup;changed.synchronous_startup=true;
    require(startup.Changes(startup)==0&&changed.Changes(changed)==0,"Unchanged apply must not restart selected lanes in either startup mode");
    require(startup.Changes(changed)==3&&changed.Changes(startup)==3,"Changing startup mode must retire both lanes before switching policy");
    const auto unloaded=changed.Unloaded();
    require(unloaded.lanes.empty()&&unloaded.workspace==changed.workspace&&unloaded.synchronous_startup,"Master OFF discarded the applied synchronous policy");
    require(changed.lanes.size()==2&&changed.Changes(unloaded)==3,"Master OFF changed the saved lane selection or failed to retire both lanes");
    require(changed.SynchronousRetirement(unloaded)&&changed.SynchronousRetirement(startup),"A synchronous session must finish shutdown even when the next startup is asynchronous");
    require(!startup.SynchronousRetirement(startup.Unloaded())&&startup.SynchronousRetirement(changed),"Asynchronous shutdown changed or synchronous apply stopped waiting for old lanes");
    require(startup.SynchronousRetirement(startup.Unloaded(),true),"Diagnostic synchronous mode lost its shutdown policy");
    require(changed.Changes(changed.Unloaded())==3&&unloaded.Changes(changed)==3,"Disable/enable must retire and restore the selected lane slots");
    startup.lanes.erase(startup.lanes.begin());
    require(startup.Changes(startup)==0,"Unchanged single-lane apply must not launch or restart a lane");
    // 2 old policies x 2 new policies x 4 old selections x 4 new selections
    // x 4 per-lane host edits. This is a policy matrix, not GPU/UI acceptance.
    unsigned matrix_rows=0;
    for(unsigned old_sync=0;old_sync<2;++old_sync)for(unsigned new_sync=0;new_sync<2;++new_sync)
    for(unsigned old_mask=0;old_mask<4;++old_mask)for(unsigned new_mask=0;new_mask<4;++new_mask)
    for(unsigned edited=0;edited<4;++edited) {
        Session before,after;before.workspace=after.workspace=root;
        before.synchronous_startup=old_sync!=0;after.synchronous_startup=new_sync!=0;
        for(unsigned slot=0;slot<2;++slot) {
            auto entry=slot?lane_b:lane_a;
            if(old_mask&(1u<<slot))before.lanes.push_back(entry);
            if(edited&(1u<<slot))entry.working_directory=root/(slot?L"edited-b":L"edited-a");
            if(new_mask&(1u<<slot))after.lanes.push_back(entry);
        }
        const auto expected=(old_mask^new_mask)|(edited&old_mask&new_mask)
            |(old_sync!=new_sync?(old_mask|new_mask):0u);
        const bool equal=old_mask==new_mask && old_sync==new_sync && !(edited&old_mask&new_mask);
        require(before.Changes(after)==expected,"Apply matrix selected the wrong lane restart mask");
        require(before.SameConfiguration(after)==equal,"Apply matrix confused unchanged settings with a real change");
        require(before.SameChoices(after.Id(0),after.Id(1),after.replay,after.startup_entry,after.synchronous_startup)==(old_mask==new_mask && old_sync==new_sync),"In-memory Apply comparison performed host discovery or missed a changed choice");
        require(before.SynchronousRetirement(after)==(old_sync||new_sync),"Apply matrix lost the outgoing or requested synchronous shutdown policy");
        const auto disabled=before.Unloaded();
        require(before.Changes(disabled)==old_mask && disabled.Changes(before)==old_mask,"Master matrix did not close/restore exactly the selected slots");
        require(disabled.synchronous_startup==before.synchronous_startup && disabled.lanes.empty(),"Master matrix dropped the policy or retained live selections");
        ++matrix_rows;
    }
    require(matrix_rows==256,"Apply policy matrix is incomplete");
    auto metadata=startup;
    metadata.lanes[0].label="Updated display name";
    require(startup.SameConfiguration(metadata),"Display metadata triggered plugin restart");
    Panel editor;editor.a=startup.Id(0);editor.b=startup.Id(1);editor.synchronous_startup=startup.synchronous_startup;
    for(const auto& lane:startup.lanes)editor.entries.push_back(lane);
    require(editor.SameChoices(startup),"Unchanged environment settings required rediscovery");
    editor.entries[0].compatibility.native_object_query=false;
    require(!editor.SameChoices(startup),"Changing only native object queries was incorrectly skipped by Apply");
    editor.entries[0].compatibility=startup.lanes[0].compatibility;
    editor.entries[0].compatibility.replay=ngx_replay::Policy::never;
    require(!editor.SameChoices(startup),"Changing only environment replay policy was incorrectly skipped by Apply");
    auto inactive=startup;
    inactive.replay[0]=ngx_replay::Policy::never;
    require(!startup.SameConfiguration(inactive)&&startup.Changes(inactive)==0,"An inactive-lane setting was lost or restarted an unrelated host");
    auto choices=startup;
    require(choices.SameChoices(choices.Id(0),choices.Id(1),choices.replay,choices.startup_entry,choices.synchronous_startup),"Unchanged Apply required a real package directory");
    choices.startup_entry[1]="alternate.dll";
    require(!startup.SameChoices(choices.Id(0),choices.Id(1),choices.replay,choices.startup_entry,choices.synchronous_startup),"Explicit startup entry changes were skipped before discovery");
    choices=startup;choices.replay[0]=ngx_replay::Policy::never;
    require(!startup.SameChoices(choices.Id(0),choices.Id(1),choices.replay,choices.startup_entry,choices.synchronous_startup),"Inactive replay changes were skipped before saving");
    write(root/L"ngx-probe/Twinmeleon.NgxHost.exe","fixture host, not executed");
    require(List(root).empty(),"Clean workspace did not have an empty environment list");
    const auto a=Create(root,"新插件环境 1");
    require(fs::is_regular_file(a.working_directory/L"Twinmeleon.NgxHost.exe"),"New installation directory has no host EXE");
    require(dependencies::Placeholder().size()==1024 && dependencies::IsPlaceholder(a.working_directory/dependencies::library_name),"Offline creation did not prepare the exact text-only installer placeholder");
    require(!dependencies::RuntimeLibrary(a.working_directory/dependencies::library_name),"Installer placeholder was accepted as a runtime DLL");
    const auto game_root=root/L"game",game_exe=game_root/L"Binaries/Win64/game.exe";
    write(game_exe,"fixture game, not executed");
    const auto no_library=dependencies::Discover(game_exe);
    require(no_library.library.empty(),"Missing game SR library was invented");
    auto prepared=PrepareDependencies(root,a.id,no_library);
    require(prepared.action==dependencies::Action::placeholder_removed&&!fs::exists(a.working_directory/dependencies::library_name),"Known game without DLSS retained the installer placeholder");
    require(HostOnlyInstallation(a.working_directory),"Removing a placeholder broke host-only environment classification");
    prepared=PrepareDependencies(root,a.id,std::nullopt);
    require(prepared.action==dependencies::Action::placeholder_created,"Offline preparation did not restore its installer marker");
    const auto user_text=root/L"user-nvngx_dlss.dll";write(user_text,std::string(1024,'x'));
    require(!dependencies::RemovePlaceholder(user_text)&&read(user_text)==std::string(1024,'x'),"Placeholder removal erased another same-sized file");
    std::array<wchar_t,32768> system{};const auto system_length=GetSystemDirectoryW(system.data(),static_cast<UINT>(system.size()));
    require(system_length&&system_length<system.size(),"System DLL fixture path unavailable");
    const auto nested_library=game_root/L"Plugins/Upscaler/Binaries/ThirdParty/Win64/nvngx_dlss.dll";
    fs::create_directories(nested_library.parent_path());fs::copy_file(fs::path(system.data())/L"version.dll",nested_library);
    const auto game=dependencies::Discover(game_exe);
    require(game.library==nested_library,"Standard Binaries project search missed the game's nested library");
    prepared=PrepareDependencies(root,a.id,game);
    require(prepared.action==dependencies::Action::library_copied&&read(a.working_directory/dependencies::library_name)==read(nested_library),"Real game library did not replace the exact placeholder");
    const auto origin=ReadFields(root,a.id);
    require(fs::equivalent(fs::path(Wide(origin.at("dlssSource"))),nested_library)&&!origin.at("dlssVersion").empty()&&origin.at("dlssPreparedUtc").size()==17,"Prepared library lost source/version/time metadata");
    require(HostOnlyInstallation(a.working_directory),"A prepared SR dependency was incorrectly treated as an installed plugin");
    const auto saved=read(a.working_directory/dependencies::library_name);
    require(PrepareDependencies(root,a.id,no_library).action==dependencies::Action::unchanged&&read(a.working_directory/dependencies::library_name)==saved,"A later game without DLSS deleted a real library");
    write(game_root/L"Binaries/Win64/nvngx_dlss.dll",saved);
    require(dependencies::Discover(game_exe).library==game_exe.parent_path()/dependencies::library_name,"Adjacent game library did not take priority over recursive discovery");
    require(dependencies::Discover(game_exe,nested_library).library==nested_library,"Observed loaded module did not take priority over directory discovery");
    const auto no_sr=Create(root,"No SR",no_library);
    require(!fs::exists(no_sr.working_directory/dependencies::library_name)&&HostOnlyInstallation(no_sr.working_directory),"Game-context creation without DLSS wrote a fake DLL");
    const auto seeded=Create(root,"Seeded",game);
    require(dependencies::RuntimeLibrary(seeded.working_directory/dependencies::library_name)&&HostOnlyInstallation(seeded.working_directory),"Game-context creation did not seed a real dependency");
    const auto duplicate=Duplicate(root,seeded.id,"Seeded copy",no_library);
    require(read(duplicate.working_directory/dependencies::library_name)==saved&&fs::equivalent(fs::path(Wide(ReadFields(root,duplicate.id).at("dlssSource"))),nested_library),"Duplicate did not preserve its real library/provenance when the current game has none");
    Erase(root,duplicate.id);
    const auto invalid_library=game_root/L"broken/nvngx_dlss.dll";write(invalid_library,"MZbroken");
    bool invalid_propagated=false;
    try{PrepareDependencies(root,no_sr.id,dependencies::Game{game_exe,invalid_library});}
    catch(const std::runtime_error& error){invalid_propagated=std::string(error.what())=="PE file range exceeds the actual file";}
    require(invalid_propagated&&!fs::exists(no_sr.working_directory/dependencies::library_name),"Malformed real DLL was hidden as missing or replaced with a placeholder");
    write(no_sr.working_directory/dependencies::library_name,std::string(1024,'x'));
    require(PrepareDependencies(root,no_sr.id,game).action==dependencies::Action::unchanged&&read(no_sr.working_directory/dependencies::library_name)==std::string(1024,'x'),"Preparation overwrote an unrecognized user file");
    Erase(root,no_sr.id);Erase(root,seeded.id);
    // Restore the original host-only fixture used by the remaining catalog tests.
    fs::remove(a.working_directory/dependencies::library_name);
    auto clean_fields=ReadFields(root,a.id);clean_fields.erase("dlssSource");clean_fields.erase("dlssVersion");clean_fields.erase("dlssPreparedUtc");Write(Record(root,a.id),clean_fields);
    const auto created_fields=ReadFields(root,a.id);
    const auto partial_path=root/L"partial-session.ini";
    const auto missing_description=root/L"environments/missing/environment.ini";
    const std::string partial_bytes="[Session]\nformat=1\nworkspace="+input_probe::Utf8(root.native())+
        "\nlaneA="+a.id+"\nlaneB=missing\nngxReplayA=never\nngxReplayB=always\nsynchronousStartup=1\n";
    write(partial_path,partial_bytes);
    Session partial;unsigned reported=0;bool precise_missing=false;
    ReadSession(partial_path,partial,[&](const LaneConfigurationError& error) {
        reported|=1u<<error.slot;
        if(error.slot==1) {
            require(error.id=="missing"&&error.path==missing_description,"Missing lane lost its selected identity or description path");
            try{std::rethrow_if_nested(error);}
            catch(const std::system_error& cause){precise_missing=cause.code()==std::errc::no_such_file_or_directory;}
        }
    });
    require(partial.workspace==root&&partial.Id(0)==a.id&&partial.Id(1)=="missing","A failed lane discarded readable choices or workspace");
    require(partial.replay[0]==ngx_replay::Policy::never&&partial.synchronous_startup,"A failed lane discarded the healthy environment's replay or startup settings");
    require((reported&2)&&precise_missing&&partial.lanes[1].entry_error.find("Lane B")!=std::string::npos,"Missing file failure lost its lane or original system error");
    require(read(partial_path)==partial_bytes&&!fs::exists(missing_description.parent_path()),"Partial loading silently repaired or rewrote the failing scene");
    bool strict_failed=false;
    try{ReadSession(partial_path);}catch(const LaneConfigurationError& error){strict_failed=error.slot==1;}
    require(strict_failed,"Inspection unexpectedly swallowed a missing selected environment");
    bool unexpected_escaped=false;
    try{ReadSession(partial_path,readable,[](const LaneConfigurationError&){throw std::logic_error("report failure");});}
    catch(const std::logic_error& error){unexpected_escaped=std::string(error.what())=="report failure";}
    require(unexpected_escaped,"An unexpected error was converted into another unavailable lane");
    for(const auto* legacy:{"plugin","fork","version","provider"})require(!created_fields.contains(legacy),"New environment emitted legacy plugin metadata");
    auto legacy_fields=created_fields;
    for(const auto* key:{"plugin","fork","version","provider"})legacy_fields[key]="obsolete metadata";
    Write(Record(root,a.id),legacy_fields);
    const auto legacy_entry=Read(root,a.id);std::ostringstream description;Print(legacy_entry,description);
    require(legacy_entry.label==a.label,"Legacy plugin metadata changed the editable environment name");
    for(const auto* key:{"plugin","fork","version","provider"})require(description.str().find(std::string("\"")+key+"\":")==std::string::npos,"Environment description exposed legacy plugin metadata");
    require(!a.UnavailableReason().empty(),"Empty installation was incorrectly reported ready");
    require(HostOnlyInstallation(a.working_directory),"New host-only folder was not recognized as uninitialized");
    Environment pending=a;pending.uninitialized=true;
    require(AvailabilityHint(pending,true).starts_with("未初始化")&&AvailabilityHint(pending,true).find("Twinmeleon.NgxHost.exe")!=std::string::npos,"Uninitialized installation has no localized installation steps");
    Environment choice=a;choice.entry_error.clear();choice.device_proxy=root/L"ngx-probe/Twinmeleon.NgxHost.exe";
    choice.uninitialized=true;require(!CanChooseEnvironment(choice),"Uninitialized folder leaked into lane choices");
    choice.uninitialized=false;require(CanChooseEnvironment(choice),"Initialized available environment vanished from lane choices");
    choice.entry_error="Invalid installation";require(!CanChooseEnvironment(choice),"Invalid installation leaked into lane choices");
    choice.needs_entry_selection=true;require(CanChooseEnvironment(choice),"Compatibility-selectable entry was rejected before its selection");
    auto entries=List(root);require(entries.size()==1&&entries[0].id==a.id,"Empty installation vanished from its catalog");
    require(Rename(root,a.id,"中文环境 = test"),"Changed environment name was ignored");
    const auto renamed_at=fs::last_write_time(Record(root,a.id));
    require(!Rename(root,a.id,"中文环境 = test")&&fs::last_write_time(Record(root,a.id))==renamed_at,"Unchanged environment name caused a write");
    require(ReadFields(root,a.id).at("displayLabel")=="中文环境 = test","Environment UTF-8 rename failed");
    const auto before=read(Record(root,a.id));
    bool rejected=false;try{Rename(root,a.id,"bad\nname");}catch(const std::runtime_error&){rejected=true;}
    require(rejected&&read(Record(root,a.id))==before,"Invalid name damaged the last complete descriptor");
    write(a.package_directory/L"model.dll","model");write(a.package_directory/L"settings.ini","strength=75\n");
    require(!HostOnlyInstallation(a.working_directory),"An installed but invalid DLL was mislabeled uninitialized");
    Environment invalid;invalid.entry_error="No supported native Windows proxy or ReShade add-on startup entry: X";
    require(AvailabilityHint(invalid,true).starts_with("未找到支持的 Windows"),"Invalid installation tooltip is not localized");
    write(a.package_directory/L"ReShade.ini","[ADDON]\nAddonPath="+input_probe::Utf8(a.package_directory.native())+"\n");
    write(a.package_directory/L"old.log","not copied");write(a.package_directory/L"Twinmeleon.InputReceiver.exe","obsolete");
    entries=List(root);require(UniqueName(entries,"中文环境 = test",true)=="中文环境 = test (2)","Copy name did not get an increment");
    const Compatibility copied_settings{ngx_replay::Policy::always,false};SaveCompatibility(Record(root,a.id),copied_settings);
    const auto b=Duplicate(root,a.id,"中文环境 = test (2)");
    require(b.compatibility==copied_settings,"Environment copy lost its compatibility settings");
    const auto duplicate_fields=ReadFields(root,b.id);
    for(const auto* legacy:{"plugin","fork","version","provider"})require(!duplicate_fields.contains(legacy),"Duplicated environment retained legacy plugin metadata");
    require(read(b.package_directory/L"model.dll")=="model"&&read(b.package_directory/L"settings.ini")=="strength=75\n","Copy omitted plugin/runtime settings");
    require(!fs::exists(b.package_directory/L"old.log")&&!fs::exists(b.package_directory/L"Twinmeleon.InputReceiver.exe"),"Copy included obsolete debug artifacts");
    write(b.package_directory/L"settings.ini","strength=50\n");
    require(read(a.package_directory/L"settings.ini")=="strength=75\n","Copy shares writable settings with its source");
    require(read(b.package_directory/L"ReShade.ini").find(input_probe::Utf8(b.package_directory.native()))!=std::string::npos,"Copy retained the old public ReShade path");
    require(UniqueName(List(root),"中文环境 = test (2)",true)=="中文环境 = test (3)","Copy-of-copy numbering was nested or reused");
    // Persistence-only fixtures: regular files satisfy Save's metadata contract;
    // no fixture EXE or DLL is executed and no runtime session is constructed.
    const auto saved_lane=[](const Environment& environment,unsigned slot) {
        SessionLane lane;static_cast<Environment&>(lane)=environment;lane.slot=slot;
        lane.entry_error.clear();lane.graphics_api="D3D12";lane.input_interface="NGX";lane.api_interface="ngx-proxy";
        lane.device_proxy=lane.helper;lane.bootstrap_entry.clear();lane.api_runtime.clear();
        return lane;
    };
    const std::array<SessionLane,2> save_lanes{saved_lane(a,0),saved_lane(b,1)};
    Session mixed;mixed.workspace=root;mixed.lanes={save_lanes[0],save_lanes[1]};mixed.lanes[1].entry_error="B configuration failed";
    const auto runnable=mixed.Runnable();Validate(runnable);
    require(runnable.lanes.size()==1&&runnable.Id(0)==a.id&&runnable.Id(1).empty()&&mixed.Id(1)==b.id,"Failed-lane isolation discarded the healthy lane or the original saved choice");
    unsigned runtime_reports=0;
    const auto runtime_report=[&](const LaneConfigurationError&){++runtime_reports;};
    ValidateRuntime(mixed,runtime_report);
    auto runtime_unloaded=mixed.Unloaded();ValidateRuntime(runtime_unloaded,runtime_report);
    auto resumed=mixed;ValidateRuntime(resumed,runtime_report);
    require(runtime_reports==0&&resumed.Id(0)==a.id&&resumed.Id(1)==b.id&&resumed.lanes[1].entry_error=="B configuration failed",
        "Master re-enable rejected an already isolated lane or erased its saved diagnostic");
    bool strict_rejected=false;
    try{Validate(mixed);}catch(const std::runtime_error&){strict_rejected=true;}
    require(strict_rejected,"Runtime isolation weakened strict environment validation");
    auto unavailable=resumed;unavailable.lanes[0].helper=root/L"missing-host.exe";
    ValidateRuntime(unavailable,runtime_report);
    require(runtime_reports==1&&unavailable.lanes[0].entry_error.find("Lane A")!=std::string::npos&&unavailable.Runnable().lanes.empty(),
        "A newly missing runtime dependency was not isolated to its lane");
    auto invalid_slot=resumed;invalid_slot.lanes[1].slot=2;
    bool assignment_rejected=false;
    try{ValidateRuntime(invalid_slot,runtime_report);}catch(const std::runtime_error&){assignment_rejected=true;}
    require(assignment_rejected,"An unavailable lane bypassed the session slot invariant");
    auto shared_directory=mixed;shared_directory.lanes[1]=save_lanes[1];
    shared_directory.lanes[1].working_directory=shared_directory.lanes[0].working_directory;
    bool conflict_rejected=false;
    try{ValidateRuntime(shared_directory,runtime_report);}catch(const SelectionConflict&){conflict_rejected=true;}
    require(conflict_rejected,"Runtime isolation allowed healthy lanes to share writable state");
    auto unexpected=resumed;unexpected.lanes[0].helper=root/L"missing-host.exe";
    bool reporter_escaped=false;
    try{ValidateRuntime(unexpected,[](const LaneConfigurationError&){throw std::logic_error("runtime reporter failure");});}
    catch(const std::logic_error& error){reporter_escaped=std::string(error.what())=="runtime reporter failure";}
    require(reporter_escaped,"Runtime preparation hid an unexpected reporting error");
    const auto disabled_path=root/L"disabled-session.ini";
    unsigned disabled_rows=0;
    std::optional<Session> remembered;
    for(unsigned old_sync=0;old_sync<2;++old_sync)for(unsigned new_sync=0;new_sync<2;++new_sync)
    for(unsigned old_mask=0;old_mask<4;++old_mask)for(unsigned new_mask=0;new_mask<4;++new_mask) {
        Session prior_disabled,desired;prior_disabled.workspace=desired.workspace=root;
        prior_disabled.synchronous_startup=old_sync!=0;desired.synchronous_startup=new_sync!=0;
        desired.replay={ngx_replay::Policy::never,ngx_replay::Policy::always};
        for(unsigned slot=0;slot<2;++slot) {
            if(old_mask&(1u<<slot))prior_disabled.lanes.push_back(save_lanes[slot]);
            if(new_mask&(1u<<slot))desired.lanes.push_back(save_lanes[slot]);
        }
        const auto runtime=prior_disabled.Unloaded();remembered=prior_disabled;
        SaveSelection(disabled_path,desired,remembered);
        const auto persisted=Fields(disabled_path,"Session");
        require(remembered->SameConfiguration(desired),"Disabled Apply did not publish the latest next-load selection");
        require(persisted.at("laneA")==desired.Id(0)&&persisted.at("laneB")==desired.Id(1),"Disabled Apply saved the empty runtime instead of the desired lanes");
        require(persisted.at("synchronousStartup")==std::to_string(new_sync)&&!persisted.contains("ngxReplayA")&&!persisted.contains("ngxReplayB"),"Disabled Apply lost startup settings or reintroduced session replay overrides");
        require(Compatibility::Parse(ReadFields(root,a.id))==copied_settings,"Saving an old session snapshot overwrote environment compatibility settings");
        require(runtime.lanes.empty()&&runtime.synchronous_startup==prior_disabled.synchronous_startup,"Saving disabled settings changed the inactive runtime");
        require(runtime.Changes(*remembered)==new_mask,"Next enable did not restore the latest saved lane selection");
        ++disabled_rows;
    }
    require(disabled_rows==64,"Disabled persistence matrix is incomplete");
    const auto previous=*remembered;
    bool save_failed=false;
    const auto missing_path=root/L"missing-session-parent"/L"Twinmeleon.ini";
    try{SaveSelection(missing_path,previous,remembered);}
    catch(const std::runtime_error& error){save_failed=std::string(error.what())=="Cannot save Twinmeleon settings: "+input_probe::Utf8(missing_path.native());}
    require(save_failed&&remembered->SameConfiguration(previous),"A failed save changed next-load settings or hid its original diagnostic");
    write(root/L"environments/broken/environment.ini","not an INI");
    entries=List(root);require(entries.size()==3,"One invalid descriptor hid other environments");
    const auto broken=std::find_if(entries.begin(),entries.end(),[](const auto& e){return e.id=="broken";});
    require(broken!=entries.end()&&!broken->UnavailableReason().empty(),"Broken descriptor lost its exact failure");
    Erase(root,"broken");require(!fs::exists(root/L"environments/broken"),"Invalid registration could not be deleted");
    const auto shared=root/L"lanes/shared";write(shared/L"keep.dll","shared");
    auto af=ReadFields(root,a.id),bf=ReadFields(root,b.id);af["packageDirectory"]=bf["packageDirectory"]="lanes/shared";
    Write(Record(root,a.id),af);Write(Record(root,b.id),bf);
    Erase(root,a.id);require(fs::is_regular_file(shared/L"keep.dll")&&fs::exists(Record(root,b.id)),"Deleting an environment damaged its peer/shared package");
    bf["packageDirectory"]=input_probe::Utf8(root.native());Write(Record(root,b.id),bf);
    Erase(root,b.id);require(fs::is_regular_file(root/L"ngx-probe/Twinmeleon.NgxHost.exe")&&fs::is_regular_file(shared/L"keep.dll"),"Deletion accepted the workspace root");
    require(twinmeleon::ui::workspace_files::within(parent,root)&&root!=parent,"Environment fixture cleanup escaped its root");
    fs::remove_all(root);
}
