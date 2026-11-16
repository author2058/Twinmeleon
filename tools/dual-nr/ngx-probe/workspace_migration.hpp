#pragma once
#include "environment.hpp"
#include "../../../src/ui/async_folder_picker.hpp"
#include "../../../src/ui/workspace_runtime_files.hpp"
#include "../../../src/installation/shared_preferences.hpp"
#include <future>

namespace ngx_workspace {
struct Outcome {
    ngx_environment::Session active,saved;
    twinmeleon::ui::workspace_files::result files;
};
struct Change {
    twinmeleon::ui::async_folder_picker picker;
    std::future<Outcome> work;
    ngx_environment::Session previous,saved;
    std::filesystem::path target;
    std::string status,status_zh;
    bool retiring=false,status_warning=false;
    bool Busy()const{return retiring||work.valid();}
    bool Active()const{return picker.active()||Busy();}
};
inline Change change;
inline Outcome Transfer(const ngx_environment::Session& previous,const ngx_environment::Session& saved,const std::filesystem::path& target) {
    std::vector<std::filesystem::path> roots;
    for(const auto& entry:ngx_environment::List(previous.workspace)) {
        roots.push_back(entry.package_directory);roots.push_back(entry.working_directory);
    }
    const auto plan=twinmeleon::ui::workspace_files::make_plan(previous.workspace,target,roots);
    Outcome result;
    result.files=twinmeleon::ui::workspace_files::transfer(plan,[&]{
        result.active=ngx_environment::Select(plan.target,previous.Id(0),previous.Id(1),previous.startup_entry,previous.synchronous_startup);
        result.saved=ngx_environment::Select(plan.target,saved.Id(0),saved.Id(1),saved.startup_entry,saved.synchronous_startup);
        twinmeleon::installation::preferences preferences;
        preferences.workspace(result.saved.workspace);preferences.save();
    });
    return result;
}
}
