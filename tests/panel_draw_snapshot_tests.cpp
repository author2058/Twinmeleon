#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../third_party/reshade/include/reshade.hpp"
#include "../src/ui/panel_draw_snapshot.hpp"
#include "../src/ui/native_ui_overlay.hpp"
#include "../tools/dual-nr/input-probe/native_ui_badge_pixels.hpp"
#include <iostream>
#include <stdexcept>
#include "../src/ui/unified_panel.hpp"

void Require(bool condition,const char* message) {if(!condition)throw std::runtime_error(message);}
void SystemFontBadges() {
    const auto a=input_probe::BadgePixels(0,false,true),b=input_probe::BadgePixels(1,false,true);
    Require(a!=b,"Native panel A/B badges have identical glyphs");
    for(unsigned lane=0;lane<2;++lane) {
        const auto neutral=input_probe::BadgePixels(lane,false,true);
        const auto straight=input_probe::BadgePixels(lane,false,false);
        const auto premultiplied=input_probe::BadgePixels(lane,true,false);
        unsigned visible=0,antialiased=0;
        bool white=false,outline=false;
        for(unsigned y=0;y<input_probe::badge_height;++y)for(unsigned x=0;x<input_probe::badge_width;++x) {
            const auto i=(y*input_probe::badge_width+x)*4;
            const auto alpha=neutral[i+3];
            visible+=alpha!=0;antialiased+=alpha!=0 && alpha!=255;
            if(!x || !y || x+1==input_probe::badge_width || y+1==input_probe::badge_height)
                Require(alpha==0,"System-font badge or its outline was clipped by the texture edge");
            Require(straight[i+3]==(alpha*77+127)/255 && premultiplied[i+3]==straight[i+3],
                "Native panel badge changed default opacity or alpha convention");
            for(unsigned channel=0;channel<3;++channel) {
                Require(neutral[i+channel]==neutral[i],"Neutral badge has font color fringes");
                Require(premultiplied[i+channel]==straight[i+channel]*straight[i+3]/255,
                    "Native panel badge premultiplication differs from its coverage");
            }
            white|=alpha==255 && neutral[i]==255;
            outline|=alpha==255 && neutral[i]==12;
        }
        Require(visible && antialiased && white && outline,"Native panel badge lost smooth glyph coverage or its dark outline");
    }
}
void PanelShortcutNotifications() {
    static unsigned notifications=0,key=0,modifiers=0;
    notifications=0;
    twinmeleon::ui::panel_state state;
    state.panel_shortcut_changed=[](unsigned next_key,unsigned next_modifiers){++notifications;key=next_key;modifiers=next_modifiers;};
    state.notify_panel_shortcut();
    Require(notifications==1 && key==VK_F7 && modifiers==0,"Initial panel shortcut was not published");
    state.notify_panel_shortcut();state.chinese=!state.chinese;state.notify_panel_shortcut();
    Require(notifications==1,"Unchanged shortcut or unrelated settings republished the input binding");
    state.panel_key={VK_F8,1};state.notify_panel_shortcut();
    Require(notifications==2 && key==VK_F8 && modifiers==1,"Changed panel key and modifiers were not published");
    state.panel_key={};state.notify_panel_shortcut();
    Require(notifications==3 && key==0 && modifiers==0,"Clearing the panel shortcut was not published");
    state.notify_panel_shortcut();
    Require(notifications==3,"Cleared shortcut was repeatedly republished");
}
void PanelRuntimeInformation() {
    twinmeleon::ui::panel_state state;
    state.chinese=false;
    state.set_runtime_information("Dx11",false);
    Require(state.runtime_information==" | Dx11 | NGX not detected","Header API or inactive NGX text differs from its format");
    Require(std::string("v0.4.0")+state.runtime_information=="v0.4.0 | Dx11 | NGX not detected","Header status does not join the version with spaced separators");
    const auto* cached=state.runtime_information.data();state.set_runtime_information("Dx11",false);
    Require(state.runtime_information.data()==cached,"Unchanged header status discarded its reusable text");
    state.set_runtime_information("Dx12",true);
    Require(state.runtime_information==" | Dx12 | NGX running","Header did not switch to running NGX");
    state.set_runtime_information("OpenGL",false);
    Require(state.runtime_information==" | OpenGL | NGX not detected","Header did not update its API and clear NGX activity");
    state.set_runtime_information("Vulkan",true);
    Require(state.runtime_information==" | Vulkan | NGX running","Header did not retain the Vulkan API label");
    state.chinese=true;state.set_runtime_information("Vulkan",true);
    Require(state.runtime_information==" | Vulkan | NGX 正在运行","Header did not translate unchanged running status after switching language");
    state.set_runtime_information("Dx11",false);
    Require(state.runtime_information==" | Dx11 | NGX 未检测到","Header did not translate inactive NGX status");
    state.chinese=false;state.set_runtime_information("Dx11",false);
    Require(state.runtime_information==" | Dx11 | NGX not detected","Header did not restore English after switching language");
}
void CheckIndices(const ImDrawList& draw) {
    for(const auto& command:draw.CmdBuffer) {
        Require(command.IdxOffset+command.ElemCount<=static_cast<unsigned>(draw.IdxBuffer.Size),"Command index range escaped its buffer");
        for(unsigned i=0;i<command.ElemCount;++i)
            Require(command.VtxOffset+draw.IdxBuffer[command.IdxOffset+i]<static_cast<unsigned>(draw.VtxBuffer.Size),"Rebased vertex index escaped its buffer");
    }
}
template<class Panel> void RequireTooltipArguments() {
    static_assert(!requires(Panel& ui){ui.button("id","Button");});
    static_assert(!requires(Panel& ui,bool& value){ui.checkbox("id","Switch",value);});
    static_assert(!requires(Panel& ui){ui.combo("id","Value",[]{});});
    static_assert(!requires(Panel& ui){ui.choice("id","Option",false);});
    static_assert(!requires(Panel& ui){ui.field("id","Field",[]{});});
    static_assert(!requires(Panel& ui){ui.foldout("id","Group",[]{});});
    static_assert(!requires(Panel& ui,float& value){ui.value_slider("id","Slider",value,0,1,0,"%.1f");});
    static_assert(!requires(Panel& ui,std::string& value){ui.input_field("id",value,100);});
    static_assert(!requires(Panel& ui){ui.list_row("id","Name",100);});
    static_assert(!requires(Panel& ui,float* value){ui.color("id",value);});
    static_assert(!requires(Panel& ui,twinmeleon::ui::key_binding& value){ui.key("id",value);});
    static_assert(!requires(Panel& ui,float& value){ui.scrollable("id",100,value,[]{});});
    static_assert(!requires(Panel& ui,bool& value){ui.font_style_button("id",value,true);});
}
static void run_control_tooltip_tests() {
    using namespace twinmeleon::ui;
    RequireTooltipArguments<panel_widgets>();
    auto* previous=ImGui::GetCurrentContext();ImGui::CreateContext();auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.DisplaySize={800,600};io.DeltaTime=1.0F/60;
    unsigned char* pixels=nullptr;int width=0,height=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);io.Fonts->SetTexID(1);
    panel_state state;panel_assets assets;
    bool activated=false;
    const auto frame=[&](bool hovered,bool existing,bool disabled=false,const char* reason=nullptr,bool nested=false) {
        io.AddMousePosEvent(hovered?80.0F:700.0F,hovered?80.0F:500.0F);
        ImGui::NewFrame();ImGui::SetNextWindowPos({40,40});ImGui::SetNextWindowSize({400,200});
        ImGui::Begin("Tooltip contract",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize);
        panel_widgets ui(state,assets,nullptr);ImGui::SetCursorScreenPos({60,60});
        const auto control=[&]{activated|=ImGui::Button("Control",{140,28});ui.item_tooltip("Describes this control");};
        if(reason) {
            const auto unavailable=ui.disabled(disabled,reason);
            if(nested){const auto busy=ui.disabled(true,"Another operation is running");control();}
            else control();
        } else {ImGui::BeginDisabled(disabled);control();ImGui::EndDisabled();}
        if(existing) {
            ImGui::SetTooltip("Existing native tooltip");
            const auto* native=io.Ctx->TooltipPreviousWindow;const auto vertices=native->DrawList->VtxBuffer.Size;
            ui.finish_tooltips();
            Require(native==io.Ctx->TooltipPreviousWindow && native->DrawList->VtxBuffer.Size==vertices,
                "A supplied control hint changed an existing native tooltip");
        } else if(!hovered)ui.finish_tooltips();
        ImGui::End();ImGui::Render();
    };
    frame(true,false);frame(true,false);
    Require(state.control_tooltip_text=="Describes this control","Hovered control did not provide its required hint");
    const auto* cached=state.control_tooltip_text.data();frame(true,false);
    Require(state.control_tooltip_text.data()==cached,"Unchanged tooltip text discarded its reusable storage");
    frame(true,true);frame(false,false);
    state.control_tooltip_text.clear();frame(true,false,true);frame(true,false,true);
    Require(state.control_tooltip_text=="Describes this control","Disabled control lost its hover tooltip");
    const auto reason=tips::gamePostEffectsHint(true,false,false,false,false);
    frame(true,false,true,reason.en,true);
    Require(state.control_tooltip_text==reason.en,"Nested disabled controls hid the actual blocking reason");
    frame(true,false,false,reason.en,true);
    Require(state.control_tooltip_text=="Another operation is running","Inactive outer scope hid the inner blocking reason");
    frame(true,false,true,reason.zh);
    Require(state.control_tooltip_text==reason.zh,"Disabled control lost its Chinese explanation");
    activated=false;io.AddMouseButtonEvent(0,true);frame(true,false,true,reason.en);
    io.AddMouseButtonEvent(0,false);frame(true,false,true,reason.en);
    Require(!activated,"Showing a disabled tooltip enabled the control");
    frame(true,false);
    Require(state.control_tooltip_text=="Describes this control","Disabled explanation leaked into an enabled control");
    ImGui::DestroyContext();ImGui::SetCurrentContext(previous);
}
static void run_nested_panel_scroll_tests() {
    using namespace twinmeleon::ui;
    auto* previous=ImGui::GetCurrentContext();ImGui::CreateContext();auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.DisplaySize={800,600};io.DeltaTime=1.0F/60;
    unsigned char* pixels=nullptr;int width=0,height=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);io.Fonts->SetTexID(1);
    panel_state state;panel_assets assets;
    ImGuiWindow* outer=nullptr;ImGuiWindow* inner=nullptr;
    float outer_request=-1,inner_request=-1;bool disabled=false,modal_layout_preserved=false;
    const auto require=[](bool condition,const char* message){if(!condition)throw std::runtime_error(message);};
    const auto frame=[&](float wheel=0,bool waiting=false,bool over_bar=false) {
        if(inner) {
            const float x=over_bar?inner->Pos.x+inner->Size.x+scrollbar_track_gap+2:inner->Pos.x+12;
            const float y=std::max(inner->Pos.y,outer->ClipRect.Min.y)+12;
            io.AddMousePosEvent(x,y);
        }
        if(wheel)io.AddMouseWheelEvent(0,wheel);
        ImGui::NewFrame();ImGui::SetNextWindowPos({40,40});ImGui::SetNextWindowSize({500,360});
        ImGui::Begin("Scroll test",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoScrollWithMouse);
        panel_widgets ui(state,assets,nullptr);
        ui.scrollable("outer",200,ui.tr(twinmeleon::ui::tips::scroll), outer_request,[&]{
            outer=io.Ctx->CurrentWindow;
            ImVec2 after_body{};
            ui.page_modal(waiting,[&]{
                disabled=(io.Ctx->CurrentItemFlags&ImGuiItemFlags_Disabled)!=0;
                ImGui::Dummy({1,80});
                ui.scrollable("inner",80,ui.tr(twinmeleon::ui::tips::scroll), inner_request,[&]{inner=io.Ctx->CurrentWindow;ImGui::Dummy({1,400});},true);
                ImGui::Dummy({1,600});after_body=ImGui::GetCursorScreenPos();
            });
            const auto after_modal=ImGui::GetCursorScreenPos();
            modal_layout_preserved=after_modal.x==after_body.x&&after_modal.y==after_body.y;
        },true);
        ImGui::End();ImGui::Render();
    };
    frame();frame();
    const auto prepare=[&](float position) {outer_request=20;inner_request=position;frame();frame();};
    prepare(80);const float middle=inner->Scroll.y,outer_start=outer->Scroll.y;
    frame(-1);frame();
    require(inner->Scroll.y>middle&&outer->Scroll.y==outer_start,"Nested wheel scrolled the parent before the child reached its boundary");
    prepare(inner->ScrollMax.y);const float bottom=inner->Scroll.y;
    frame(-1);frame();
    require(inner->Scroll.y==bottom&&outer->Scroll.y>20,"Bottom-bound child did not pass the wheel to the parent");
    prepare(0);frame(1);frame();
    require(inner->Scroll.y==0&&outer->Scroll.y<20,"Top-bound child did not pass the wheel to the parent");
    prepare(inner->ScrollMax.y);frame(0,false,true);frame(-1,false,true);frame();
    require(outer->Scroll.y>20,"Nested scrollbar boundary did not pass the wheel to the parent");
    prepare(80);frame(-1,true);frame(0,true);
    require(disabled&&modal_layout_preserved,"Page modal did not disable its body or changed its layout");
    require(inner->Scroll.y==80&&outer->Scroll.y==20,"Waiting page still accepted wheel input");
    frame(-1);frame();
    require(!disabled&&inner->Scroll.y>80,"Finished page modal retained its input block");
    ImGui::DestroyContext();ImGui::SetCurrentContext(previous);
}
void NaturalDragStart(bool control_first,bool cached_press,int cached_count=1) {
    ImGui::CreateContext();auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.LogFilename=nullptr;io.DisplaySize={800,600};io.DeltaTime=1.0F/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasVtxOffset;
    unsigned char* pixels=nullptr;int width=0,height=0;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);io.Fonts->SetTexID(1);
    twinmeleon::ui::panel_draw_snapshot snapshot;twinmeleon::ui::panel_input_lifecycle input;ImGuiWindow* panel=nullptr;int activations=0;
    auto frame=[&](bool cached,bool down,ImVec2 pointer) {
        io.AddMousePosEvent(pointer.x,pointer.y);io.AddMouseButtonEvent(0,down);ImGui::NewFrame();
        if(cached)snapshot.replay(*ImGui::GetForegroundDrawList(),input);
        else {
            ImGui::SetNextWindowPos({100,100},ImGuiCond_Once);ImGui::SetNextWindowSize({300,200},ImGuiCond_Once);
            ImGui::Begin("Natural drag###NaturalSnapshot",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize);
            panel=io.Ctx->CurrentWindow;snapshot.set_root(panel);input.begin(panel);
            ImGui::SetCursorScreenPos({panel->Pos.x+20,panel->Pos.y+60});if(ImGui::Button("Control",{100,25}))++activations;
            input.complete();ImGui::End();snapshot.capture(true);
        }
        ImGui::Render();
    };
    frame(false,false,{150,170});frame(false,false,{150,170});
    frame(false,true,{150,170});frame(true,false,{150,170});frame(false,false,{150,170});frame(false,false,{150,170});
    Require(activations==1,"A control released during cached frames was lost or activated twice");
    if(control_first){frame(false,true,{150,170});Require(io.Ctx->ActiveId!=0,"Control press did not establish the counterexample");}
    for(int i=0;i<cached_count;++i)frame(true,false,{150,170});
    frame(cached_press,true,{150,110});
    std::cout<<"natural-drag control="<<control_first<<" cached="<<cached_press<<" appearing="<<panel->Appearing<<" active="<<io.Ctx->ActiveId<<" moving="<<(io.Ctx->MovingWindow!=nullptr)<<" clicked="<<io.MouseClicked[0]<<'\n';
    Require(io.Ctx->MovingWindow==panel,"First title press after a cached frame did not start dragging");
    frame(true,true,{180,110});Require(panel->Pos.x==130,"Cached drag did not move the panel");
    Require(input.mouse_owned && input.drag_owned,"Cached drag lost the shared input owner");
    frame(true,false,{180,110});Require(io.Ctx->MovingWindow==nullptr,"Cached drag did not release");
    frame(true,false,{700,500});Require(!input.mouse_owned && !input.drag_owned,"Released cached panel still owned outside input");
    ImGui::DestroyContext();
}
void Run() {
    ImGui::CreateContext();auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.DisplaySize={800,600};io.DeltaTime=1.0F/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasVtxOffset;
    unsigned char* pixels=nullptr;int width=0,height=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);io.Fonts->SetTexID(1);
    twinmeleon::ui::panel_draw_snapshot snapshot;twinmeleon::ui::panel_input_lifecycle input;
    // Dear ImGui gives a newly opened popup one layout frame before drawing it.
    for(int frame=0;frame<2;++frame) {
    ImGui::NewFrame();ImGui::SetNextWindowSize({600,500});
    ImGui::Begin("Twinmeleon###TwmnUnified");
    ImGui::TextUnformatted("Owned panel");
    ImGui::GetWindowDrawList()->AddRectFilled({50,50},{60,60},0xff13579b);
    ImGui::BeginChild("body",{400,300});
    snapshot.set_root(io.Ctx->CurrentWindow);
    input.begin(io.Ctx->CurrentWindow);
    auto* child=ImGui::GetWindowDrawList();
    for(int i=0;i<17000;++i)child->AddRectFilled({100,100},{110,110},0xff123456);
    ImGui::OpenPopup("owned-popup");
    ImGui::SetNextWindowSize({200,100});
    if(ImGui::BeginPopup("owned-popup")) {
        ImGui::TextUnformatted("Owned popup");
        ImGui::GetWindowDrawList()->AddRectFilled({200,100},{210,110},0xff102030);
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::End();
    ImGui::Begin("Unrelated add-on",nullptr,ImGuiWindowFlags_NoFocusOnAppearing);ImGui::GetWindowDrawList()->AddRectFilled({10,10},{20,20},0xff776655);ImGui::End();
    if(frame==0)ImGui::Render();
    }
    snapshot.capture(true);ImGui::Render();
    ImGui::NewFrame();auto* replay=ImGui::GetForegroundDrawList();
    replay->AddRectFilled({0,0},{1,1},0xffabcdef);const int prefix=replay->VtxBuffer.Size;
    snapshot.replay(*replay,input);const int cached=replay->VtxBuffer.Size-prefix;
    Require(cached>68000,"Owned child geometry was not preserved");
    bool popup_preserved=false,root_preserved=false;
    for(int i=prefix;i<replay->VtxBuffer.Size;++i) {
        Require(replay->VtxBuffer[i].col!=0xff776655,"Unrelated window was captured");
        popup_preserved|=replay->VtxBuffer[i].col==0xff102030;
        root_preserved|=replay->VtxBuffer[i].col==0xff13579b;
    }
    Require(root_preserved,"Owned outer panel was not preserved");
    Require(popup_preserved,"Owned popup was not preserved");
    replay->AddRectFilled({2,2},{3,3},0xffaabbcc);CheckIndices(*replay);ImGui::Render();
    ImGui::NewFrame();replay=ImGui::GetForegroundDrawList();snapshot.replay(*replay,input);
    Require(replay->VtxBuffer.Size==cached,"Repeated replay changed the cached geometry");CheckIndices(*replay);
    ImGui::Render();snapshot.capture(false);
    ImGui::NewFrame();replay=ImGui::GetForegroundDrawList();snapshot.replay(*replay,input);
    Require(replay->VtxBuffer.empty(),"Hidden panel retained old geometry");ImGui::Render();
    io.MousePos={150,110};io.MouseDown[0]=true;
    ImGui::NewFrame();ImGui::SetNextWindowPos({100,100});ImGui::SetNextWindowSize({300,200});
    ImGui::Begin("Drag panel###DragSnapshot");
    auto* moving=io.Ctx->CurrentWindow;
    snapshot.set_root(moving);input.begin(moving);ImGui::StartMouseMovingWindow(moving);
    ImGui::TextUnformatted("Drag remains owned during generated frames");ImGui::End();
    snapshot.capture(true);ImGui::Render();
    for(int frame=0;frame<4;++frame) {
        io.MousePos.x+=10;ImGui::NewFrame();
        Require(io.Ctx->MovingWindow==moving,"Cached generated frames cancelled the panel drag");
        auto* cached_draw=ImGui::GetForegroundDrawList();
        snapshot.replay(*cached_draw,input);ImGui::Render();
        Require(ImGui::GetDrawData()->TotalVtxCount==cached_draw->VtxBuffer.Size,
            "Cached panel was drawn again through its live window");
    }
    io.MouseDown[0]=false;ImGui::NewFrame();snapshot.replay(*ImGui::GetForegroundDrawList(),input);
    Require(io.Ctx->MovingWindow==nullptr,"Cached panel retained a drag after mouse release");ImGui::Render();
    twinmeleon::ui::native_ui_overlay native;
    native.add(1,{0,0},{1,1});native.add(2,{0,0},{1,1});native.add(3,{0.8F,0.1F},{0.9F,0.2F});
    for(int frame=0;frame<3;++frame) {
        ImGui::NewFrame();auto* background=ImGui::GetBackgroundDrawList();native.draw(*background,{800,600});
        Require(background->VtxBuffer.Size==12,"Generated frame lost a native panel or badge");
        Require(background->VtxBuffer[8].pos.x==640 && background->VtxBuffer[8].pos.y==60,"Native UI badge scale changed");
        CheckIndices(*background);ImGui::Render();
    }
    native={};ImGui::NewFrame();auto* hidden_native=ImGui::GetBackgroundDrawList();native.draw(*hidden_native,{800,600});
    Require(hidden_native->VtxBuffer.empty(),"Retired native UI retained old images");ImGui::Render();
    ImGui::DestroyContext();std::cout<<"{\"panelDrawSnapshot\":true,\"childEntry\":true,\"outerPanel\":true,\"ownedPopup\":true,\"largeVertexOffsets\":true,\"unrelatedWindowsExcluded\":true,\"repeatReplay\":true,\"dragAcrossGeneratedFrames\":true,\"releaseEndsDrag\":true}"<<std::endl;
}
int main() {
    try {SystemFontBadges();PanelShortcutNotifications();PanelRuntimeInformation();Run();run_control_tooltip_tests();run_nested_panel_scroll_tests();for(int count:{1,4})for(bool control:{false,true})for(bool cached:{false,true})NaturalDragStart(control,cached,count);return 0;}
    catch(const std::exception& error){std::cerr<<error.what()<<std::endl;return 1;}
}
