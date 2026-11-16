#include "../src/installation/shared_preferences.hpp"
#include "../src/installation/preference_session.hpp"
#include "../tools/dual-nr/ngx-probe/environment_files.hpp"
#include <stdexcept>
#include <future>
#include "installation_fixture.hpp"

void run_product_installation_tests() {
    using namespace twinmeleon::installation;
    const auto require=[](bool value,const char* detail){if(!value)throw std::runtime_error(detail);};
    const auto root=fs::current_path()/L"Temp/product/build/installation-tests"/std::to_wstring(GetCurrentProcessId());
    require(!fs::exists(root),"Installation fixture already exists");fs::create_directories(root);
    const auto write=[](const fs::path& file,const std::string& text){fs::create_directories(file.parent_path());std::ofstream output(file,std::ios::binary);output<<text;output.close();if(!output)throw std::runtime_error("Installation fixture write failed");};
    const auto game=root/L"game",other=root/L"other-game",runtime=root/L"Runtime/current",workspace=root/L"工作空间";
    fs::create_directories(game);fs::create_directories(other);
    twinmeleon::test::installation_fixture context(root,workspace);
    source_directory=game;
    const auto installation_a=std::string("[Installation]\nformat=1\n");
    write(game/L"Twinmeleon.ini",installation_a);
    require(session_path(game)==game/L"Twinmeleon.ini","Game session does not have a unique owner");
    write(other/L"Twinmeleon.ini",installation_a);
    write(root/L"Settings.ini","[General]\nformat=1\nworkspace="+utf8(workspace.native())+"\n[UI]\nChinese=1\nPanelKey=119\n[Labels]\nFontFamily=system-default\nFontHeight=0.05\n");
    auto installed=installed_product::read(game);
    require(installed.runtime==runtime&&installed.workspace==workspace&&installed.managed,"Default current and shared workspace were not resolved");
    bool missing=false;try{installed.check();}catch(const std::runtime_error& error){missing=std::string(error.what()).find("addons")!=std::string::npos&&std::string(error.what()).find("Setup.bat")!=std::string::npos;}
    require(missing,"Missing runtime file did not identify its path and repair action");
    for(const auto* file:{L"addons/Twinmeleon.addon64",L"ngx-probe/Twinmeleon.NgxHost.exe",L"ngx-probe/TwinmeleonResources.addonfx",L"runtimes/reshade-6.8.0/Twinmeleon.ReShade.dll",L"compatibility/driver-info.bin"})write(runtime/file,"fixture");
    installed.check();fs::create_directories(workspace);
    require(runtime_root()==runtime,"Runtime was selected from workspace contents");
    write(workspace/L"Twinmeleon.Runtime.ini","[Runtime]\nformat=1\nroot=wrong\n");
    require(runtime_root()==runtime,"A stale workspace marker overrode current");
    auto environment=ngx_environment::files::Create(workspace,"新环境");
    require(environment.helper==runtime/L"ngx-probe/Twinmeleon.NgxHost.exe"&&fs::is_regular_file(environment.working_directory/L"Twinmeleon.NgxHost.exe"),"New environment did not use the selected runtime");
    const auto runtime_other=root/L"独立开发构建";
    const auto installation_b="[Installation]\nformat=1\nruntimeOverride="+utf8(runtime_other.native())+"\n";
    const auto session="[Session]\nformat=1\nworkspace=ignored\nlaneA="+environment.id+"\nlaneB=\ncustom=keep\n";
    write(game/L"Twinmeleon.ini",installation_a+session+"[Custom]\nkeep=value\n");write(other/L"Twinmeleon.ini",installation_b+session);
    require(ngx_environment::ReadSession(game/L"Twinmeleon.ini").lanes[0].helper==runtime/L"ngx-probe/Twinmeleon.NgxHost.exe","Default game did not use current");
    require(ngx_environment::ReadSession(other/L"Twinmeleon.ini").lanes[0].helper==runtime_other/L"ngx-probe/Twinmeleon.NgxHost.exe","Explicit development override was ignored");
    auto selection=ngx_environment::ReadSession(game/L"Twinmeleon.ini").Unloaded();selection.synchronous_startup=true;
    ngx_environment::Save(game/L"Twinmeleon.ini",selection);
    const auto combined=ini::read(game/L"Twinmeleon.ini");
    require(combined.get("Installation","format")=="1"&&combined.get("Custom","keep")=="value","Saving session choices erased installation or unrelated fields");
    require(combined.get("Session","custom")=="keep"&&combined.get("Session","workspace").empty(),"Saving session retained a redundant workspace or erased unknown data");
    require(ngx_environment::ReadSession(game/L"Twinmeleon.ini").synchronous_startup,"Combined session did not reload saved choices");
    require(!fs::exists(game/L"Twinmeleon.Installation.ini"),"An extra installation INI was created");
    const auto relocated=root/L"新工作空间";fs::create_directories(relocated);
    preferences workspace_change(root/L"Settings.ini");workspace_change.workspace(relocated);workspace_change.save();
    require(ngx_environment::ReadSession(game/L"Twinmeleon.ini").workspace==relocated,"A game did not follow the changed global workspace");
    require(ini::read(game/L"Twinmeleon.ini").sections==combined.sections,"Reading a changed global workspace rewrote the game configuration");
    workspace_change.workspace(workspace);workspace_change.save();
    preferences settings(root/L"Settings.ini");bool chinese=false;unsigned key=0;float height=0;std::string font;
    settings.field(false,"TwinmeleonUI","Chinese",chinese);settings.field(false,"TwinmeleonUI","PanelKey",key);
    settings.field(false,"TwinmeleonLabels","FontHeight",height);settings.field(false,"TwinmeleonLabels","FontFamily",font);
    require(chinese&&key==119&&height==0.05F&&font=="system-default","Shared UI preferences did not load");
    require(!shared_preference("TwinmeleonUI","Passthrough")&&!shared_preference("TwinmeleonLabels","Caption0")&&!shared_preference("TwinmeleonLabels","Source")&&!shared_preference("TwinmeleonLabels","Display"),"Per-game state leaked into common preferences");
    key=120;height=0.075F;font="测试字体";std::string caption="private game caption";
    settings.field(true,"TwinmeleonUI","PanelKey",key);settings.field(true,"TwinmeleonLabels","FontHeight",height);settings.field(true,"TwinmeleonLabels","FontFamily",font);settings.field(true,"TwinmeleonLabels","Caption0",caption);settings.save();
    const auto stored=ini::read(root/L"Settings.ini");
    require(stored.get("UI","PanelKey")=="120"&&stored.get("Labels","FontFamily")==font&&stored.get("Labels","Caption0").empty(),"Preference save dropped common settings or persisted a private caption");
    require(!stored.sections.contains("TwinmeleonUI")&&!stored.sections.contains("TwinmeleonLabels"),"Own settings kept a product prefix");
    require(stored.absolute("General","workspace")==workspace,"Preference save lost the workspace selection");
    const auto defaults_path=root/L"Defaults.ini";
    write(defaults_path,"[General]\nformat=1\n[UI]\nChinese=1\nPanelKey=119\nSpeed=100\n");
    preference_session profile_a,profile_b,defaults_writer;
    ini overrides_a,overrides_b;
    overrides_b.sections["TwinmeleonUIOverrides"]["PanelKey"]="121";
    unsigned local_writes=0;
    const auto field=[&](preference_session& profile,ini& local,bool save,preference_defaults group,
        const std::string& section,const std::string& name,auto& value) {
        preferences common(defaults_path);
        profile.field(save,group,section,name,value,[&](bool store){common.field(store,section,name,value);return true;},
            [&](bool store,const std::string& local_section){
                if(store){local.sections[local_section][name]=preference_text(value);++local_writes;}
                else {const auto s=local.sections.find(local_section);if(s!=local.sections.end()){const auto item=s->second.find(name);if(item!=s->second.end())read_preference_text(name,item->second,value);}}
            });
        if(save)common.save();
    };
    const auto ui_field=[&](preference_session& profile,ini& local,bool save,const std::string& name,auto& value){field(profile,local,save,preference_defaults::none,"TwinmeleonUI",name,value);};
    unsigned a_key=118,b_key=118;float a_speed=100,b_speed=100;bool a_language=false,b_language=false;
    ui_field(profile_a,overrides_a,false,"PanelKey",a_key);ui_field(profile_a,overrides_a,false,"Speed",a_speed);ui_field(profile_a,overrides_a,false,"Chinese",a_language);
    ui_field(profile_b,overrides_b,false,"PanelKey",b_key);ui_field(profile_b,overrides_b,false,"Speed",b_speed);ui_field(profile_b,overrides_b,false,"Chinese",b_language);
    require(a_key==119&&b_key==121&&a_language&&b_language,"Defaults and per-game overrides did not load in priority order");
    a_speed=175;
    ui_field(profile_a,overrides_a,true,"PanelKey",a_key);ui_field(profile_a,overrides_a,true,"Speed",a_speed);ui_field(profile_a,overrides_a,true,"Chinese",a_language);
    require(local_writes==1&&overrides_a.get("TwinmeleonUIOverrides","Speed")=="175"&&overrides_a.get("TwinmeleonUIOverrides","PanelKey").empty(),"Saving one edit pinned unchanged settings in the current game");
    require(ini::read(defaults_path).get("UI","Speed")=="100","A normal edit overwrote a global default");
    std::string font_a="builtin",font_b="builtin";
    field(profile_a,overrides_a,false,preference_defaults::none,"TwinmeleonLabels","FontFamily",font_a);
    field(profile_b,overrides_b,false,preference_defaults::none,"TwinmeleonLabels","FontFamily",font_b);
    font_a="game A font";field(profile_a,overrides_a,true,preference_defaults::none,"TwinmeleonLabels","FontFamily",font_a);
    unsigned page_state=1;ui_field(profile_b,overrides_b,true,"SelectedPage",page_state);
    field(profile_b,overrides_b,true,preference_defaults::none,"TwinmeleonLabels","FontFamily",font_b);
    require(ini::read(defaults_path).get("Labels","FontFamily").empty()&&overrides_b.get("TwinmeleonLabelsOverrides","FontFamily").empty()&&overrides_a.get("TwinmeleonLabelsOverrides","FontFamily")==font_a,"A stale font was published or pinned merely by switching pages in another game");
    unsigned next_key=122;float next_speed=140;bool private_flag=false;std::string private_caption="keep private";
    field(defaults_writer,overrides_a,true,preference_defaults::settings,"TwinmeleonUI","PanelKey",next_key);
    field(defaults_writer,overrides_a,true,preference_defaults::settings,"TwinmeleonUI","Speed",next_speed);
    field(defaults_writer,overrides_a,true,preference_defaults::settings,"TwinmeleonUI","Chinese",private_flag);
    field(defaults_writer,overrides_a,true,preference_defaults::settings,"TwinmeleonUI","Passthrough",private_flag);
    field(defaults_writer,overrides_a,true,preference_defaults::settings,"TwinmeleonLabels","Caption0",private_caption);
    unsigned layout_key='G';
    field(defaults_writer,overrides_a,true,preference_defaults::settings,"TwinmeleonUI","CompareCycleKey",layout_key);
    auto saved_defaults=ini::read(defaults_path);
    require(saved_defaults.get("UI","Chinese")=="1"&&saved_defaults.get("UI","Passthrough").empty()&&saved_defaults.get("Labels","Caption0").empty()&&saved_defaults.get("UI","CompareCycleKey").empty(),"Save All captured language, private state, or layout-page fields");
    require(local_writes==3,"Saving defaults rewrote a game-specific override");
    // An unrelated save from an already open game must not pin its old inherited values.
    ui_field(profile_a,overrides_a,true,"PanelKey",a_key);
    ui_field(profile_a,overrides_a,false,"PanelKey",a_key);ui_field(profile_a,overrides_a,false,"Speed",a_speed);
    ui_field(profile_b,overrides_b,false,"PanelKey",b_key);ui_field(profile_b,overrides_b,false,"Speed",b_speed);
    require(a_key==122&&a_speed==175&&b_key==121&&b_speed==140,"New defaults replaced an override or failed to reach an untouched field");
    a_language=false;ui_field(profile_a,overrides_a,true,"Chinese",a_language);
    ui_field(profile_b,overrides_b,true,"Chinese",b_language);
    require(ini::read(defaults_path).get("UI","Chinese")=="0"&&overrides_a.get("TwinmeleonUIOverrides","Chinese").empty(),"Language stopped being global or an untouched stale language overwrote it");
    ui_field(profile_b,overrides_b,false,"Chinese",b_language);require(!b_language,"A second game did not load the global language");
    unsigned direct='V',modifiers=4,order=6;
    field(defaults_writer,overrides_a,true,preference_defaults::compare_shortcuts,"TwinmeleonUI","CompareCycleKey",layout_key);
    field(defaults_writer,overrides_a,true,preference_defaults::compare_shortcuts,"TwinmeleonUI","CompareKey0",direct);
    field(defaults_writer,overrides_a,true,preference_defaults::compare_shortcuts,"TwinmeleonUI","CompareModifiers0",modifiers);
    field(defaults_writer,overrides_a,true,preference_defaults::compare_shortcuts,"TwinmeleonUI","CompareCycle0",private_flag);
    field(defaults_writer,overrides_a,true,preference_defaults::compare_shortcuts,"TwinmeleonUI","CompareOrder0",order);
    field(defaults_writer,overrides_a,true,preference_defaults::compare_shortcuts,"TwinmeleonUI","OutputCycleKey",direct);
    saved_defaults=ini::read(defaults_path);
    require(saved_defaults.get("UI","CompareCycleKey")==std::to_string(layout_key)&&saved_defaults.get("UI","CompareKey0")==std::to_string(direct)&&saved_defaults.get("UI","CompareModifiers0")=="4","Compare shortcut defaults omitted a cycle or direct binding");
    require(saved_defaults.get("UI","CompareCycle0").empty()&&saved_defaults.get("UI","CompareOrder0").empty()&&saved_defaults.get("UI","OutputCycleKey").empty(),"Compare shortcut save captured list choices or output shortcuts");
    field(defaults_writer,overrides_a,true,preference_defaults::output_shortcuts,"TwinmeleonUI","OutputCycleKey",direct);
    field(defaults_writer,overrides_a,true,preference_defaults::output_shortcuts,"TwinmeleonUI","OutputKey0",layout_key);
    require(ini::read(defaults_path).get("UI","OutputCycleKey")==std::to_string(direct)&&ini::read(defaults_path).get("UI","OutputKey0")==std::to_string(layout_key),"Output shortcuts were not independently saved");
    require(saved_as_default(preference_defaults::settings,"TwinmeleonUI","ReShadePanelKey")&&saved_as_default(preference_defaults::settings,"TwinmeleonUI","OutputLabelKey")&&saved_as_default(preference_defaults::settings,"TwinmeleonUI","DividerWidth"),"Settings defaults omitted a native shortcut, label shortcut or divider");
    preference_session broken;unsigned broken_value=10,unexpected_local=0;
    const auto failed_public=[](bool){return false;};const auto unexpected_store=[&](bool,const std::string&){++unexpected_local;};
    broken.field(false,preference_defaults::none,"TwinmeleonUI","PanelKey",broken_value,failed_public,unexpected_store);
    broken_value=20;broken.field(true,preference_defaults::none,"TwinmeleonUI","PanelKey",broken_value,failed_public,unexpected_store);
    require(!unexpected_local,"A failed shared read silently established a local fallback or override");
    preference_session undefined;
    bool rejected=false;
    try{undefined.field(false,preference_defaults::none,"TwinmeleonUI","UndefinedPreference",broken_value,failed_public,unexpected_store);}
    catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"An undefined field silently acquired a local override");
    require(!shared_preference("TwinmeleonUI","CompareCycle0")&&!shared_preference("TwinmeleonUI","OutputOrder0"),"Layout list state inherited a global value");
    require(!shared_preference("TwinmeleonLabels","Background03")&&!shared_preference("TwinmeleonLabels","Background13"),"Unused per-lane background alpha remained configurable");
    preferences early_writer(defaults_path),late_writer(defaults_path);
    unsigned updated_key=123;std::string updated_font="new default font";
    early_writer.field(true,"TwinmeleonUI","PanelKey",updated_key);
    late_writer.field(true,"TwinmeleonLabels","FontFamily",updated_font);
    early_writer.save();late_writer.save();
    auto merged_defaults=ini::read(defaults_path);
    require(merged_defaults.get("UI","PanelKey")=="123"&&merged_defaults.get("Labels","FontFamily")==updated_font,"A later stale snapshot erased another writer's changed field");
    preferences parallel_a(defaults_path),parallel_b(defaults_path),workspace_writer(defaults_path);
    float updated_opacity=0.4F,updated_height=0.08F;
    parallel_a.field(true,"TwinmeleonUI","BadgeOpacity",updated_opacity);
    parallel_b.field(true,"TwinmeleonLabels","FontHeight",updated_height);
    auto save_a=std::async(std::launch::async,[&]{parallel_a.save();});
    auto save_b=std::async(std::launch::async,[&]{parallel_b.save();});
    save_a.get();save_b.get();
    workspace_writer.workspace(workspace);workspace_writer.save();
    merged_defaults=ini::read(defaults_path);
    require(merged_defaults.get("UI","BadgeOpacity")==preference_text(updated_opacity)&&merged_defaults.get("Labels","FontHeight")==preference_text(updated_height)&&merged_defaults.get("UI","PanelKey")=="123"&&merged_defaults.absolute("General","workspace")==workspace,"Concurrent saves or a stale workspace writer dropped an unrelated public edit");
    bool bom=false;try{ini::parse("\xef\xbb\xbf[General]\nformat=1\n");}catch(const std::runtime_error&){bom=true;}
    require(bom,"Installation encoding contract accepted a BOM");
    bool duplicate=false;try{ini::parse("[General]\nformat=1\nformat=2\n");}catch(const std::runtime_error&){duplicate=true;}
    require(duplicate,"Installation parser ignored duplicate fields");
    write(root/L"bad.ini","[UI]\nChinese=maybe\n");preferences invalid(root/L"bad.ini");
    bool malformed=false;try{invalid.field(false,"TwinmeleonUI","Chinese",chinese);}catch(const std::runtime_error& error){malformed=std::string(error.what())=="Invalid shared boolean: Chinese";}
    require(malformed,"Unexpected shared configuration errors were hidden");
    fs::remove_all(root);
}
