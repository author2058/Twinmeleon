#pragma once
#include <string_view>
#include <initializer_list>

namespace twinmeleon::installation {
enum class preference_scope { unknown,global,settings,compare_shortcuts,output_shortcuts,local };
inline bool numbered_field(std::string_view name,std::string_view prefix,unsigned count) {
    return name.size()==prefix.size()+1 && name.starts_with(prefix) && name.back()>='0' && static_cast<unsigned>(name.back()-'0')<count;
}
inline preference_scope scope_of(std::string_view section,std::string_view name) {
    using enum preference_scope;
    if(section=="TwinmeleonUI") {
        if(name=="Chinese")return global;
        for(const auto key:{"Hotkeys","PanelKey","PanelModifiers","PassthroughKey","PassthroughModifiers",
            "ReShadePanelKey","ReShadePanelModifiers","WipeLeftKey","WipeLeftModifiers","WipeRightKey","WipeRightModifiers",
            "CropLeftKey","CropLeftModifiers","CropRightKey","CropRightModifiers","LabelKey","LabelModifiers",
            "OutputLabelKey","OutputLabelModifiers","ScreenshotKey","ScreenshotModifiers","OutputScreenshotKey","OutputScreenshotModifiers",
            "Acceleration","Speed","LayoutAnimationSeconds","DividerWidth","BadgeOpacity"})
            if(name==key)return settings;
        if(numbered_field(name,"DividerColor",3)||numbered_field(name,"BadgeA",3)||numbered_field(name,"BadgeB",3))return settings;
        if(name=="CropPosition"||name=="SelectedPage"||name=="Passthrough")return local;
        for(const auto prefix:{std::string_view("Compare"),std::string_view("Output")})if(name.starts_with(prefix)) {
            const auto suffix=name.substr(prefix.size());
            if(suffix=="CycleKey"||suffix=="CycleModifiers"||numbered_field(suffix,"Key",9)||numbered_field(suffix,"Modifiers",9))
                return prefix=="Compare"?compare_shortcuts:output_shortcuts;
            if(suffix=="OrderCount"||numbered_field(suffix,"Order",9)||numbered_field(suffix,"Cycle",9))return local;
        }
    }
    if(section=="TwinmeleonLabels") {
        if(name=="Source"||name=="Display"||name=="Audience"||numbered_field(name,"Caption",2)||numbered_field(name,"Identity",2))return local;
        for(const auto key:{"SeparateMargins","FontHeight","Padding","VerticalMargin","HorizontalMargin","FontFamily","FontBold","FontItalic","BackgroundOpacity"})
            if(name==key)return settings;
        if(numbered_field(name,"Horizontal",5)||numbered_field(name,"Vertical",5))return settings;
        for(const auto prefix:{std::string_view("Text"),std::string_view("Background")})
            if(name.size()==prefix.size()+2 && name.starts_with(prefix) && name[prefix.size()]>='0' && name[prefix.size()]<='1' &&
                name.back()>='0' && name.back()<(prefix=="Text"?'4':'3'))return settings;
    }
    return unknown;
}
inline bool shared_preference(std::string_view section,std::string_view name) {
    const auto scope=scope_of(section,name);
    return scope!=preference_scope::unknown && scope!=preference_scope::local;
}
}
