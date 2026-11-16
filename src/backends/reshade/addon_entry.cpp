#include "addon_modules.hpp"
#include "../../diagnostics/logging.hpp"
#include "../../installation/product_paths.hpp"
#include <imgui.h>
#include <reshade.hpp>
#include <mutex>

namespace {
HMODULE addon_module;
std::mutex device_lifecycle;
unsigned device_count = 0;

void init_device(reshade::api::device *)
{
    std::scoped_lock lock(device_lifecycle);
    ++device_count;
    if (!twinmeleon::logging::Configured())
        twinmeleon::logging::Configure(twinmeleon::logging::DefaultDirectory(addon_module), "game", 0,
            [](const char *message) { reshade::log::message(reshade::log::level::error, message); });
}

void destroy_device(reshade::api::device *)
{
    std::scoped_lock lock(device_lifecycle);
    // A resize destroys an effect runtime while its graphics device and source
    // hooks remain live. Drain the shared log only after the last device leaves.
    if (--device_count == 0)
        twinmeleon::logging::Shutdown();
}
}

extern "C" __declspec(dllexport) const char *NAME = "Twinmeleon";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
    "Same-frame comparison, isolated plugin hosts and audience output.";

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        if (!reshade::register_addon(module))
            return FALSE;
        {
            // ReShade's public base directory is the installation target. Do
            // not infer it from a selected launcher or the shared add-on DLL.
            size_t size=0;reshade::get_reshade_base_path(nullptr,&size);
            std::string base(size,'\0');reshade::get_reshade_base_path(base.data(),&size);
            if(!base.empty()&&base.back()=='\0')base.pop_back();
            if(base.empty()){reshade::log::message(reshade::log::level::error,"Twmn: ReShade installation base directory is unavailable.");reshade::unregister_addon(module);return FALSE;}
            twinmeleon::installation::source_directory=std::filesystem::path(twinmeleon::installation::wide(base));
        }
        addon_module = module;
        reshade::register_event<reshade::addon_event::init_device>(init_device);
        // Register source callbacks first, so completed host frames and native
        // menus are available before the core draws its panel/divider/output.
        if (!twinmeleon::reshade_addon::register_dual_nr(module))
        {
            reshade::unregister_addon(module);
            return FALSE;
        }
        twinmeleon::reshade_addon::register_core(module);
        reshade::register_event<reshade::addon_event::destroy_device>(destroy_device);
        break;
    case DLL_PROCESS_DETACH:
        twinmeleon::reshade_addon::unregister_core();
        twinmeleon::reshade_addon::unregister_dual_nr();
        reshade::unregister_event<reshade::addon_event::init_device>(init_device);
        reshade::unregister_event<reshade::addon_event::destroy_device>(destroy_device);
        reshade::unregister_addon(module);
        break;
    }
    return TRUE;
}
