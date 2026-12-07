#pragma once
#include "environment_files.hpp"
#include "environment_panel.hpp"
#include "environment_diagnostics.hpp"
#include "environment_settings_dialog.hpp"
#include "../../../src/ui/confirmation_dialog.hpp"
#include <future>
#include <cstring>
#include <shellapi.h>

namespace ngx_environment {
struct CatalogPanel {
    enum class Operation { scan,create,copy,rename,erase,settings };
    struct Outcome {std::vector<Environment> entries;std::string selected;Operation operation;std::optional<Compatibility> saved;};
    std::future<Outcome> worker;
    std::filesystem::path workspace;
    std::string editing,draft,copied,delete_confirmation,delete_pending;
    bool begin_edit=false,expanded=false,needs_scan=false,delete_retiring=false;
    unsigned delete_mask=0;
    double copied_until=0;
    float scroll_request=-1;
    files::FocusScan focus_scan;
    twinmeleon::ui::confirmation_dialog confirmation;
    SettingsDialog settings;
    bool Busy()const{return worker.valid()||!delete_pending.empty();}
    template<class Work> void Start(Operation operation,Work work,std::optional<Compatibility> saved={}) {
        if(worker.valid())throw std::logic_error("Environment worker already running");
        worker=std::async(std::launch::async,[root=workspace,operation,work=std::move(work),saved]() mutable {
            auto id=work();
            return Outcome{saved?std::vector<Environment>{}:List(root),std::move(id),operation,saved};
        });
    }
    void Scan(){needs_scan=false;Start(Operation::scan,[]{return std::string{};});}
    void Bind(const Session& session,Panel& panel) {
        if(workspace==session.workspace)return;
        if(Busy())throw std::logic_error("Workspace changed during an environment operation");
        workspace=session.workspace;editing.clear();focus_scan={};
        panel.a=session.Id(0);panel.b=session.Id(1);panel.startup_entry=session.startup_entry;panel.synchronous_startup=session.synchronous_startup;panel.initialized=true;
        Scan();
    }
    void BeginEdit(const Environment& entry){editing=entry.id;draft=entry.label;begin_edit=true;expanded=true;}
    bool Poll(Panel& panel,bool foreground) {
        if(focus_scan.Update(foreground))needs_scan=true;
        bool refreshed=false;
        if(worker.valid() && worker.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
            auto result=worker.get();panel.status.clear();
            if(result.saved) {
                const auto found=std::find_if(panel.entries.begin(),panel.entries.end(),[&](const auto& entry){return entry.id==result.selected;});
                if(found!=panel.entries.end())found->compatibility=*result.saved;
            } else {panel.entries=std::move(result.entries);refreshed=true;}
            if(result.operation==Operation::create || result.operation==Operation::copy) {
                const auto found=std::find_if(panel.entries.begin(),panel.entries.end(),[&](const auto& entry){return entry.id==result.selected;});
                if(found!=panel.entries.end())BeginEdit(*found);
            }
        }
        if(needs_scan&&!Busy())Scan();return refreshed;
    }
    void Create(bool chinese) {
        const std::string base=chinese?"新插件环境":"New plugin environment";
        focus_scan.Arm();expanded=true;
        Start(Operation::create,[root=workspace,base]{return files::Create(root,files::UniqueName(List(root),base,false),dependencies::CurrentGame()).id;});
    }
    void Copy(const Environment& entry,const std::vector<Environment>& entries) {
        const auto id=entry.id,name=files::UniqueName(entries,entry.label,true);expanded=true;
        Start(Operation::copy,[root=workspace,id,name]{return files::Duplicate(root,id,name,dependencies::CurrentGame()).id;});
    }
    void Erase(){const auto id=delete_pending;delete_pending.clear();delete_retiring=false;Start(Operation::erase,[root=workspace,id]{files::Erase(root,id);return std::string{};});}
    static void CopyPath(HWND window,const std::filesystem::path& path) {
        const auto text=path.native();const auto bytes=(text.size()+1)*sizeof(wchar_t);
        const auto memory=GlobalAlloc(GMEM_MOVEABLE,bytes);if(!memory)throw std::runtime_error("Clipboard allocation failed");
        const auto data=GlobalLock(memory);if(!data){GlobalFree(memory);throw std::runtime_error("Clipboard memory lock failed");}
        std::memcpy(data,text.c_str(),bytes);GlobalUnlock(memory);
        if(!OpenClipboard(window)){const auto code=GetLastError();GlobalFree(memory);throw std::runtime_error("Open clipboard win32="+std::to_string(code));}
        if(!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT,memory)){const auto code=GetLastError();CloseClipboard();GlobalFree(memory);throw std::runtime_error("Copy environment path win32="+std::to_string(code));}
        CloseClipboard(); // Windows owns memory after SetClipboardData succeeds.
    }
    void Draw(Panel& panel,twinmeleon::ui::panel_widgets& ui,bool chinese,HWND window,const std::optional<Compatibility>& running) {
        using Widgets=twinmeleon::ui::panel_widgets;using Dialog=twinmeleon::ui::confirmation_dialog;
        std::function<void()> action;
        if(ui.button("new-plugin-environment",chinese?"新建插件环境":"New plugin environment", ui.tr(twinmeleon::ui::tips::newEnvironment)))action=[this,chinese]{Create(chinese);};
    ui.foldout("plugin-environments",chinese?"插件环境列表":"Plugin environments",ui.tr(twinmeleon::ui::tips::environmentList), expanded,[&]{
            if(panel.entries.empty())ui.help(chinese?"暂无插件环境。新建后将插件安装到其文件夹。":"No plugin environments. Create one and install the plugin in its folder.");
            const float row_gap=2*ImGui::GetStyle().CellPadding.y,row_pitch=Widgets::control_height+row_gap;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(ImGui::GetStyle().ItemSpacing.x,row_gap));
            ui.scrollable("environment-rows",10*row_pitch-ImGui::GetStyle().ItemSpacing.y,ui.tr(twinmeleon::ui::tips::scroll), scroll_request,[&]{
                for(const auto& entry:panel.entries) {
                    ImGui::PushID(entry.id.c_str());const auto row=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
                    if(editing==entry.id) {
                        const bool first=begin_edit;
                        const bool enter=ui.input_field("name",draft,ui.tr(twinmeleon::ui::tips::environmentName), width,ImGuiInputTextFlags_AutoSelectAll|ImGuiInputTextFlags_EnterReturnsTrue,first);
                        const bool escape=ImGui::IsKeyPressed(ImGuiKey_Escape),done=enter||(!first&&ImGui::IsItemDeactivated());
                        if(first){ImGui::SetScrollHereY();begin_edit=!ImGui::IsItemActive();}
                        if(escape)editing.clear();
                        else if(done&&!Busy()&&!action){const auto id=entry.id,name=std::string(draft.c_str());editing.clear();if(name!=entry.label)action=[this,id,name]{Start(Operation::rename,[root=workspace,id,name]{files::Rename(root,id,name);return id;});};}
                        ImGui::SetCursorScreenPos(row);ImGui::Dummy(ImVec2(width,Widgets::control_height));ImGui::SetCursorScreenPos(ImVec2(row.x,row.y+row_pitch));ImGui::PopID();continue;
                    }
                    const auto reason=entry.UnavailableReason();const float warning=reason.empty()?0:Widgets::control_height;
                    const float gap=4,actions=5*Widgets::control_height+4*gap;
                    const bool hovered=ImGui::IsMouseHoveringRect(row,ImVec2(row.x+width,row.y+Widgets::control_height));
                    ui.highlight_row(row,width,hovered);
                    if(!reason.empty()){ui.warning_icon("invalid",AvailabilityHint(entry,chinese),entry.uninitialized);ImGui::SetCursorScreenPos(ImVec2(row.x+warning,row.y));}
                    const bool hit=ui.list_row("row",entry.label,ui.tr(twinmeleon::ui::tips::renameEnvironment), std::max(16.0F,width-warning-actions-gap));
                    if(hit||(ImGui::IsItemFocused()&&ImGui::IsKeyPressed(ImGuiKey_Enter)))BeginEdit(entry);
                    if(hovered) {
                        ImGui::SetCursorScreenPos(ImVec2(row.x+width-actions,row.y));
                        if(ui.icon_button("duplicate",Widgets::icon::plus,ui.tr(twinmeleon::ui::tips::duplicateEnvironment)))action=[this,entry,&panel]{Copy(entry,panel.entries);};
                        ImGui::SameLine(0,gap);
                        if(ui.icon_button("delete",Widgets::icon::minus,ui.tr(twinmeleon::ui::tips::deleteEnvironment))) {
                            delete_confirmation=entry.id;
                            confirmation.open(chinese?"删除插件环境":"Delete plugin environment",(chinese?"删除此插件环境？ ":"Delete this plugin environment? ")+entry.label,chinese?"确认":"Confirm",chinese?"取消":"Cancel",chinese?"此环境的独占文件将被删除，共享或工作空间外的包会保留。此操作不能撤销。":"Its exclusive files will be deleted. Shared or external packages are retained. This cannot be undone.");
                        }
                        ImGui::SameLine(0,gap);
                        const bool checked=copied==entry.id&&ImGui::GetTime()<copied_until;
                        if(ui.icon_button("copy-path",checked?Widgets::icon::check:Widgets::icon::copy,ui.tr(checked?twinmeleon::ui::tips::environmentPathCopied:twinmeleon::ui::tips::copyEnvironmentPath))) {
                            const auto folder=entry.working_directory.empty()?files::Record(workspace,entry.id).parent_path():entry.working_directory;
                            action=[this,window,folder,id=entry.id]{CopyPath(window,folder);copied=id;copied_until=ImGui::GetTime()+2;};
                        }
                        ImGui::SameLine(0,gap);
                        if(ui.icon_button("folder",Widgets::icon::folder,ui.tr(twinmeleon::ui::tips::openEnvironment))) {
                            const auto folder=entry.working_directory.empty()?files::Record(workspace,entry.id).parent_path():entry.working_directory;
                            action=[window,folder]{Sleep(500);const auto result=reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL));if(result<=32)throw std::runtime_error("Open environment folder win32="+std::to_string(result));};
                        }
                        ImGui::SameLine(0,gap);
                        if(ui.icon_button("settings",Widgets::icon::gear,ui.tr(twinmeleon::ui::tips::environmentSettings)))
                            action=[this,id=entry.id,label=entry.label]{settings.Open(id,label,ReadCompatibility(files::Record(workspace,id)));};
                    }
                    ImGui::SetCursorScreenPos(row);ImGui::Dummy(ImVec2(width,Widgets::control_height));ImGui::SetCursorScreenPos(ImVec2(row.x,row.y+row_pitch));ImGui::PopID();
                }
            });
            ImGui::PopStyleVar();
        });
        const auto answer=confirmation.draw(ui);
        if(answer==Dialog::result::accepted){delete_pending=std::move(delete_confirmation);delete_confirmation.clear();}
        else if(answer==Dialog::result::cancelled)delete_confirmation.clear();
        if(settings.Draw(ui,running)) {
            const auto id=settings.id;const auto value=settings.draft;
            action=[this,id,value]{Start(Operation::settings,[root=workspace,id,value]{SaveCompatibility(files::Record(root,id),value);return id;},value);};
        }
        // Execute only after closing all children/popups/ID scopes. A file or
        // clipboard error must not strand ImGui inside a half-drawn scope.
        if(action)action();
    }
};
}
