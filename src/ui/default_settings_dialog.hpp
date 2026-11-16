#pragma once
#include "confirmation_dialog.hpp"

namespace twinmeleon::ui {
struct default_settings_dialog {
    confirmation_dialog confirmation;
    installation::preference_defaults pending=installation::preference_defaults::none;
    void draw(panel_state& state,panel_widgets& ui) {
        using group=installation::preference_defaults;
        if(state.defaults_request!=group::none) {
            pending=state.defaults_request;state.defaults_request=group::none;
            const bool all=pending==group::settings;
            confirmation.open(state.chinese?"保存为默认值":"Save as default",
                state.chinese?(all?"将当前设置保存为默认值？":"将当前布局快捷键保存为默认值？"):
                    (all?"Save the current settings as defaults?":"Save the current layout shortcuts as defaults?"),
                state.chinese?"保存":"Save",state.chinese?"取消":"Cancel",
                state.chinese?"其他游戏中已单独修改的设置不会被覆盖。是否继续？":
                    "Settings customized in other games will not be overwritten. Continue?");
        }
        const auto answer=confirmation.draw(ui);
        if(answer==confirmation_dialog::result::accepted)state.config(true,pending);
        if(answer!=confirmation_dialog::result::none)pending=group::none;
    }
};
}
