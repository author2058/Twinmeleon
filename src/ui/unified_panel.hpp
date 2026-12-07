#pragma once
#include "layout_preferences.hpp"
#include "strings.hpp"
#include "control_tooltips.hpp"
#include "panel_assets.hpp"
#include "panel_ime.hpp"
#include "panel_palette.hpp"
#include "community_links.hpp"
#include "lane_indicator.hpp"
#include "control_motion.hpp"
#include "panel_input.hpp"
#include "panel_framerate.hpp"
#include "../discovery/d3d12_replay_operation_trace.hpp"
#include "../discovery/d3d12_replay_operation_names.hpp"
#include <cmath>
#include "comparison_labels.hpp"
#include "../input/wipe_motion_controller.hpp"
#include "../input/keyboard_sampling.hpp"
#include "../input/keyboard_snapshot.hpp"
#include "../input/lane_keyboard_route.hpp"
#include "../installation/preference_session.hpp"
#include "../core/build_identity.hpp"
#include <functional>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace twinmeleon::ui {
enum class page : unsigned { compare, plugins, output, settings };
struct panel_state {
    std::string product_version;
    std::string runtime_api,runtime_information;
    bool runtime_ngx=false,runtime_chinese=false;
    void set_runtime_information(std::string_view api,bool ngx) {
        if(runtime_api==api && runtime_ngx==ngx && runtime_chinese==chinese && !runtime_information.empty())return;
        runtime_api=api;runtime_ngx=ngx;runtime_chinese=chinese;runtime_information.assign(" | ");runtime_information.append(api);
        runtime_information.append(" | ");runtime_information.append(tr(ngx?text::ngxRunning:text::ngxNotDetected));
    }
    community_links community;
    bool link_hand_requested=false;
    installation::preference_session preferences;
    installation::preference_defaults defaults_request=installation::preference_defaults::none;
    bool chinese=preferred_chinese_ui(windows_ui_languages()),hotkeys=true,passthrough=false;
    page selected=page::compare;
    layout_preferences compare,output=layout_preferences::output();
    key_binding panel_key{VK_F7,0},reshade_panel_key{VK_F7,1},passthrough_key{VK_DELETE,2},wipe_left{'9',0},wipe_right{'0',0};
    void (*panel_shortcut_changed)(unsigned,unsigned)=nullptr;
    std::optional<key_binding> notified_panel_shortcut;
    key_binding label_key{},output_label_key{},screenshot_key{},output_screenshot_key{};
    key_binding crop_left{'9',2},crop_right{'0',2};
    float crop_position=0.5F;
    wipe_motion_controller crop_motion;
    bool crop_dirty=false;
    key_binding* binding=nullptr;
    bool binding_released=false;
    panel_input_lifecycle panel_input;
    panel_framerate framerate;
    std::array<float,4> scroll_request{-1,-1,-1,-1};
    bool replay_operations_expanded=false;
    float replay_operations_scroll=-1;
    float acceleration=0.35F,speed=100.0F,layout_animation_seconds=default_layout_animation_seconds;
    unsigned divider_width=1;
    float divider_color[3]={0.05F,0.8F,0.15F};
    float badge_opacity=0.3F;
    float badge_a[3]={115/255.0F,206/255.0F,239/255.0F},badge_b[3]={203/255.0F,167/255.0F,245/255.0F};
    std::string common_settings_error;
    std::string control_tooltip_text;
    comparison_labels labels;
    const char* tr(text::translated_text value) const { return chinese?value.zh:value.en; }
    keyboard_selection hotkey_selection() const {
        keyboard_selection keys;
        for(unsigned key:{0x11U,0x10U,0x12U,panel_key.key,passthrough_key.key,wipe_left.key,wipe_right.key,crop_left.key,crop_right.key,label_key.key,output_label_key.key,screenshot_key.key,output_screenshot_key.key})keys.include(key);
        for(const auto* list:{&compare,&output}) {
            keys.include(list->cycle_key.key);
            for(const auto& direct:list->direct)keys.include(direct.key);
        }
        return keys;
    }
    void notify_panel_shortcut() {
        if(panel_shortcut_changed && (!notified_panel_shortcut || notified_panel_shortcut->key!=panel_key.key || notified_panel_shortcut->modifiers!=panel_key.modifiers)) {
            panel_shortcut_changed(panel_key.key,panel_key.modifiers);
            notified_panel_shortcut=panel_key;
        }
    }
    void config(bool write,installation::preference_defaults defaults=installation::preference_defaults::none) {
        std::optional<installation::preferences> common;
        // This boundary owns only shared configuration/file errors. Keep the
        // raw diagnostic visible and allow the game-local panel to repair it;
        // never turn malformed preferences into a retry or readiness delay.
        try{common.emplace();common_settings_error.clear();}
        catch(const std::runtime_error& error){common_settings_error=error.what();}
        auto shared=[&](bool store,const std::string& section,const std::string& name,auto& value){
            if(!common)return false;
            try{common->field(store,section,name,value);return true;}
            catch(const std::runtime_error& error){common_settings_error=error.what();common.reset();return false;}
        };
        auto stored_field=[&](const std::string& section,const std::string& name,auto& value){
            try{preferences.field(write,defaults,section,name,value,[&](bool store){return shared(store,section,name,value);},[&](bool store,const std::string& local_section){
                if(store)reshade::set_config_value(nullptr,local_section.c_str(),name.c_str(),installation::preference_text(value).c_str());
                else {size_t size=0;if(reshade::get_config_value(nullptr,local_section.c_str(),name.c_str(),nullptr,&size)&&size){std::string buffer(size,'\0');if(reshade::get_config_value(nullptr,local_section.c_str(),name.c_str(),buffer.data(),&size)){buffer.resize(size?size-1:0);installation::read_preference_text(name,buffer,value);}}}
            });}catch(const std::runtime_error& error){common_settings_error=error.what();}
        };
        auto field=[&](const std::string& name,auto& value){stored_field("TwinmeleonUI",name,value);};
        field("Chinese",chinese);field("Hotkeys",hotkeys);field("Passthrough",passthrough);field("PanelKey",panel_key.key);field("PanelModifiers",panel_key.modifiers);
        field("PassthroughKey",passthrough_key.key);field("PassthroughModifiers",passthrough_key.modifiers);
        // ReShade owns the live binding. Only its default belongs in our common file.
        if(!write || defaults==installation::preference_defaults::settings) {
            shared(write,"TwinmeleonUI","ReShadePanelKey",reshade_panel_key.key);
            shared(write,"TwinmeleonUI","ReShadePanelModifiers",reshade_panel_key.modifiers);
        }
        field("WipeLeftKey",wipe_left.key);field("WipeLeftModifiers",wipe_left.modifiers);field("WipeRightKey",wipe_right.key);field("WipeRightModifiers",wipe_right.modifiers);
        field("LabelKey",label_key.key);field("LabelModifiers",label_key.modifiers);field("OutputLabelKey",output_label_key.key);field("OutputLabelModifiers",output_label_key.modifiers);
        field("ScreenshotKey",screenshot_key.key);field("ScreenshotModifiers",screenshot_key.modifiers);field("OutputScreenshotKey",output_screenshot_key.key);field("OutputScreenshotModifiers",output_screenshot_key.modifiers);
        field("LayoutAnimationSeconds",layout_animation_seconds);layout_animation_seconds=std::clamp(layout_animation_seconds,0.0F,10.0F);
        field("CropPosition",crop_position);field("CropLeftKey",crop_left.key);field("CropLeftModifiers",crop_left.modifiers);field("CropRightKey",crop_right.key);field("CropRightModifiers",crop_right.modifiers);
        crop_position=std::clamp(crop_position,0.0F,1.0F);
        field("Acceleration",acceleration);field("Speed",speed);field("DividerWidth",divider_width);divider_width=std::min(divider_width,5U);
        for(unsigned i=0;i<3;++i)field("DividerColor"+std::to_string(i),divider_color[i]);
        field("BadgeOpacity",badge_opacity);
        labels.config([&](const std::string& name,auto& value){stored_field("TwinmeleonLabels",name,value);},
            [&](const std::string& name,std::string& value){stored_field("TwinmeleonLabels",name,value);});
        for(unsigned i=0;i<3;++i){field("BadgeA"+std::to_string(i),badge_a[i]);field("BadgeB"+std::to_string(i),badge_b[i]);}
        unsigned selectedPage=static_cast<unsigned>(selected);field("SelectedPage",selectedPage);if(selectedPage<4)selected=static_cast<page>(selectedPage);
        for(auto* list:{&compare,&output}) {
            const std::string prefix=list==&compare?"Compare":"Output";
            field(prefix+"CycleKey",list->cycle_key.key);field(prefix+"CycleModifiers",list->cycle_key.modifiers);
            unsigned stored_count=write?list->count:(list==&compare?7U:8U);
            field(prefix+"OrderCount",stored_count);
            std::array<unsigned,9> values{};
            for(unsigned i=0;i<std::min(stored_count,list->count);++i) {
                values[i]=static_cast<unsigned>(list->order[i]);field(prefix+"Order"+std::to_string(i),values[i]);
            }
            if(!write && !list->restore_order(values,stored_count))
                list->order=(list==&compare?layout_preferences{}:layout_preferences::output()).order;
            for(unsigned i=0;i<list->direct.size();++i) {field(prefix+"Cycle"+std::to_string(i),list->cycle[i]);field(prefix+"Key"+std::to_string(i),list->direct[i].key);field(prefix+"Modifiers"+std::to_string(i),list->direct[i].modifiers);}
        }
        if(write && common)try{common->save();}catch(const std::runtime_error& error){common_settings_error=error.what();}
        notify_panel_shortcut();
    }
    bool update_passthrough(const keyboard_snapshot& input,bool enabled) {
        const auto mask=(passthrough_key.modifiers&1)|((passthrough_key.modifiers&2)<<1)|((passthrough_key.modifiers&4)>>1);
        if(!enabled || !passthrough_key.key || !input.pressed(passthrough_key.key,mask))return false;
        passthrough=!passthrough;return true;
    }
    template<class Input> void update_crop(const Input& input,float delta,bool enabled) {
        if(!enabled || crop_motion.position()!=crop_position)crop_motion.set_position(crop_position);
        crop_motion.set_acceleration_seconds(acceleration);
        crop_motion.set_maximum_speed_percent_per_second(speed);
        wipe_input_frame frame;
        frame.delta_seconds=delta;
        frame.left_key_down=enabled && crop_left.key && input.is_key_down(crop_left.key);
        frame.right_key_down=enabled && crop_right.key && input.is_key_down(crop_right.key);
        frame.left_down=enabled && crop_left.down(input);frame.right_down=enabled && crop_right.down(input);
        frame.left_pressed=enabled && crop_left.pressed(input);frame.right_pressed=enabled && crop_right.pressed(input);
        const auto result=crop_motion.update(frame);
        if(result.changed){crop_position=result.position;crop_dirty=true;}
        if(crop_dirty && !crop_motion.active()){config(true);crop_dirty=false;}
    }
    // Recording and execution share the unblocked snapshot, including modifiers.
    void capture_key(const keyboard_snapshot& input) {
        if(!binding) return;
        if(input.is_key_pressed(VK_ESCAPE)) {binding=nullptr;return;}
        bool down=false;for(unsigned key=8;key<256;++key)if(key!=VK_SHIFT&&key!=VK_CONTROL&&key!=VK_MENU&&key!=VK_LSHIFT&&key!=VK_RSHIFT&&key!=VK_LCONTROL&&key!=VK_RCONTROL&&key!=VK_LMENU&&key!=VK_RMENU&&key!=VK_LBUTTON&&key!=VK_RBUTTON&&key!=VK_MBUTTON&&input.is_key_down(key)) down=true;
        if(!binding_released) {binding_released=!down;return;}
        for(unsigned key=8;key<256;++key) {
            if(key==VK_SHIFT||key==VK_CONTROL||key==VK_MENU||key==VK_LSHIFT||key==VK_RSHIFT||key==VK_LCONTROL||key==VK_RCONTROL||key==VK_LMENU||key==VK_RMENU||key==VK_LBUTTON||key==VK_RBUTTON||key==VK_MBUTTON) continue;
            if(input.is_key_pressed(key)) {binding->key=key;binding->modifiers=(input.is_key_down(VK_CONTROL)?1U:0U)|(input.is_key_down(VK_MENU)?2U:0U)|(input.is_key_down(VK_SHIFT)?4U:0U);binding=nullptr;config(true);return;}
        }
    }
};
inline const char* layout_name(panel_state& state,layout value) {
    constexpr text::translated_text values[]{text::wipe,text::fullB,text::fullA,text::sbs,text::cropSbs,text::tb,text::cropTb,text::follow,text::cropTbFill};
    return state.tr(values[static_cast<unsigned>(value)]);
}
inline constexpr LONG key_name_flags(unsigned key,unsigned scan) {
    // Bindings store virtual keys, not physical key locations. Some layouts
    // omit E0 in this mapping; name navigation keys as the dedicated cluster.
    const bool extended=(scan&0xff00)!=0 || (key>=VK_PRIOR && key<=VK_DOWN) || key==VK_INSERT || key==VK_DELETE;
    return static_cast<LONG>((scan&255)<<16)|(extended?(1L<<24):0);
}
inline std::string key_name(const panel_state& state,const key_binding& value) {
    if(!value.key) return state.tr(text::unbound);
    std::string name;
    if(value.modifiers&1)name+="Ctrl+";if(value.modifiers&2)name+="Alt+";if(value.modifiers&4)name+="Shift+";
    wchar_t buffer[64]{};const auto scan=MapVirtualKeyW(value.key,MAPVK_VK_TO_VSC_EX);
    const auto flags=key_name_flags(value.key,scan);
    const auto count=GetKeyNameTextW(flags,buffer,64);
    if(count){const auto bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,buffer,count,nullptr,0,nullptr,nullptr);std::string utf8(bytes,'\0');WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,buffer,count,utf8.data(),bytes,nullptr,nullptr);name+=utf8;}else name+=std::to_string(value.key);
    return name;
}
class panel_widgets {
    panel_state& state_;panel_assets& assets_;
    HWND window_;
    float page_width_=0;
    bool popup_first_=true;
    bool wheel_consumed_=false,page_waiting_=false;
    bool tooltip_pending_=false,explicit_tooltip_=false;
    std::string_view disabled_hint_;
    static constexpr float pi=3.14159265358979323846F;
    static ImU32 tint(ImU32 color) {return ImGui::GetColorU32(ImGui::ColorConvertU32ToFloat4(color));}
    static void arrow(ImVec2 center,unsigned direction=0) {
        constexpr float half=6;
        auto* draw=ImGui::GetWindowDrawList();const auto color=tint(IM_COL32(220,228,238,255));
        if(direction==2)draw->AddTriangleFilled(ImVec2(center.x-half/2,center.y-half),ImVec2(center.x+half/2,center.y),ImVec2(center.x-half/2,center.y+half),color);
        else {const float sign=direction==1?-1.0F:1.0F;draw->AddTriangleFilled(ImVec2(center.x-half,center.y-sign*half/2),ImVec2(center.x+half,center.y-sign*half/2),ImVec2(center.x,center.y+sign*half/2),color);}
    }
    void clipped(const std::string& value,ImVec2 min,ImVec2 max,ImVec2 pos,ImU32 color=IM_COL32(242,244,248,255),unsigned size=16,bool bold=false,bool full_item=false,bool group_active=false) {
        if(max.x<=min.x || max.y<=min.y)return;
        const float overflow=assets_.measure(value,size,bold).x-(max.x-min.x);
        auto* storage=ImGui::GetStateStorage();const auto id=ImGui::GetID(value.c_str());
        const int frame=ImGui::GetFrameCount(),previous=storage->GetInt(id^0x629f17u,-2);
        const bool hovered=overflow>0 && (group_active||ImGui::IsMouseHoveringRect(min,max)||(full_item&&ImGui::IsItemHovered()));
        float start=storage->GetFloat(id,-1);
        if(!hovered)start=-1;
        else if(start<0 || (previous!=frame-1 && previous!=frame))start=static_cast<float>(ImGui::GetTime());
        storage->SetFloat(id,start);storage->SetInt(id^0x629f17u,frame);
        if(start>=0)pos.x=min.x-marquee_offset(ImGui::GetTime()-start,overflow,static_cast<float>(size));
        auto* draw=ImGui::GetWindowDrawList();draw->PushClipRect(min,max,true);assets_.draw(value,pos,tint(color),size,bold);draw->PopClipRect();
    }
    static void header_line(ImVec2 pos,float width,float height) {
        auto* draw=ImGui::GetWindowDrawList();const float y=std::round(pos.y+height)-1;
        draw->AddRectFilled(ImVec2(pos.x,y),ImVec2(pos.x+width/2,y+1),tint(lane_control_color(false)));
        draw->AddRectFilled(ImVec2(pos.x+width/2,y),ImVec2(pos.x+width,y+1),tint(lane_control_color(true)));
    }
    static void capsule_path(ImDrawList* draw,ImVec2 min,ImVec2 max) {
        const float radius=(max.x-min.x)/2;
        draw->PathArcTo(ImVec2(min.x+radius,min.y+radius),radius,pi,2*pi);
        draw->PathArcTo(ImVec2(min.x+radius,max.y-radius),radius,0,pi);
    }
    void wheel_scroll(float position,float range,float visible,bool hovered,float& request) {
        const auto& io=ImGui::GetIO();
        if(!hovered||page_waiting_||wheel_consumed_||io.MouseWheel==0||io.KeyCtrl||io.Ctx->WheelingWindowScrolledFrame==ImGui::GetFrameCount())return;
        const float next=scrollbar_wheel_position(position,io.MouseWheel,ImGui::GetFontSize(),visible,range);
        if(next==position)return; // Leave an edge-bound wheel event for the enclosing scrollable.
        request=next;wheel_consumed_=true;
    }
    void page_scrollbar(ImVec2 min,ImVec2 max,float position,float range,float& request,std::string_view hint) {
        if(range<=0)return;
        const auto continuation=ImGui::GetCursorScreenPos();const float visible=max.y-min.y;
        const bool cursor_was_set=ImGui::GetIO().Ctx->CurrentWindow->DC.IsSetPos;
        constexpr float track_width=scrollbar_track_width,grab_width=6,padding=(track_width-grab_width)/2;
        const auto track=ImVec2(max.x+scrollbar_track_gap,min.y);
        const scrollbar_geometry grab(visible,range,position,grab_width,padding);
        // Extend horizontally into the parent's padding (otherwise half of a
        // nested track is clipped), but retain the page's vertical clip.
        const auto window=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
        const auto clip_min=ImGui::GetWindowDrawList()->GetClipRectMin(),clip_max=ImGui::GetWindowDrawList()->GetClipRectMax();
        ImGui::PushClipRect(ImVec2(window.x+1,std::max(window.y+1,clip_min.y)),ImVec2(window.x+size.x-1,std::min(window.y+size.y-1,clip_max.y)),false);
        {const auto unavailable=disabled(page_waiting_,tr(tips::contentUpdating));
        ImGui::SetCursorScreenPos(track);ImGui::InvisibleButton("page-scrollbar",ImVec2(track_width,visible));
        item_tooltip(hint);
        const bool hovered=ImGui::IsItemHovered(),active=ImGui::IsItemActive();
        auto* storage=ImGui::GetStateStorage();const auto id=ImGui::GetID("page-scrollbar-offset");
        const float mouse=ImGui::GetIO().MousePos.y-track.y;
        if(ImGui::IsItemActivated())storage->SetFloat(id,mouse>=grab.start&&mouse<=grab.start+grab.size?mouse-grab.start:grab.size/2);
        float start=grab.start;
        if(active){request=grab.position(mouse-storage->GetFloat(id),range);wheel_consumed_=true;}
        else wheel_scroll(position,range,visible,hovered,request);
        if(request>=0)start=scrollbar_geometry(visible,range,request,grab_width,padding).start;
        auto* draw=ImGui::GetWindowDrawList();capsule_path(draw,track,ImVec2(track.x+track_width,max.y));draw->PathFillConvex(ImGui::GetColorU32(ImVec4(0,0,0,0.9F)));
        const auto grip=ImVec2(track.x+(track_width-grab_width)/2,track.y+start);
        capsule_path(draw,grip,ImVec2(grip.x+grab_width,grip.y+grab.size));draw->PathFillConvex(tint(scrollbar_grab(hovered||active)));
        }ImGui::PopClipRect();ImGui::SetCursorScreenPos(continuation);
        ImGui::GetIO().Ctx->CurrentWindow->DC.IsSetPos=cursor_was_set; // Restore layout state, rather than extend it.
    }
public:
    static constexpr float control_height=28,combo_height=control_height,control_radius=14,window_radius=20;
    static ImVec4 input_bounds(ImVec2 min,ImVec2 max) {return ImVec4(std::round(min.x),std::round(min.y),std::round(max.x),std::round(max.y));}
    static void input_surface(ImDrawList& draw,ImVec2 min,ImVec2 max,bool highlighted) {
        const auto bounds=input_bounds(min,max);min=ImVec2(bounds.x,bounds.y);max=ImVec2(bounds.z,bounds.w);
        draw.AddRectFilled(min,max,tint(control_background(highlighted)));
        // Filled, pixel-aligned strips stay inside the field. Centered AA lines
        // can blend differently against the fill and the surrounding panel.
        const auto border=tint(control_border());
        draw.AddRectFilled(min,ImVec2(max.x,min.y+1),border);
        draw.AddRectFilled(ImVec2(min.x,max.y-1),max,border);
    }
    enum class icon { refresh,folder,edit,close,plus,minus,copy,check,gear };
    panel_widgets(panel_state& state,panel_assets& assets,HWND window):state_(state),assets_(assets),window_(window){}
    const char* tr(text::translated_text value) const {return state_.tr(value);}
    struct disabled_scope {
        panel_widgets& owner;
        std::string_view previous;
        disabled_scope(panel_widgets& ui,bool condition,std::string_view reason):owner(ui),previous(ui.disabled_hint_) {
            IM_ASSERT(!reason.empty() && "Disabled controls require an explanation");
            if(condition && previous.empty())owner.disabled_hint_=reason;
            ImGui::BeginDisabled(condition);
        }
        disabled_scope(const disabled_scope&)=delete;
        ~disabled_scope(){ImGui::EndDisabled();owner.disabled_hint_=previous;}
    };
    [[nodiscard]] disabled_scope disabled(bool condition,std::string_view reason){return {*this,condition,reason};}
    void link_cursor() {if(ImGui::IsItemHovered()){state_.link_hand_requested=true;ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);}}
    float link_width(const std::string& caption,int image=-1) {return std::ceil(assets_.measure(caption,14).x)+(image>=0?24+(caption.empty()?0:2):0);}
    bool link(const char* id,const std::string& caption,std::string_view hint,ImVec2 size={},int image=-1) {
        const auto pos=ImGui::GetCursorScreenPos(),measured=assets_.measure(caption,14);
        if(size.x<=0)size.x=std::max(1.0F,std::min(link_width(caption,image),ImGui::GetContentRegionAvail().x));
        if(size.y<=0)size.y=24;
        const bool clicked=ImGui::InvisibleButton(id,size);item_tooltip(hint);
        link_cursor();
        const auto ink=ImGui::IsItemHovered()?lane_accent_color(false):IM_COL32(36,146,186,255);
        const auto color=tint(ink);
        if(image>=0)assets_.community_image(static_cast<unsigned>(image),pos,24,color);
        const float left=pos.x+(image>=0?24+(caption.empty()?0:2):0),top=pos.y+(size.y-measured.y)/2;
        clipped(caption,ImVec2(left,pos.y),ImVec2(pos.x+size.x,pos.y+size.y),ImVec2(left,top),ink,14,false,true);
        if(!caption.empty())ImGui::GetWindowDrawList()->AddLine(ImVec2(left,top+assets_.text_ink(14).bottom),ImVec2(std::min(left+measured.x,pos.x+size.x),top+assets_.text_ink(14).bottom),color);
        return clicked;
    }
    void label(const std::string& value,ImU32 color=IM_COL32(242,244,248,255),unsigned size=16,bool trim_bottom=false) {const auto pos=ImGui::GetCursorScreenPos();const auto measured=assets_.measure(value,size);const float width=std::min(measured.x,ImGui::GetContentRegionAvail().x);ImGui::Dummy(ImVec2(width,trim_bottom?assets_.text_ink(size).bottom:measured.y));clipped(value,pos,ImVec2(pos.x+width,pos.y+measured.y),pos,color,size);}
    void tooltip(const std::string& value,bool warning=false) {
        if(value.empty())return;
        explicit_tooltip_=true;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(5,5));ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,5);ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,5);
        ImGui::SetNextWindowSize(ImVec2(std::min(420.0F,assets_.measure(value,14).x+10),0));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0,0),ImVec2(420,FLT_MAX));
        if(ImGui::BeginTooltip()){help(value,warning);ImGui::EndTooltip();}
        ImGui::PopStyleVar(3);
    }
    void item_tooltip(std::string_view hint) {
        IM_ASSERT(!hint.empty() && "Every interactive control requires tooltip text");
        if(!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))return;
        if(!disabled_hint_.empty())hint=disabled_hint_;
        if(state_.control_tooltip_text!=hint)state_.control_tooltip_text.assign(hint);
        tooltip_pending_=true;
    }
    void finish_tooltips() {
        const auto* existing=ImGui::GetIO().Ctx->TooltipPreviousWindow;
        // Existing custom and native color-picker tooltips retain their content.
        if(tooltip_pending_ && !explicit_tooltip_ && !(existing && existing->Active))tooltip(state_.control_tooltip_text);
        tooltip_pending_=false;
    }
    void single_line(const char* id,const std::string& value,unsigned size=14) {
        attach_text(size);
        ImGui::PushID(id);label(value,IM_COL32(170,181,196,255),size,true);ImGui::PopID();
    }
    void attach_text(unsigned size=14) {
        const auto button_ink=assets_.text_ink(16);
        const float gap=button_text_bottom_padding(control_height,button_ink.bitmap_height,button_ink.bottom);
        const auto pos=ImGui::GetCursorScreenPos();ImGui::SetCursorScreenPos(ImVec2(pos.x,ImGui::GetItemRectMax().y+gap-assets_.text_ink(size).top));
    }
    void attached_help(const std::string& value,bool warning=false) {if(!value.empty()){attach_text();help(value,warning);}}
    bool linked_help(const char* id,const std::string& prefix,const std::string& link,const std::string& suffix,std::string_view hint) {
        attach_text();const auto pos=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
        const auto before=assets_.measure(prefix,14),word=assets_.measure(link,14);const auto ink=assets_.text_ink(14);
        ImGui::Dummy(ImVec2(width,ink.bottom));const auto next=ImGui::GetCursorScreenPos();
        const ImVec2 link_pos(pos.x+before.x,pos.y);ImGui::SetCursorScreenPos(link_pos);
        const bool clicked=ImGui::InvisibleButton(id,word);link_cursor();
        item_tooltip(hint);
        const auto gray=tint(IM_COL32(170,181,196,255)),cyan=tint(lane_accent_color(false));
        assets_.draw(prefix,pos,gray,14);assets_.draw(link,link_pos,cyan,14);assets_.draw(suffix,ImVec2(link_pos.x+word.x,pos.y),gray,14);
        ImGui::GetWindowDrawList()->AddLine(ImVec2(link_pos.x,pos.y+ink.bottom),ImVec2(link_pos.x+word.x,pos.y+ink.bottom),cyan);
        ImGui::SetCursorScreenPos(next);return clicked;
    }
    void diagnostic_text(const std::string& value) {
        // Live counters must not allocate/cache a new bitmap for every value.
        // Use the existing ImGui atlas for these ASCII diagnostic rows only.
        ImGui::PushFont(ImGui::GetFont(),14);ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(170/255.0F,181/255.0F,196/255.0F,1));
        ImGui::TextWrapped("%s",value.c_str());ImGui::PopStyleColor();ImGui::PopFont();
    }
    void centered_label(const std::string& value,unsigned size=14,ImU32 color=IM_COL32(170,181,196,255)) {
        const auto pos=ImGui::GetCursorScreenPos(),measured=assets_.measure(value,size);const float width=ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(width,measured.y));clipped(value,pos,ImVec2(pos.x+width,pos.y+measured.y),ImVec2(pos.x+std::max(0.0F,(width-measured.x)/2),pos.y),color,size);
    }
    void center_control(float width) {ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.0F,(ImGui::GetContentRegionAvail().x-width)/2));}
    void table_heading_rule(float width) {
        ImGui::TableNextRow(0,12);ImGui::TableSetColumnIndex(0);const auto pos=ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(1,12));auto color=panel_border();color.w*=0.5F;
        auto* draw=ImGui::GetWindowDrawList();const auto window=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
        draw->PushClipRect(window,ImVec2(window.x+size.x,window.y+size.y),false);
        draw->AddLine(ImVec2(pos.x,pos.y+5),ImVec2(pos.x+width,pos.y+5),ImGui::GetColorU32(color),1);draw->PopClipRect();
    }
    static float layout_button_width() {return grid_column_width(ImGui::GetContentRegionAvail().x,ImGui::GetStyle().ItemSpacing.x);}
    template<class Actions> void title_actions(const char* id,const std::string& title,unsigned count,Actions actions,const std::string& status={},bool centered=false) {
        ImGui::PushID(id);const auto pos=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
        const float action_width=static_cast<float>(count)*control_height+static_cast<float>(count?count-1:0)*ImGui::GetStyle().ItemSpacing.x;
        const auto measured=assets_.measure(title),status_size=assets_.measure(status,14);ImGui::Dummy(ImVec2(width,control_height));
        const float status_right=pos.x+width-action_width-8,status_left=status_right-status_size.x;
        clipped(title,pos,ImVec2(status.empty()?status_right:status_left-8,pos.y+control_height),ImVec2(pos.x+(centered?std::max(0.0F,(width-measured.x)/2):0),pos.y+(control_height-measured.y)/2));
        if(!status.empty())clipped(status,ImVec2(status_left,pos.y),ImVec2(status_right,pos.y+control_height),ImVec2(status_left,pos.y+(control_height-status_size.y)/2),IM_COL32(170,181,196,255),14);
        ImGui::SetCursorScreenPos(ImVec2(pos.x+width-action_width,pos.y));actions();
        ImGui::SetCursorScreenPos(ImVec2(pos.x,pos.y+control_height+ImGui::GetStyle().ItemSpacing.y));ImGui::PopID();
    }
    template<class Content> void field(const char* id,const std::string& name,std::string_view hint,Content content,bool pending=false) {
        IM_ASSERT(!hint.empty() && "Every field requires tooltip text");
        if(ImGui::BeginTable(id,2,ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("label",ImGuiTableColumnFlags_WidthFixed,196);ImGui::TableSetupColumn("value",ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextColumn();const auto pos=ImGui::GetCursorScreenPos();const auto measured=assets_.measure(name);const float labelWidth=ImGui::GetContentRegionAvail().x;ImGui::Dummy(ImVec2(labelWidth,measured.y));
            ImGui::TableNextColumn();const auto valuePos=ImGui::GetCursorScreenPos();content();const float height=ImGui::GetCursorScreenPos().y-valuePos.y-ImGui::GetStyle().ItemSpacing.y;ImGui::TableSetColumnIndex(0);
            const auto min=ImVec2(pos.x,valuePos.y),max=ImVec2(pos.x+labelWidth,valuePos.y+height);
            const ImVec2 label_pos(pos.x,valuePos.y+(height-measured.y)/2);
            clipped(name,min,max,label_pos);
            if(pending)clipped("*",min,max,ImVec2(label_pos.x+measured.x+4,label_pos.y),warning_text_color());
            if(ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(min,max))tooltip(std::string(hint));
            ImGui::EndTable();
        }
    }
    void section(const std::string& name) {
        const auto pos=ImGui::GetCursorScreenPos();const auto width=ImGui::GetContentRegionAvail().x;ImGui::Dummy(ImVec2(width,combo_height));
        header_line(pos,width,combo_height);
        const auto measured=assets_.measure(name,16,true);clipped(name,ImVec2(pos.x+14,pos.y),ImVec2(pos.x+width-14,pos.y+combo_height),ImVec2(pos.x+std::max(14.0F,(width-measured.x)/2),pos.y+(combo_height-measured.y)/2),IM_COL32(242,244,248,255),16,true);
    }
    void status(const std::string& name,const lane_indicator_state& state,ImU32 color,unsigned size=20) {
        const auto pos=ImGui::GetCursorScreenPos();const auto width=ImGui::GetContentRegionAvail().x;const auto measured=assets_.measure(name,size);const auto height=measured.y;ImGui::Dummy(ImVec2(width,height));
        clipped(name,pos,ImVec2(pos.x+width-20,pos.y+height),pos,color,size);
        const ImVec2 center(pos.x+std::min(measured.x,std::max(0.0F,width-20))+13,pos.y+height/2);
        ImGui::GetWindowDrawList()->AddCircleFilled(center,5,tint(lane_indicator_color(state)));
        if(ImGui::IsMouseHoveringRect(ImVec2(center.x-7,center.y-7),ImVec2(center.x+7,center.y+7)))
            tooltip(lane_output_text(state.value,state_.chinese),lane_output_notice(state.value));
    }
    void status(const std::string& name,bool running,ImU32 color,unsigned size=20) {
        status(name,lane_indicator_state{running?lane_output_state::ready:lane_output_state::error},color,size);
    }
    template<class Body> void status_description(const std::string& name,const std::string& description,const lane_indicator_state& state,ImU32 color,Body body) {
        const auto top=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
        status(name,state,color);attach_text();
        const auto text_pos=ImGui::GetCursorScreenPos();const auto line=assets_.measure(description,14);
        ImGui::Dummy(ImVec2(width,assets_.text_ink(14).bottom));
        const bool editing=body();
        const ImVec2 bottom(top.x+width,ImGui::GetItemRectMax().y);
        clipped(description,text_pos,ImVec2(text_pos.x+width,text_pos.y+line.y),text_pos,IM_COL32(170,181,196,255),14,false,false,
            editing||ImGui::IsMouseHoveringRect(top,bottom));
    }
    void wrapped_text(const std::string& value,ImU32 color=IM_COL32(242,244,248,255),unsigned size=16) {
        const auto& lines=assets_.wrap_lines(value,size,ImGui::GetContentRegionAvail().x);
        for(size_t i=0;i<lines.size();++i){if(i)attach_text(size);label(lines[i],color,size,true);}
    }
    #include "replay_operation_strip.inl"
    void help(const std::string& value,bool warning=false) {wrapped_text(value,warning?warning_text_color():IM_COL32(170,181,196,255),14);}
    void wipe_help() {
        std::string value=tr(text::wipeHelp);
        for(const auto& [token,key]:{std::pair<std::string,const key_binding*>{"{left}",&state_.wipe_left},{"{right}",&state_.wipe_right}}) {
            const auto found=value.find(token);if(found!=std::string::npos)value.replace(found,token.size(),key_name(state_,*key));
        }
        attached_help(value);
    }
    void crop_help() {
        if(!state_.crop_left.key || !state_.crop_right.key)return;
        std::string value=tr(text::cropKeyHelp);
        for(const auto& [token,key]:{std::pair<std::string,const key_binding*>{"{left}",&state_.crop_left},{"{right}",&state_.crop_right}}) {
            const auto found=value.find(token);if(found!=std::string::npos)value.replace(found,token.size(),key_name(state_,*key));
        }
        attached_help(value);
    }
    bool button(const char* id,const std::string& value,std::string_view hint,ImVec2 size=ImVec2(0,control_height),bool selected=false,bool secondary=false,bool hover_highlight=true,bool bold=false) {
        if(size.x<=0) size.x=ImGui::GetContentRegionAvail().x;
        const auto pos=ImGui::GetCursorScreenPos();const bool hit=ImGui::InvisibleButton(id,size);
        auto* draw=ImGui::GetWindowDrawList();const bool hover=hover_highlight&&ImGui::IsItemHovered();
        const auto color=selected?lane_control_background(secondary,hover||ImGui::IsItemActive()):control_background(hover);
        draw->AddRectFilled(pos,ImVec2(pos.x+size.x,pos.y+size.y),tint(color),size.y/2);
        draw->AddRect(pos,ImVec2(pos.x+size.x,pos.y+size.y),tint(selected?lane_control_border(secondary):control_border()),size.y/2);
        const auto textSize=assets_.measure(value,16,bold);const float padding=bold?4.0F:8.0F;
        clipped(value,ImVec2(pos.x+padding,pos.y),ImVec2(pos.x+size.x-padding,pos.y+size.y),ImVec2(pos.x+std::max(padding,(size.x-textSize.x)/2),pos.y+(size.y-textSize.y)/2),IM_COL32(242,244,248,255),16,bold,true);
        item_tooltip(hint);
        return hit;
    }
    bool list_row(const char* id,const std::string& value,std::string_view hint,float width) {
        const auto pos=ImGui::GetCursorScreenPos();
        const bool hit=ImGui::InvisibleButton(id,ImVec2(width,control_height),ImGuiButtonFlags_EnableNav);
        const auto measured=assets_.measure(value);clipped(value,pos,ImVec2(pos.x+width,pos.y+control_height),ImVec2(pos.x+2,pos.y+(control_height-measured.y)/2));item_tooltip(hint);
        return hit;
    }
    void highlight_row(ImVec2 pos,float width,bool hovered) {
        if(hovered)ImGui::GetWindowDrawList()->AddRectFilled(pos,ImVec2(pos.x+width,pos.y+control_height),tint(control_background(true)));
    }
    void warning_icon(const char* id,const std::string& hint,bool question=false) {
        const auto pos=ImGui::GetCursorScreenPos();ImGui::InvisibleButton(id,ImVec2(control_height,control_height));
        auto* draw=ImGui::GetWindowDrawList();const ImVec2 center(pos.x+control_height/2,pos.y+control_height/2);
        if(question){const auto size=assets_.measure("?",16);draw->AddCircle(center,10,tint(IM_COL32(244,192,64,255)));assets_.draw("?",ImVec2(center.x-size.x/2,center.y-size.y/2),tint(IM_COL32(244,192,64,255)),16);}
        else {
            draw->AddTriangleFilled(ImVec2(center.x,center.y-9),ImVec2(center.x+10,center.y+8),ImVec2(center.x-10,center.y+8),tint(IM_COL32(244,192,64,255)));
            draw->AddRectFilled(ImVec2(center.x-1,center.y-4),ImVec2(center.x+1,center.y+2),tint(IM_COL32(25,30,39,255)));
            draw->AddCircleFilled(ImVec2(center.x,center.y+5),1,tint(IM_COL32(25,30,39,255)));
        }
        item_tooltip(hint);
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))tooltip(hint,true);
    }
    bool font_style_button(const char* id,bool& selected,std::string_view hint,bool italic) {
        const bool hit=button(id,italic?"":"B",hint, ImVec2(control_height,control_height),selected,false,false,!italic);
        if(italic) {
            const auto min=ImGui::GetItemRectMin();const ImVec2 center(min.x+control_height/2,min.y+control_height/2);
            auto* draw=ImGui::GetWindowDrawList();const auto ink=tint(IM_COL32(242,244,248,255));
            const ImVec2 stem[]{{center.x+1,center.y-6},{center.x+3,center.y-6},{center.x-1,center.y+6},{center.x-3,center.y+6}};
            draw->AddConvexPolyFilled(stem,4,ink);
            draw->AddLine(ImVec2(center.x-2,center.y-6),ImVec2(center.x+6,center.y-6),ink,1.5F);
            draw->AddLine(ImVec2(center.x-6,center.y+6),ImVec2(center.x+2,center.y+6),ink,1.5F);
        }
        if(hit)selected=!selected;return hit;
    }
    void draw_control_thumb(ImVec2 center,float diameter,bool highlight,ImU32 a_border=lane_control_border(false),ImU32 b_border=lane_control_border(true)) {
        auto* draw=ImGui::GetWindowDrawList();const float radius=diameter/2;
        draw->AddCircleFilled(center,radius,tint(control_thumb_color(highlight)));
        for(unsigned lane=0;lane<2;++lane) {
            draw->PushClipRect(ImVec2(lane?center.x:center.x-radius-1,center.y-radius-1),ImVec2(lane?center.x+radius+1:center.x,center.y+radius+1),true);
            // AddCircle insets its 1px stroke; clipping only splits the ring.
            draw->AddCircle(center,radius,tint(lane?b_border:a_border),0,1);
            draw->PopClipRect();
        }
    }
    bool checkbox(const char* id,const std::string& value,std::string_view hint,bool& checked,bool pending=false) {
        constexpr switch_geometry shape(control_height);
        const auto pos=ImGui::GetCursorScreenPos(),textSize=assets_.measure(value);
        const float marker_width=pending?assets_.measure("*").x+4:0;
        const float gap=value.empty()?0.0F:10.0F,width=std::min(shape.width+gap+textSize.x+marker_width,ImGui::GetContentRegionAvail().x);
        const bool hit=ImGui::InvisibleButton(id,ImVec2(width,control_height));if(hit)checked=!checked;
        item_tooltip(hint);
        const bool highlight=ImGui::IsItemHovered()||ImGui::IsItemActive();
        auto* draw=ImGui::GetWindowDrawList();
        const ImVec2 center(pos.x+shape.center_x(checked),pos.y+control_height/2);
        const auto maximum=ImVec2(pos.x+shape.width,pos.y+control_height);
        const auto border=lane_control_border(!checked);
        draw->AddRectFilled(pos,maximum,tint(lane_control_color(!checked,highlight)),control_radius);
        draw->AddRect(pos,maximum,tint(border),control_radius);
        draw_control_thumb(center,shape.diameter,highlight,border,border);
        const ImVec2 text_min(pos.x+shape.width+gap,pos.y),text_max(pos.x+width,pos.y+control_height);
        const ImVec2 text_pos(text_min.x,pos.y+(control_height-textSize.y)/2);
        clipped(value,text_min,text_max,text_pos,IM_COL32(242,244,248,255),16,false,true);
        if(pending)clipped("*",text_min,text_max,ImVec2(text_pos.x+textSize.x+4,text_pos.y),warning_text_color(),16,false,true);
        return hit;
    }
    void key(const char* id,key_binding& value,std::string_view hint,float width=0,const std::string& prefix="") {
        const auto name=prefix+(state_.binding==&value?tr(text::binding):key_name(state_,value));
        if(button(id,name,hint, ImVec2(width,control_height))) {state_.binding=&value;state_.binding_released=false;}
        if(ImGui::IsItemClicked(ImGuiMouseButton_Right)) {value={};state_.config(true);}
    }
    template<class Choice> bool combo(const char* id,const std::string& value,std::string_view hint,Choice choices) {
        ImGui::PushID(id);const auto pos=ImGui::GetCursorScreenPos();const auto width=ImGui::GetContentRegionAvail().x;
        if(ImGui::InvisibleButton("button",ImVec2(width,combo_height)))ImGui::OpenPopup("list");
        item_tooltip(hint);
        const bool expanded=ImGui::IsPopupOpen("list");const auto corners=expanded?ImDrawFlags_RoundCornersTop:ImDrawFlags_RoundCornersAll;
        auto* draw=ImGui::GetWindowDrawList();draw->AddRectFilled(pos,ImVec2(pos.x+width,pos.y+combo_height),tint(ImGui::IsItemHovered()?IM_COL32(65,78,97,220):IM_COL32(52,64,80,184)),control_radius,corners);
        draw->AddRect(pos,ImVec2(pos.x+width,pos.y+combo_height),tint(IM_COL32(134,154,178,100)),control_radius,corners);
        const auto measured=assets_.measure(value);clipped(value,ImVec2(pos.x+combo_height/2,pos.y),ImVec2(pos.x+width-combo_height,pos.y+combo_height),ImVec2(pos.x+combo_height/2,pos.y+(combo_height-measured.y)/2),IM_COL32(242,244,248,255),16,false,true);
        arrow(ImVec2(pos.x+width-combo_height/2,pos.y+combo_height/2));
        const float popupWidth=width;
        const float popupTop=pos.y+combo_height,popupBottom=ImGui::GetIO().DisplaySize.y-8;
        const float popupHeight=std::max(control_height,popupBottom-popupTop);
        ImGui::SetNextWindowPos(ImVec2(pos.x,std::min(popupTop,popupBottom-control_height)));ImGui::SetNextWindowSizeConstraints(ImVec2(popupWidth,0),ImVec2(popupWidth,popupHeight));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(0,0));ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize,0);ImGui::PushStyleColor(ImGuiCol_PopupBg,ImVec4(0,0,0,0));
        const bool open=ImGui::BeginPopup("list",ImGuiWindowFlags_AlwaysAutoResize);
        if(open) {
            auto* popupDraw=ImGui::GetWindowDrawList();const auto min=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();const auto max=ImVec2(min.x+size.x,min.y+size.y);
            popupDraw->AddRectFilled(min,max,tint(IM_COL32(38,48,64,250)),control_radius,ImDrawFlags_RoundCornersBottom);popupDraw->AddRect(min,max,tint(IM_COL32(134,154,178,100)),control_radius,ImDrawFlags_RoundCornersBottom);popup_first_=true;choices();ImGui::EndPopup();
        }
        ImGui::PopStyleColor();ImGui::PopStyleVar(3);ImGui::PopID();return open;
    }
    bool choice(const char* id,const std::string& value,std::string_view hint,bool selected) {
        const auto pos=ImGui::GetCursorScreenPos();const auto width=ImGui::GetContentRegionAvail().x;const bool hit=ImGui::InvisibleButton(id,ImVec2(width,control_height));auto* draw=ImGui::GetWindowDrawList();item_tooltip(hint);
        if(ImGui::IsItemHovered())draw->AddRectFilled(pos,ImVec2(pos.x+width,pos.y+control_height),tint(IM_COL32(65,78,97,220)));
        if(!popup_first_)draw->AddLine(pos,ImVec2(pos.x+width,pos.y),tint(IM_COL32(134,154,178,70)));popup_first_=false;
        const auto measured=assets_.measure(value);clipped(value,ImVec2(pos.x+12,pos.y),ImVec2(pos.x+width-12,pos.y+control_height),ImVec2(pos.x+12,pos.y+(control_height-measured.y)/2),selected?lane_accent_color(false):IM_COL32(242,244,248,255),16,false,true);return hit;
    }

    bool icon_button(const char* id,icon glyph,const std::string& hint) {
        IM_ASSERT(!hint.empty() && "Every icon button requires tooltip text");
        const auto pos=ImGui::GetCursorScreenPos();const bool hit=ImGui::InvisibleButton(id,ImVec2(control_height,control_height));
        auto* draw=ImGui::GetWindowDrawList();const auto center=ImVec2(pos.x+control_radius,pos.y+control_radius);
        draw->AddCircleFilled(center,control_radius,tint(ImGui::IsItemHovered()?IM_COL32(65,78,97,220):IM_COL32(52,64,80,150)));
        draw->AddCircle(center,control_radius,tint(control_border()));
        const auto ink=tint(IM_COL32(220,228,238,255));
        if(glyph==icon::refresh) {
            draw->PathArcTo(center,6,-2.35F,2.35F,18);draw->PathStroke(ink,0,1.5F);
            draw->AddTriangleFilled(ImVec2(center.x-8,center.y+3),ImVec2(center.x-3,center.y+3),ImVec2(center.x-5.5F,center.y+8),ink);
        } else if(glyph==icon::folder) {
            draw->PathLineTo(ImVec2(center.x-8,center.y+6));draw->PathLineTo(ImVec2(center.x-8,center.y-6));
            draw->PathLineTo(ImVec2(center.x-2,center.y-6));draw->PathLineTo(ImVec2(center.x+1,center.y-3));
            draw->PathLineTo(ImVec2(center.x+8,center.y-3));draw->PathLineTo(ImVec2(center.x+8,center.y+6));draw->PathStroke(ink,ImDrawFlags_Closed,1.5F);
            draw->AddLine(ImVec2(center.x-7,center.y-1),ImVec2(center.x+7,center.y-1),ink,1.5F);
        } else if(glyph==icon::edit) {
            draw->AddQuad(ImVec2(center.x-6,center.y+3),ImVec2(center.x+3,center.y-6),ImVec2(center.x+6,center.y-3),ImVec2(center.x-3,center.y+6),ink,1.5F);
            draw->AddTriangleFilled(ImVec2(center.x-7,center.y+7),ImVec2(center.x-6,center.y+3),ImVec2(center.x-3,center.y+6),ink);
        } else if(glyph==icon::plus || glyph==icon::minus) {
            draw->AddLine(ImVec2(center.x-6,center.y),ImVec2(center.x+6,center.y),ink,1.5F);
            if(glyph==icon::plus)draw->AddLine(ImVec2(center.x,center.y-6),ImVec2(center.x,center.y+6),ink,1.5F);
        } else if(glyph==icon::copy) {
            draw->AddRect(ImVec2(center.x-7,center.y-7),ImVec2(center.x+3,center.y+3),ink,0,0,1.5F);
            draw->AddRect(ImVec2(center.x-3,center.y-3),ImVec2(center.x+7,center.y+7),ink,0,0,1.5F);
        } else if(glyph==icon::check) {
            draw->PathLineTo(ImVec2(center.x-7,center.y));draw->PathLineTo(ImVec2(center.x-2,center.y+5));draw->PathLineTo(ImVec2(center.x+7,center.y-6));draw->PathStroke(ink,0,2);
        } else if(glyph==icon::gear) {
            for(unsigned i=0;i<48;++i) {
                const float angle=static_cast<float>(i)*6.2831853F/48;
                const float radius=(i%6>=1 && i%6<=3)?8.0F:6.0F;
                draw->PathLineTo(ImVec2(center.x+std::cos(angle)*radius,center.y+std::sin(angle)*radius));
            }
            draw->PathStroke(ink,ImDrawFlags_Closed,1.5F);draw->AddCircle(center,2.5F,ink,12,1.5F);
        } else {
            // PathStroke avoids AddLine's implicit half-pixel translation.
            draw->PathLineTo(ImVec2(center.x-4,center.y-4));draw->PathLineTo(ImVec2(center.x+4,center.y+4));draw->PathStroke(ink,0,1.5F);
            draw->PathLineTo(ImVec2(center.x+4,center.y-4));draw->PathLineTo(ImVec2(center.x-4,center.y+4));draw->PathStroke(ink,0,1.5F);
        }
        item_tooltip(hint);
        return hit;
    }
    bool color(const char* id,float* value,std::string_view hint) {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,0);
        const bool changed=ImGui::ColorEdit3(id,value,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel);
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),tint(IM_COL32(141,158,182,220)),0);
        ImGui::PopStyleVar();
        item_tooltip(hint);
        return changed;
    }
    bool color_pair_field(const char* id,const std::string& title,std::string_view hint,float* a,float* b,const float* reset_a,const float* reset_b) {
        ImGui::PushID(id);
        bool changed=false;const float center=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x/2;
        field(id,title,hint, [&]{
            const auto row=ImGui::GetCursorScreenPos();const float right=row.x+ImGui::GetContentRegionAvail().x;
            const float size=ImGui::GetFrameHeight(),height=std::max(control_height,size),colorY=row.y+(height-size)/2;
            ImGui::SetCursorScreenPos(ImVec2(center-4-size,colorY));changed|=color("##a",a, hint);
            ImGui::SetCursorScreenPos(ImVec2(center+4,colorY));changed|=color("##b",b, hint);
            ImGui::SetCursorScreenPos(ImVec2(right-control_height,row.y+(height-control_height)/2));
            if(icon_button("reset",icon::refresh,tr(text::reset))){std::copy_n(reset_a,3,a);std::copy_n(reset_b,3,b);changed=true;}
            ImGui::SetCursorScreenPos(ImVec2(row.x,row.y+height+ImGui::GetStyle().ItemSpacing.y));
        });ImGui::PopID();return changed;
    }
    bool color_field(const char* id,const std::string& title,std::string_view hint,float* value,const float* reset_value) {
        ImGui::PushID(id);bool changed=false;const float center=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x/2;
        field(id,title,hint, [&]{
            const auto row=ImGui::GetCursorScreenPos();const float right=row.x+ImGui::GetContentRegionAvail().x;
            const float size=ImGui::GetFrameHeight(),height=std::max(control_height,size);
            ImGui::SetCursorScreenPos(ImVec2(center-size/2,row.y+(height-size)/2));changed|=color("##color",value, hint);
            ImGui::SetCursorScreenPos(ImVec2(right-control_height,row.y+(height-control_height)/2));
            if(icon_button("reset",icon::refresh,tr(text::reset))){std::copy_n(reset_value,3,value);changed=true;}
            ImGui::SetCursorScreenPos(ImVec2(row.x,row.y+height+ImGui::GetStyle().ItemSpacing.y));
        });ImGui::PopID();return changed;
    }
    bool divider_control() {
        bool changed=false;
        field("divider-width-field",state_.chinese?"分割线宽度":"Divider width",tr(tips::dividerWidth), [&]{
            const auto name=[&](unsigned width){return width?std::to_string(width)+"x":std::string(state_.chinese?"不显示":"Hidden");};
            combo("divider-width",name(state_.divider_width),tr(tips::dividerWidth), [&]{for(unsigned width=0;width<=5;++width)if(choice(name(width).c_str(),name(width),tr(tips::dividerWidth), state_.divider_width==width)){state_.divider_width=width;changed=true;ImGui::CloseCurrentPopup();}});
        });
        const panel_state defaults;
        changed|=color_field("divider-color",state_.chinese?"分割线颜色":"Divider color",tr(tips::dividerColor), state_.divider_color,defaults.divider_color);
        if(changed)state_.config(true);return changed;
    }
    float push_input_font() {
        // Static product text uses DirectWrite physical pixels; ImGui's global
        // font/DPI scale must not enlarge only the editable controls.
        const float height=assets_.measure("Ag",16).y;
        ImGui::PushFont(nullptr,16/(ImGui::GetStyle().FontScaleMain*ImGui::GetStyle().FontScaleDpi));return height;
    }
    bool edit_text(const char* id,std::string& value,std::string_view hint,ImVec2 min,ImVec2 max,bool right_aligned,ImGuiInputTextFlags flags=0) {
        auto* storage=ImGui::GetStateStorage();const auto inputId=ImGui::GetID(id);
        const auto originKey=inputId^0x3817ac01U,frameKey=inputId^0x3817ac02U,anchorKey=inputId^0x3817ac03U,dragKey=inputId^0x3817ac04U;
        const int frame=ImGui::GetFrameCount();const bool prior=storage->GetInt(frameKey,-2)==frame-1;
        const float origin=prior?min.x+storage->GetFloat(originKey):right_aligned?max.x-2-assets_.edit_advance(value):min.x+2;
        const bool clicked=ImGui::IsMouseHoveringRect(min,max)&&ImGui::IsMouseClicked(ImGuiMouseButton_Left)&&!ImGui::GetIO().KeyCtrl&&!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if(clicked)storage->SetInt(dragKey,1);
        const bool dragging=storage->GetInt(dragKey)!=0&&ImGui::IsMouseDragging(ImGuiMouseButton_Left);
        struct edit_snapshot {
            std::string* value;std::string text;panel_assets* assets;float mouse_x;bool clicked,dragging,shift;int anchor,cursor=0,start=0,end=0;
        } edit{&value,value,&assets_,ImGui::GetIO().MousePos.x-origin-1,clicked,dragging,ImGui::GetIO().KeyShift,storage->GetInt(anchorKey)};
        push_input_font();ImGui::SetCursorScreenPos(min);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(2,std::max(0.0F,(max.y-min.y-ImGui::GetFontSize())/2)));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,0);ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,0);
        // InputTextCursor has its own style color; hiding Text alone leaves a
        // second native caret at the native font's differently aligned position.
        for(const auto color:{ImGuiCol_FrameBg,ImGuiCol_FrameBgHovered,ImGuiCol_FrameBgActive,ImGuiCol_Text,ImGuiCol_TextSelectedBg,ImGuiCol_InputTextCursor})ImGui::PushStyleColor(color,ImVec4(0,0,0,0));
        ImGui::SetNextItemWidth(max.x-min.x);
        const bool changed=ImGui::InputText(id,value.data(),value.capacity()+1,flags|ImGuiInputTextFlags_CallbackResize|ImGuiInputTextFlags_CallbackAlways,
            [](ImGuiInputTextCallbackData* data){auto& item=*static_cast<edit_snapshot*>(data->UserData);
                if(data->EventFlag==ImGuiInputTextFlags_CallbackResize){item.value->resize(data->BufTextLen);data->Buf=item.value->data();return 0;}
                item.text.assign(data->Buf,data->BufTextLen);
                // InputText's native font and left origin do not describe our
                // DirectWrite glyphs. Map mouse edits through the drawn origin.
                if(item.clicked || item.dragging) {
                    const int position=item.assets->edit_hit_test(item.text,item.mouse_x);
                    if(item.clicked && !item.shift)item.anchor=position;
                    data->CursorPos=position;data->SelectionStart=std::clamp(item.anchor,0,data->BufTextLen);data->SelectionEnd=position;
                }
                item.cursor=data->CursorPos;item.start=data->SelectionStart;item.end=data->SelectionEnd;return 0;},&edit);
        const bool active=ImGui::IsItemActive();
        ImGui::PopStyleColor(6);ImGui::PopStyleVar(3);ImGui::PopFont();
        auto* draw=ImGui::GetWindowDrawList();
        // InputText owns the current-frame editing focus. Paint after it reports
        // that state, but before our text/selection/caret. All editable fields
        // share the ordinary control hover/active fill.
        input_surface(*draw,min,max,active||ImGui::IsItemHovered());draw->PushClipRect(min,max,true);
        const float width=assets_.edit_advance(edit.text),available=max.x-min.x-4;
        const auto offset=[&](int index){return assets_.edit_advance(edit.text.substr(0,static_cast<size_t>(std::max(0,index))));};
        float x=right_aligned?max.x-2-width:min.x+2;
        if(active && width>available) {
            float scroll=std::clamp(min.x+2-origin,0.0F,width-available);const float cursor=offset(edit.cursor);
            if(cursor<scroll)scroll=cursor;else if(cursor>scroll+available)scroll=cursor-available;
            x=min.x+2-std::clamp(scroll,0.0F,width-available);
        }
        storage->SetFloat(originKey,x-min.x);storage->SetInt(frameKey,frame);
        if(active)storage->SetInt(anchorKey,edit.cursor==edit.start?edit.end:edit.start);
        if(!ImGui::IsMouseDown(ImGuiMouseButton_Left))storage->SetInt(dragKey,0);
        if(active && edit.start!=edit.end)draw->AddRectFilled(ImVec2(x+offset(std::min(edit.start,edit.end)),min.y),ImVec2(x+offset(std::max(edit.start,edit.end)),max.y),tint(lane_accent_color(false,95)));
        assets_.draw_edit_text(edit.text,ImVec2(x,min.y),tint(IM_COL32(242,244,248,255)));
        if(active) {
            const float caret=x+offset(edit.cursor)+1;
            if(std::fmod(ImGui::GetTime(),1.0)<0.6)draw->AddLine(ImVec2(caret,min.y+2),ImVec2(caret,max.y-2),tint(IM_COL32(242,244,248,255)));
            position_panel_ime(window_,std::clamp(caret,min.x,max.x-1),min.y,max.y-min.y,ImGui::GetIO().DisplaySize.x,ImGui::GetIO().DisplaySize.y);
        }
        draw->PopClipRect();if(ImGui::IsMouseHoveringRect(min,max))ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
        item_tooltip(hint);
        return changed;
    }
    bool input_field(const char* id,std::string& value,std::string_view hint,float width,ImGuiInputTextFlags flags=0,bool focus=false) {
        const auto pos=ImGui::GetCursorScreenPos();
        const float height=assets_.measure("Ag",16).y;
        const ImVec2 min(pos.x,pos.y+(control_height-height)/2),max(pos.x+width,min.y+height);
        if(focus)ImGui::SetKeyboardFocusHere();
        const bool changed=edit_text(id,value,hint, min,max,false,flags);
        ImGui::SetCursorScreenPos(ImVec2(pos.x,pos.y+control_height+ImGui::GetStyle().ItemSpacing.y));return changed;
    }
    bool label_caption(unsigned side) {
        ImGui::PushID(static_cast<int>(side)+30000);
        const auto pos=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
        const float inputWidth=std::min(width-48,grid_column_width(page_width_?page_width_:width*2+8,ImGui::GetStyle().ItemSpacing.x));
        const std::string name=state_.chinese?"标签":"Label";const auto measured=assets_.measure(name);
        ImGui::Dummy(ImVec2(width,control_height));clipped(name,pos,ImVec2(pos.x+width-inputWidth-8,pos.y+control_height),ImVec2(pos.x,pos.y+(control_height-measured.y)/2));
        ImGui::SetCursorScreenPos(ImVec2(pos.x+width-inputWidth,pos.y));
        if(input_field("##caption",state_.labels.captions[side],tr(tips::caption), inputWidth))state_.config(true);
        const bool active=ImGui::IsItemActive();ImGui::PopID();return active;
    }
    bool value_slider(const char* id,const std::string& title,std::string_view hint,float& value,float minimum,float maximum,float reset_value,const char* format,float display_value,float input_scale=1) {
        ImGui::PushID(id);bool changed=false;
        char number[64]{};
        const auto heading=ImGui::GetCursorScreenPos();const float headingWidth=ImGui::GetContentRegionAvail().x;const auto titleSize=assets_.measure(title);
        ImGui::Dummy(ImVec2(headingWidth,control_height));
        const auto buttonPos=ImVec2(heading.x+headingWidth-control_height,heading.y);
        const auto conversion=std::string(format).find_first_of("fge");
        const auto numberFormat=std::string(format).substr(0,conversion+1);
        std::string unit=conversion==std::string::npos?"":std::string(format).substr(conversion+1);
        for(size_t found=unit.find("%%");found!=std::string::npos;found=unit.find("%%",found+1))unit.replace(found,2,"%");
        const float inputHeight=assets_.measure("0").y;
        const float numberRight=buttonPos.x-8-(unit.empty()?0:assets_.measure(unit).x),numberWidth=assets_.edit_advance("000000")+4;
        const float numberX=numberRight-numberWidth;
        clipped(title,heading,ImVec2(numberX-8,heading.y+control_height),ImVec2(heading.x,heading.y+(control_height-titleSize.y)/2));
        const ImVec2 inputMin(numberX,heading.y+(control_height-inputHeight)/2),inputMax(numberRight,inputMin.y+inputHeight);
        std::snprintf(number,sizeof(number),numberFormat.c_str(),static_cast<double>(display_value));
        std::string entered_text=number;const bool edited=edit_text("##value",entered_text,hint, inputMin,inputMax,true,ImGuiInputTextFlags_CharsScientific);
        char* end=nullptr;const float entered=std::strtof(entered_text.c_str(),&end);
        if(edited && end!=entered_text.c_str() && *end=='\0' && std::isfinite(entered) && input_scale!=0) {
            const auto next=std::clamp(value+(entered-display_value)/input_scale,minimum,maximum);changed|=next!=value;value=next;
        }
        const auto unitSize=assets_.measure(unit);clipped(unit,ImVec2(numberRight,heading.y),ImVec2(buttonPos.x-8,heading.y+control_height),ImVec2(numberRight,heading.y+(control_height-unitSize.y)/2));
        ImGui::SetCursorScreenPos(buttonPos);if(icon_button("reset",icon::refresh,tr(text::reset))){changed=value!=reset_value;value=reset_value;}
        // Deliberately no ItemSpacing here: the thumb's upper edge meets the
        // reset button's lower edge. All product sliders share this geometry.
        ImGui::SetCursorScreenPos(ImVec2(heading.x,heading.y+control_height));
        const auto pos=ImGui::GetCursorScreenPos();const auto width=ImGui::GetContentRegionAvail().x;constexpr float height=control_thumb_diameter;
        ImGui::InvisibleButton("slider",ImVec2(width,height));
        item_tooltip(hint);
        if(ImGui::IsItemActive()&&ImGui::IsMouseDown(ImGuiMouseButton_Left)){const auto next=minimum+std::clamp((ImGui::GetIO().MousePos.x-pos.x)/width,0.0F,1.0F)*(maximum-minimum);changed|=next!=value;value=next;}
        auto* draw=ImGui::GetWindowDrawList();const float center=pos.x+std::clamp((value-minimum)/(maximum-minimum),0.0F,1.0F)*width,y=pos.y+height/2;
        const bool highlight=ImGui::IsItemHovered()||ImGui::IsItemActive();
        const auto a=tint(lane_control_color(false,highlight)),b=tint(lane_control_color(true,highlight));
        const slider_thumb_geometry thumb(center,pos.x,width,height);
        constexpr float radius=slider_track_height/2;
        const ImVec2 track_min(pos.x,y-radius),track_max(pos.x+width,y+radius);
        draw->AddRectFilled(track_min,track_max,b,radius);
        draw->AddRect(track_min,track_max,tint(lane_control_border(true)),radius);
        if(value>minimum) {
            // The track stays continuous beneath the thumb; only its outer ends are rounded.
            draw->PushClipRect(ImVec2(pos.x-1,y-radius-1),ImVec2(value>=maximum?track_max.x+1:thumb.center_x(),y+radius+1),true);
            draw->AddRectFilled(track_min,track_max,a,radius);
            draw->AddRect(track_min,track_max,tint(lane_control_border(false)),radius);
            draw->PopClipRect();
        }
        draw_control_thumb(ImVec2(thumb.center_x(),y),thumb.width,highlight);
        ImGui::PopID();return changed;
    }
    bool value_slider(const char* id,const std::string& title,std::string_view hint,float& value,float minimum,float maximum,float reset_value,const char* format) {return value_slider(id,title,hint, value,minimum,maximum,reset_value,format,value);}
    bool position_control(const char* id,const std::string& title,std::string_view hint,float& value,float percentage,float input_scale=100) {return value_slider(id,title,hint, value,0,1,0.5F,"%.2f %%",percentage,input_scale);}
    bool wipe_control(const char* id,float& value){return position_control(id,tr(text::split),tr(tips::wipePosition), value,value*100);}
    bool crop_control(const char* id,display_mode mode,float aspect){const auto scale=crop_center_percentage(mode,1,aspect)-crop_center_percentage(mode,0,aspect);if(!position_control(id,tr(text::cropCenter),tr(tips::cropPosition), state_.crop_position,crop_center_percentage(mode,state_.crop_position,aspect),scale))return false;state_.crop_motion.set_position(state_.crop_position);state_.config(true);return true;}
    static void lower_foldout_border(ImDrawList* draw,ImVec2 min,ImVec2 max,float visible_top,float radius,ImU32 color) {
        // Use the header's rectangle tessellation and half-pixel alignment.
        // The caller clips only the top edge behind a closed header, or the
        // whole header overlap when drawing the expanded outline afterward.
        draw->PushClipRect(ImVec2(min.x-1,visible_top),ImVec2(max.x+1,max.y+1),true);
        draw->AddRect(min,max,color,radius,ImDrawFlags_RoundCornersBottom);
        draw->PopClipRect();
    }
    template<class Body> void foldout(const char* id,const std::string& name,std::string_view hint,bool& expanded,Body body) {
        constexpr float padding=12;constexpr foldout_geometry geometry{combo_height,padding};
        ImGui::PushID(id);const float width=ImGui::GetContentRegionAvail().x;
        const auto top=ImGui::GetCursorScreenPos();if(ImGui::InvisibleButton("expand",ImVec2(width,combo_height)))expanded=!expanded;
        item_tooltip(hint);
        auto* draw=ImGui::GetWindowDrawList();const auto corners=expanded?ImDrawFlags_RoundCornersTop:ImDrawFlags_RoundCornersAll;
        const auto border=tint(IM_COL32(134,154,178,100));const ImVec2 cue_top(top.x,top.y+geometry.cue_top());
        const float lower_border_top=top.y+geometry.outline_clip_top(expanded);
        if(!expanded)lower_foldout_border(draw,cue_top,ImVec2(top.x+width,top.y+geometry.closed_height()),lower_border_top,control_radius,border);
        draw->AddRectFilled(top,ImVec2(top.x+width,top.y+combo_height),tint(ImGui::IsItemHovered()?IM_COL32(65,78,97,220):IM_COL32(52,64,80,184)),control_radius,corners);
        draw->AddRect(top,ImVec2(top.x+width,top.y+combo_height),border,control_radius,corners);
        arrow(ImVec2(top.x+combo_height/2,top.y+combo_height/2),expanded?0:2);const auto measured=assets_.measure(name);clipped(name,ImVec2(top.x+combo_height,top.y),ImVec2(top.x+width,top.y+combo_height),ImVec2(top.x+combo_height,top.y+(combo_height-measured.y)/2));
        if(expanded) {
            ImGui::SetCursorScreenPos(ImVec2(top.x,top.y+combo_height));ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(padding,padding));ImGui::PushStyleColor(ImGuiCol_ChildBg,ImVec4(0,0,0,0));
            if(ImGui::BeginChild("body",ImVec2(width,0),ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoBackground))body();
            ImGui::EndChild();const auto end=ImGui::GetItemRectMax();draw=ImGui::GetWindowDrawList();
            lower_foldout_border(draw,cue_top,end,lower_border_top,control_radius,border);ImGui::PopStyleColor();ImGui::PopStyleVar();
        } else {ImGui::SetCursorScreenPos(ImVec2(top.x,top.y+combo_height));ImGui::Dummy(ImVec2(width,padding));}
        ImGui::PopID();
    }
    template<class Body> void foldout(const char* id,const std::string& name,std::string_view hint,Body body) {
        auto* storage=ImGui::GetStateStorage();const auto key=ImGui::GetID(id);
        bool expanded=storage->GetInt(key)!=0;foldout(id,name,hint, expanded,body);storage->SetInt(key,expanded);
    }
    template<class Body> void page_modal(bool waiting,Body body) {
        page_waiting_|=waiting;
        {const auto unavailable=disabled(waiting,tr(tips::contentUpdating));body();}
        if(!waiting)return;
        auto* draw=ImGui::GetWindowDrawList();const auto min=draw->GetClipRectMin(),max=draw->GetClipRectMax();
        if(max.x<=min.x||max.y<=min.y)return;
        draw->AddRectFilled(min,max,tint(IM_COL32(0,0,0,100)));
        const ImVec2 center((min.x+max.x)/2,(min.y+max.y)/2);
        const float angle=static_cast<float>(std::fmod(ImGui::GetTime(),1.0)*2*pi);
        draw->PathArcTo(center,12,angle,angle+1.5F*pi,24);
        draw->PathStroke(tint(IM_COL32(242,244,248,255)),ImDrawFlags_None,2);
    }
    template<class Body> void scrollable(const char* id,float height,std::string_view hint,float& request,Body body,bool fixed_height=false) {
        const auto pos=ImGui::GetCursorScreenPos();const float available=ImGui::GetContentRegionAvail().x;
        const float right_margin=ImGui::GetWindowPos().x+ImGui::GetWindowSize().x-pos.x-available;
        // Root padding already fits the outside track; narrower nested
        // foldouts reserve only the missing width instead of clipping it.
        const float width=std::max(1.0F,available-scrollbar_content_reserve(right_margin));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0,fixed_height?height:0),ImVec2(FLT_MAX,height));
        if(request>=0){ImGui::SetNextWindowScroll(ImVec2(-1,request));request=-1;}
        if(ImGui::BeginChild(id,ImVec2(width,fixed_height?height:0),fixed_height?ImGuiChildFlags_None:ImGuiChildFlags_AutoResizeY,ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse))body();
        const bool hovered=ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows|ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        const float position=ImGui::GetScrollY(),range=ImGui::GetScrollMaxY();
        ImGui::EndChild();const auto min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
        page_scrollbar(min,max,position,range,request,hint);
        wheel_scroll(position,range,max.y-min.y,hovered,request);
    }
    bool plugin_keyboard_input(lane_keyboard_target& target) {
        bool changed=false;
        field("plugin-keyboard",state_.chinese?"插件键盘输入":"Plugin keyboard input",state_.chinese?"仅影响插件键盘输入。按键全部松开后切换目标；下次启动游戏恢复两路。":
            "Only affects plugin keyboard input. Release all keys to change the target. Resets to both on the next game launch.", [&]{
            const char* en[]={"Send to both A and B","Send to A only","Send to B only"};const char* zh[]={"同时向 A、B 发送","只向 A 发送","只向 B 发送"};
            const auto names=state_.chinese?zh:en;
            combo("target",names[static_cast<unsigned>(target)],tr(tips::keyboardTarget), [&]{for(unsigned i=0;i<3;++i){ImGui::PushID(static_cast<int>(i));if(choice("value",names[i],tr(tips::keyboardTarget), static_cast<unsigned>(target)==i)){target=static_cast<lane_keyboard_target>(i);changed=true;ImGui::CloseCurrentPopup();}ImGui::PopID();}});
        });
        return changed;
    }
    template<class Available> bool layouts(layout_preferences& list,layout& current,Available available) {
        section(tr(text::layout));
        ImGui::PushID(&list);bool changed=false;unsigned slot=0;
        const float button_width=layout_button_width(),normal_gap=ImGui::GetStyle().ItemSpacing.y,row_gap=2*ImGui::GetStyle().CellPadding.y;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(ImGui::GetStyle().ItemSpacing.x,row_gap));
        for(unsigned i=0;i<list.count;++i){const auto value=list.order[i];if(!list.cycle[static_cast<unsigned>(value)])continue;if(slot%3)ImGui::SameLine();ImGui::PushID(static_cast<int>(value));{const auto unavailable=disabled(!available(value),tr(tips::audienceLayoutOnly));if(button("quick",layout_name(state_,value),tr(tips::layoutDescription(value)), ImVec2(button_width,control_height),current==value,false,current!=value)){current=value;changed=true;}}ImGui::PopID();++slot;}
        ImGui::PopStyleVar();if(slot)ImGui::SetCursorPosY(ImGui::GetCursorPosY()+normal_gap-row_gap);
        foldout("layout-settings",tr(text::editLayouts),tr(tips::layoutSettings), list.expanded,[&] {
            auto* draw=ImGui::GetWindowDrawList();
            constexpr switch_geometry sort(control_height);constexpr float half=sort.width/2;
            int moveRow=-1,moveDirection=0;
                const float tableWidth=ImGui::GetContentRegionAvail().x;
                if(ImGui::BeginTable("layouts",4,ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("order",ImGuiTableColumnFlags_WidthFixed,sort.width);ImGui::TableSetupColumn("layout",ImGuiTableColumnFlags_WidthStretch);ImGui::TableSetupColumn("cycle",ImGuiTableColumnFlags_WidthFixed,64);ImGui::TableSetupColumn("direct",ImGuiTableColumnFlags_WidthFixed,126);
                    ImGui::TableNextRow();for(const auto title:{text::order,text::layout,text::inCycle,text::direct}){ImGui::TableNextColumn();centered_label(tr(title));}
                    table_heading_rule(tableWidth);
                    for(unsigned i=0;i<list.count;++i){const auto value=list.order[i];ImGui::PushID(static_cast<int>(value));ImGui::TableNextRow();ImGui::TableNextColumn();center_control(sort.width);const auto sortPos=ImGui::GetCursorScreenPos();
                        for(unsigned part=0;part<2;++part){if(part)ImGui::SameLine(0,0);const auto pos=ImGui::GetCursorScreenPos();const auto unavailable=disabled(part?i+1==list.count:i==0,tr(part?tips::lastLayout:tips::firstLayout));const bool hit=ImGui::InvisibleButton(part?"down":"up",ImVec2(half,control_height));item_tooltip(tr(part?tips::moveDown:tips::moveUp));draw=ImGui::GetWindowDrawList();draw->AddRectFilled(pos,ImVec2(pos.x+half,pos.y+control_height),tint(ImGui::IsItemHovered()?IM_COL32(65,78,97,220):IM_COL32(52,64,80,150)),control_height/2,part?ImDrawFlags_RoundCornersRight:ImDrawFlags_RoundCornersLeft);arrow(ImVec2(pos.x+half/2,pos.y+control_height/2),part?0:1);if(hit){moveRow=static_cast<int>(i);moveDirection=part?1:-1;}}
                        draw->AddRect(sortPos,ImVec2(sortPos.x+sort.width,sortPos.y+control_height),tint(control_border()),control_height/2);draw->AddLine(ImVec2(sortPos.x+half,sortPos.y),ImVec2(sortPos.x+half,sortPos.y+control_height),tint(IM_COL32(141,158,182,70)));
                        ImGui::TableNextColumn();{const auto unavailable=disabled(!available(value),tr(tips::audienceLayoutOnly));if(button("select",layout_name(state_,value),tr(tips::layoutDescription(value)), ImVec2(0,control_height),current==value,false,current!=value)){current=value;changed=true;}}ImGui::TableNextColumn();center_control(sort.width);if(checkbox("cycle","",tr(tips::inCycle), list.cycle[static_cast<unsigned>(value)]))state_.config(true);ImGui::TableNextColumn();key("key",list.direct[static_cast<unsigned>(value)], tr(tips::assignKey));ImGui::PopID();}
                    ImGui::EndTable();
                }
                if(moveRow>=0){list.move(static_cast<unsigned>(moveRow),moveDirection);state_.config(true);}
                field("cycle-key-row",tr(text::cycleKey),tr(tips::cycleKey), [&]{key("cycle-key",list.cycle_key, tr(tips::assignKey));});
                if(button("save-layout-shortcuts",state_.chinese?"保存快捷键为默认":"Save shortcuts as default", tr(tips::saveLayoutKeys)))
                    state_.defaults_request=&list==&state_.compare?installation::preference_defaults::compare_shortcuts:installation::preference_defaults::output_shortcuts;
        });
        ImGui::PopID();return changed;
    }
    template<class Body> void draw(bool& visible,bool& enabled,Body body,const std::function<void()>& observe={}) {
        tooltip_pending_=false;explicit_tooltip_=false;state_.link_hand_requested=false;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(18,18));ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,window_radius);ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(8,14));ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,control_height/2);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(10,4));ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding,control_height/2);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,1);ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize,1);
        ImGui::PushStyleColor(ImGuiCol_WindowBg,panel_background());ImGui::PushStyleColor(ImGuiCol_Border,panel_border());ImGui::PushStyleColor(ImGuiCol_FrameBg,ImVec4(0.20F,0.25F,0.31F,0.72F));
        for(const auto color:{ImGuiCol_FrameBgHovered,ImGuiCol_FrameBgActive})ImGui::PushStyleColor(color,ImGui::ColorConvertU32ToFloat4(control_background(true)));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,ImVec4(0,0,0,0.9F));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,ImGui::ColorConvertU32ToFloat4(scrollbar_grab(false)));
        for(const auto color:{ImGuiCol_ScrollbarGrabHovered,ImGuiCol_ScrollbarGrabActive})ImGui::PushStyleColor(color,ImGui::ColorConvertU32ToFloat4(scrollbar_grab(true)));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg,modal_backdrop(ImGui::GetStyleColorVec4(ImGuiCol_ModalWindowDimBg)));
        for(const auto color:{ImGuiCol_Button,ImGuiCol_Header})ImGui::PushStyleColor(color,ImVec4(0.20F,0.25F,0.31F,0.90F));
        for(const auto color:{ImGuiCol_ButtonHovered,ImGuiCol_HeaderHovered})ImGui::PushStyleColor(color,ImVec4(0.25F,0.36F,0.43F,0.96F));
        for(const auto color:{ImGuiCol_ButtonActive,ImGuiCol_HeaderActive})ImGui::PushStyleColor(color,ImVec4(0.18F,0.54F,0.62F,0.96F));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab,ImVec4(0.45F,0.81F,0.94F,1));ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,ImVec4(0.80F,0.65F,0.96F,1));
        const float maximumHeight=std::max(240.0F,ImGui::GetIO().DisplaySize.y-80);
        ImGui::SetNextWindowSize(ImVec2(620,0),ImGuiCond_FirstUseEver);ImGui::SetNextWindowSizeConstraints(ImVec2(620,0),ImVec2(620,maximumHeight));
        if(ImGui::Begin("Twinmeleon###TwmnUnified",&visible,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)) {
            state_.panel_input.begin(ImGui::GetIO().Ctx->CurrentWindow);
            if(ImGui::IsWindowAppearing())state_.framerate.reset();
            constexpr float inline_gap=8;
            const auto pos=ImGui::GetCursorScreenPos();const auto width=ImGui::GetContentRegionAvail().x;assets_.logo(ImVec2(pos.x-3,pos.y));
            assets_.wordmark(ImVec2(pos.x+51,pos.y),state_.chinese);
            if(state_.product_version.empty()){
                const auto version=build_identity::version_text(installation::runtime_root());
                state_.product_version=version=="Version unavailable"?(state_.chinese?"版本信息不可用":"Version unavailable"):"v"+version;
            }
            const float hintRight=pos.x+width-control_height-12;
            const float versionY=pos.y-ImGui::GetStyle().WindowPadding.y;
            const auto versionColor=tint(IM_COL32(170,181,196,255));
            assets_.draw(state_.product_version,ImVec2(pos.x+51,versionY),versionColor,14);
            const auto versionSize=assets_.measure(state_.product_version,14);
            assets_.draw(state_.runtime_information,ImVec2(pos.x+51+versionSize.x,versionY),versionColor,14);
            std::string hint=tr(text::panelHint);if(const auto token=hint.find("{key}");token!=std::string::npos)hint.replace(token,5,key_name(state_,state_.panel_key));
            const auto hintSize=assets_.measure(hint,14);
            clipped(hint,ImVec2(pos.x+220,pos.y),ImVec2(hintRight,pos.y+control_height),ImVec2(std::max(pos.x+220,hintRight-hintSize.x),pos.y+(control_height-hintSize.y)/2),IM_COL32(170,181,196,255),14);
            ImGui::SetCursorScreenPos(ImVec2(pos.x+width-control_height,pos.y));if(icon_button("close",icon::close,tr(tips::closePanel)))visible=false;
            const auto enableLabel=tr(text::enable);const auto enableSize=assets_.measure(enableLabel,16);
            const ImVec2 enablePos(pos.x+51,pos.y+32);
            ImGui::SetCursorScreenPos(enablePos);checkbox("enable",enableLabel,tr(tips::enable), enabled);
            char fps[32]="-- fps";
            const double framerate=state_.framerate.sample(ImGui::GetFrameCount(),ImGui::GetTime());
            if(framerate>0)std::snprintf(fps,sizeof(fps),"%.0f fps",framerate);
            const auto fpsSize=assets_.measure(fps,14);
            assets_.draw(fps,ImVec2(ImGui::GetItemRectMax().x+inline_gap,enablePos.y+(control_height+enableSize.y)/2-fpsSize.y),tint(IM_COL32(170,181,196,255)),14);
            state_.community.header(*this,pos,width);
            ImGui::SetCursorScreenPos(ImVec2(pos.x,pos.y+64));ImGui::Separator();
            constexpr text::translated_text tabs[]{text::compare,text::plugins,text::output,text::settings};const auto tabWidth=(ImGui::GetContentRegionAvail().x-24)/4;
            constexpr text::translated_text tabHints[]{tips::compareTab,tips::pluginsTab,tips::outputTab,tips::settingsTab};
            for(unsigned i=0;i<4;++i) {
                if(i)ImGui::SameLine();ImGui::PushID(static_cast<int>(i));const auto tpos=ImGui::GetCursorScreenPos();
                if(ImGui::InvisibleButton("tab",ImVec2(tabWidth,control_height))){state_.selected=static_cast<page>(i);state_.config(true);}
                item_tooltip(tr(tabHints[i]));
                auto* draw=ImGui::GetWindowDrawList();
                if(ImGui::IsItemHovered())draw->AddRectFilled(tpos,ImVec2(tpos.x+tabWidth,tpos.y+control_height),tint(IM_COL32(65,78,97,220)));
                const auto ts=assets_.measure(tr(tabs[i]),16,true);
                assets_.draw(tr(tabs[i]),ImVec2(tpos.x+(tabWidth-ts.x)/2,tpos.y+(control_height-ts.y)/2),tint(i==static_cast<unsigned>(state_.selected)?IM_COL32(242,244,248,255):IM_COL32(170,181,196,255)),16,true);
                if(i==static_cast<unsigned>(state_.selected)) {
                    draw->AddRectFilled(ImVec2(tpos.x,tpos.y+26),ImVec2(tpos.x+tabWidth/2,tpos.y+29),lane_accent_color(false),1.5F);
                    draw->AddRectFilled(ImVec2(tpos.x+tabWidth/2,tpos.y+26),ImVec2(tpos.x+tabWidth,tpos.y+29),lane_accent_color(true),1.5F);
                }
                ImGui::PopID();
            }
            const float bodyHeight=std::max(1.0F,maximumHeight-ImGui::GetCursorPosY()-ImGui::GetStyle().WindowPadding.y-ImGui::GetStyle().ItemSpacing.y);
            ImGui::PushID(static_cast<int>(state_.selected));
            scrollable("page-content",bodyHeight,tr(tips::scroll), state_.scroll_request[static_cast<unsigned>(state_.selected)],[&]{page_width_=ImGui::GetContentRegionAvail().x;body(state_.selected,*this);});ImGui::PopID();
            state_.community.draw(*this,assets_);
            finish_tooltips();
            state_.panel_input.complete();
            if(observe)observe();
        }
        if(!visible)state_.panel_input.reset();
        ImGui::End();ImGui::PopStyleColor(18);ImGui::PopStyleVar(8);
    }
};
}
