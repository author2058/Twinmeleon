#pragma once
#include "command.hpp"
#include "../ui/layout_preferences.hpp"

namespace twinmeleon::control {
inline constexpr std::string_view layout_names[]{"wipe","full_b","full_a","side_by_side","crop_side_by_side","top_bottom","crop_top_bottom","follow","crop_top_bottom_fill"};
inline ui::layout layout_value(std::string_view name,bool player) {
    for(unsigned i=0;i<std::size(layout_names);++i)if(name==layout_names[i]) {
        if(player && name=="follow")throw command_error("Player layout cannot follow itself");
        return static_cast<ui::layout>(i);
    }
    throw command_error("Unknown layout value");
}
inline std::string_view layout_name(ui::layout value){return layout_names[static_cast<unsigned>(value)];}
struct layout_patch {
    std::optional<ui::layout> player,audience;
    std::optional<unsigned> pair,divider;
    std::optional<float> wipe;
    std::optional<bool> labels,output_labels;
    explicit layout_patch(const command& request) {
        request.only({"player","audience","pair","wipe","divider","labels","output_labels"});
        if(request.arguments.empty())throw command_error("Specify at least one layout option");
        if(request.contains("player"))player=layout_value(request.require("player"),true);
        if(request.contains("audience"))audience=layout_value(request.require("audience"),false);
        if(request.contains("pair")) {
            const auto& value=request.require("pair");
            if(value=="a_b")pair=0;else if(value=="a_native")pair=1;else if(value=="native_b")pair=2;
            else throw command_error("Pair must be a_b, a_native or native_b");
        }
        if(request.contains("wipe"))wipe=number(request.require("wipe"),0,1);
        if(request.contains("divider")) {
            const auto value=number(request.require("divider"),0,5);
            if(value!=std::floor(value))throw command_error("Divider width must be a whole number");
            divider=static_cast<unsigned>(value);
        }
        if(request.contains("labels"))labels=boolean(request.require("labels"));
        if(request.contains("output_labels"))output_labels=boolean(request.require("output_labels"));
    }
};
}
