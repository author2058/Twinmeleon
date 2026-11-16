#include "../src/ui/control_motion.hpp"
#include "../src/ui/panel_text_rasterizer.hpp"
#include "../third_party/reshade/include/reshade_api.hpp"
#include <imgui.h>
#include "../src/ui/panel_assets.hpp"
#include "../src/ui/panel_ime.hpp"
#include "../third_party/reshade/include/reshade.hpp"
#include "../src/ui/unified_panel.hpp"
#include "../src/ui/reshade_panel_key.hpp"
#include <stdexcept>
#include <cmath>

void run_user_screenshot_tests();
void run_panel_control_motion_tests() {
    run_user_screenshot_tests();
    using namespace twinmeleon::ui;
    panel_framerate fps;
    if(fps.sample(100,0)!=0 || fps.sample(103,0.05)!=0)
        throw std::runtime_error("Panel FPS published before its short sample window");
    if(std::abs(fps.sample(106,0.1)-60)>0.001 || fps.sample(107,0.15)!=60)
        throw std::runtime_error("Panel FPS failed to publish then hold its 0.1-second result");
    if(std::abs(fps.sample(109,0.3)-15)>0.001)
        throw std::runtime_error("Panel FPS retained the old long average after a slowdown");
    if(std::abs(fps.sample(121,0.5)-60)>0.001)
        throw std::runtime_error("Panel FPS omitted frames which reused cached panel geometry");
    fps.reset();
    if(fps.sample(1000,100)!=0 || std::abs(fps.sample(1002,100.5)-4)>0.001)
        throw std::runtime_error("Reopening the panel retained stale FPS history or miscounted low FPS");
    if(fps.sample(1,0)!=0)
        throw std::runtime_error("A recreated UI context retained the old FPS counters");
    static_assert(control_border()==IM_COL32(141,158,182,110));
    static_assert(control_background(false)==IM_COL32(52,64,80,150));
    static_assert(control_background(true)==IM_COL32(65,78,97,220));
    static_assert(scrollbar_grab(false)==IM_COL32(58,70,87,220));
    static_assert(scrollbar_grab(true)==control_background(true));
    const auto dim=modal_backdrop(ImVec4(0.8F,0.7F,0.6F,0.125F));
    if(dim.x!=0 || dim.y!=0 || dim.z!=0 || dim.w!=0.125F)throw std::runtime_error("Modal backdrop must be black without changing inherited opacity");
    for(float offset:{0.0F,0.25F,0.75F}) {
        const auto bounds=panel_widgets::input_bounds(ImVec2(20+offset,30+offset),ImVec2(180+offset,50+offset));
        if(bounds.z-bounds.x!=160 || bounds.w-bounds.y!=20 || bounds.x!=std::round(20+offset) || bounds.y!=std::round(30+offset))
            throw std::runtime_error("Input surface must retain its width and align both borders to the pixel grid");
    }
    panel_state key_preferences;
    if(key_preferences.screenshot_key.key || key_preferences.output_screenshot_key.key)
        throw std::runtime_error("Screenshot shortcuts must start unassigned");
    if(key_preferences.reshade_panel_key.key!=VK_F7 || key_preferences.reshade_panel_key.modifiers!=1)throw std::runtime_error("Default ReShade panel shortcut must be Ctrl+F7");
    if(reshade_panel_key_value(key_preferences.reshade_panel_key)!=std::string("118\0" "1\0" "0\0" "0\0",10))throw std::runtime_error("Ctrl+F7 must use ReShade's native VK/Ctrl/Shift/Alt array");
    for(unsigned modifiers=0;modifiers<8;++modifiers) {
        const key_binding binding{VK_F8,modifiers};
        const auto parsed=reshade_panel_key_binding(reshade_panel_key_value(binding));
        if(!parsed || parsed->key!=binding.key || parsed->modifiers!=modifiers)throw std::runtime_error("ReShade shortcut modifier order did not round-trip");
    }
    const auto cleared=reshade_panel_key_binding(reshade_panel_key_value({}));
    if(!cleared || cleared->key || cleared->modifiers)throw std::runtime_error("Clearing the ReShade shortcut must also clear its native binding");
    if(reshade_panel_key_binding(std::string_view("119\0x\0",6)))throw std::runtime_error("Malformed ReShade shortcut array was accepted");
    if(key_preferences.passthrough_key.key!=VK_DELETE || key_preferences.passthrough_key.modifiers!=2)throw std::runtime_error("Default input passthrough shortcut must be Alt+Del");
    static_assert(key_name_flags(VK_DELETE,0x53)==0x01530000);
    static_assert(key_name_flags(VK_HOME,0x47)==0x01470000);
    static_assert(key_name_flags(VK_LEFT,0x4b)==0x014b0000);
    static_assert(key_name_flags(VK_DECIMAL,0x53)==0x00530000);
    static_assert(key_name_flags('A',0x1e)==0x001e0000);
    twinmeleon::keyboard_snapshot passthrough_input;std::array<bool,256> keys{};
    passthrough_input.update(keys,true);
    keys[VK_MENU]=true;keys[VK_DELETE]=true;passthrough_input.update(keys,true);
    if(!key_preferences.update_passthrough(passthrough_input,true) || !key_preferences.passthrough)throw std::runtime_error("Global panel shortcut did not enable its canonical switch state");
    passthrough_input.update(keys,true);
    if(key_preferences.update_passthrough(passthrough_input,true) || !key_preferences.passthrough)throw std::runtime_error("Holding passthrough shortcut toggled more than once");
    passthrough_input.update({},true);passthrough_input.update(keys,true);
    if(!key_preferences.update_passthrough(passthrough_input,true) || key_preferences.passthrough)throw std::runtime_error("Second shortcut press did not disable the same switch state");
    key_preferences.passthrough=true; // Same state written by the UI switch.
    passthrough_input.update({},true);passthrough_input.update(keys,true);
    if(!key_preferences.update_passthrough(passthrough_input,true) || key_preferences.passthrough)throw std::runtime_error("Shortcut and UI switch have different passthrough owners");
    passthrough_input.update({},true);passthrough_input.update(keys,true);
    if(key_preferences.update_passthrough(passthrough_input,false) || key_preferences.passthrough)throw std::runtime_error("Disabled shortcuts changed panel input while editing");
    passthrough_input.update({},true);keys[VK_MENU]=false;passthrough_input.update(keys,true);
    if(key_preferences.update_passthrough(passthrough_input,true))throw std::runtime_error("Delete without Alt matched the Alt+Del shortcut");
    keys[VK_MENU]=true;passthrough_input.update(keys,true);
    if(!key_preferences.update_passthrough(passthrough_input,true) || !key_preferences.passthrough)throw std::runtime_error("Pressing the chord modifier last lost the shortcut edge");
    passthrough_input.update(keys,false);
    if(key_preferences.update_passthrough(passthrough_input,true))throw std::runtime_error("Unfocused keyboard toggled input passthrough");
    key_preferences.label_key={'L',0};key_preferences.output_label_key={'O',0};key_preferences.passthrough_key={'P',0};
    const auto requested_keys=key_preferences.hotkey_selection();
    if(!requested_keys.requested['L'] || !requested_keys.requested['O'] || !requested_keys.requested['P'])
        throw std::runtime_error("Configured label/passthrough hotkeys were omitted from selected keyboard sampling");
    auto expect=[](float actual,float expected){if(std::abs(actual-expected)>0.001F)throw std::runtime_error("Panel marquee/switch contract failed");};
    panel_text_rasterizer wrapping_font;
    if(wrapping_font.wrap_lines(L"正文\n插件名字\n细节解释",14,600)!=std::vector<std::wstring>{L"正文",L"插件名字",L"细节解释"} ||
        wrapping_font.wrap_lines(L"a\r\n\nb\n",14,600)!=std::vector<std::wstring>{L"a",L"",L"b",L""})throw std::runtime_error("Native UI wrapping lost explicit paragraph boundaries");
    const auto numbered=wrapping_font.wrap_lines(L"3. 回到游戏后会自动扫描一次；如果已经扫过，请点击插件工作目录旁的刷新按钮。",14,160);
    if(numbered.size()<2 || !numbered.front().starts_with(L"3. ") || numbered.front().size()<=3)throw std::runtime_error("Chinese UI wrapping orphaned a list number at an ASCII space");
    const auto english=wrapping_font.wrap_lines(L"one two",14,static_cast<float>(wrapping_font.measure(L"one ",14,false).first));
    if(english!=std::vector<std::wstring>{L"one",L"two"})throw std::runtime_error("Native UI wrapping split an English word");
    constexpr foldout_geometry foldout{28,12};
    static_assert(foldout.cue_top()==14&&foldout.cue_height()==26&&foldout.closed_height()==40);
    static_assert(foldout.outline_clip_top(false)==16&&foldout.outline_clip_top(true)==29);
    // Native AddRect centers its 1px stroke at +0.5px, with an AA fringe.
    // Hide that horizontal edge without losing the side segments above the
    // bottom arcs (the former clip at y=29 removed both side segments).
    constexpr float side_bottom=foldout.closed_height()-0.5F-14;
    static_assert(foldout.outline_clip_top(false)>foldout.cue_top()+1.5F);
    static_assert(foldout.outline_clip_top(false)<side_bottom);
    expect(scrollbar_content_reserve(18),0);expect(scrollbar_content_reserve(12),5);expect(scrollbar_content_reserve(0),17);
    for(float margin:{0.0F,12.0F,18.0F})if(margin+scrollbar_content_reserve(margin)<scrollbar_track_gap+scrollbar_track_width+1)
        throw std::runtime_error("Nested scrollable content leaves only half of the scrollbar inside its parent");
    expect(marquee_offset(-1,64,16),0);
    expect(marquee_offset(0.99,64,16),0);
    expect(marquee_offset(1.5,64,16),16);
    expect(marquee_offset(3,64,16),64);
    expect(marquee_offset(3.99,64,16),64);
    expect(marquee_offset(4,64,16),0);
    expect(marquee_offset(4.99,64,16),0);
    expect(marquee_offset(5.5,64,16),16);
    expect(marquee_offset(2,0,16),0);
    expect(marquee_offset(2,100,20),40);
    constexpr switch_geometry shape(28);
    static_assert(shape.height==28 && shape.width==48);
    static_assert(shape.diameter==18.5F && shape.inset==4.75F);
    static_assert(shape.center_x(false)==14 && shape.center_x(true)==34);
    static_assert(shape.center_x(false)-shape.diameter/2==shape.inset);
    static_assert(shape.width-shape.center_x(true)-shape.diameter/2==shape.inset);
    constexpr slider_thumb_geometry middle(50,0,100,control_thumb_diameter),left(0,0,100,control_thumb_diameter),right(100,0,100,control_thumb_diameter);
    static_assert(middle.left==40.75F && middle.top==0 && middle.bottom==18.5F);
    static_assert(middle.width==shape.diameter && middle.width==middle.bottom-middle.top);
    static_assert(left.left==0 && right.left+right.width==100);
    static_assert(control_thumb_color(false)==IM_COL32(242,244,248,255));
    static_assert(control_thumb_color(true)==IM_COL32(255,255,255,255));
    expect(3*grid_column_width(584,8)+16,584);
    const scrollbar_geometry scroll_start(100,900,0,6),scroll_end(100,900,900,6),short_scroll(8,900,0,6);
    expect(scroll_start.size,12);expect(scroll_start.start,0);expect(scroll_end.start,88);
    expect(scroll_start.position(44,900),450);expect(scroll_start.position(-5,900),0);expect(scroll_start.position(100,900),900);
    expect(short_scroll.size,8);expect(short_scroll.position(4,900),0);
    const scrollbar_geometry padded_start(100,900,0,6,2),padded_end(100,900,900,6,2);
    expect(padded_start.start,2);expect(100-padded_end.start-padded_end.size,2);
    expect(padded_start.position(44,900),450);
    expect(padded_start.position(-5,900),0);expect(padded_start.position(100,900),900);
    expect(padded_start.position(padded_start.start,900),0);
    expect(padded_end.position(padded_end.start,900),900);
    expect(scrollbar_wheel_position(200,1,16,500,900),120);
    expect(scrollbar_wheel_position(200,-1,16,500,900),280);
    expect(scrollbar_wheel_position(0,1,16,500,900),0);
    expect(scrollbar_wheel_position(900,-1,16,500,900),900);
    expect(scrollbar_wheel_position(100,1,16,100,900),33);
    panel_text_rasterizer font;
    const auto ime=make_panel_ime_position(640,240,16,1280,720,1600,900);
    if(ime.composition.dwStyle!=CFS_FORCE_POSITION || ime.candidate.dwStyle!=CFS_EXCLUDE ||
        ime.composition.ptCurrentPos.x!=800 || ime.composition.ptCurrentPos.y!=300 ||
        ime.candidate.rcArea.left!=800 || ime.candidate.rcArea.top!=300 || ime.candidate.rcArea.bottom!=320)
        throw std::runtime_error("UI IME caret is not mapped from render pixels to client coordinates");
    const auto ime_edge=make_panel_ime_position(-5,740,16,1280,720,1280,720);
    if(ime_edge.composition.ptCurrentPos.x!=0 || ime_edge.composition.ptCurrentPos.y!=719)
        throw std::runtime_error("UI IME caret outside the client area was not clamped");
    // Own an invisible test window/context; never focus or inject input into
    // the game. Read back Windows' actual composition and candidate anchors.
    const HWND ime_window=CreateWindowExW(0,L"STATIC",L"Twmn IME anchor test",WS_POPUP,0,0,1600,900,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!ime_window)throw std::runtime_error("Create IME anchor test window failed");
    const HIMC ime_context=ImmCreateContext();
    if(!ime_context){DestroyWindow(ime_window);throw std::runtime_error("Create IME anchor test context failed");}
    const HIMC old_ime_context=ImmAssociateContext(ime_window,ime_context);
    position_panel_ime(ime_window,640,240,16,1280,720);
    COMPOSITIONFORM actual_composition{};CANDIDATEFORM actual_candidate{};
    const bool ime_readback=ImmGetCompositionWindow(ime_context,&actual_composition) && ImmGetCandidateWindow(ime_context,0,&actual_candidate);
    ImmAssociateContext(ime_window,old_ime_context);ImmDestroyContext(ime_context);DestroyWindow(ime_window);
    if(!ime_readback || actual_composition.ptCurrentPos.x!=800 || actual_composition.ptCurrentPos.y!=300 ||
        actual_candidate.ptCurrentPos.x!=800 || actual_candidate.ptCurrentPos.y!=300 || actual_candidate.rcArea.bottom!=320)
        throw std::runtime_error("Windows did not receive the UI's actual IME anchor");
    panel_assets edit_font;
    for(const auto& value:{std::string("50.00"),std::string("123456"),std::string("OptiScaler"),std::string("标签 A")}) {
        float left_edge=0;
        for(size_t offset=0;offset<value.size();) {
            const auto bytes=panel_assets::edit_glyph_bytes(value,offset);const float width=edit_font.edit_advance(value.substr(offset,bytes));
            if(edit_font.edit_hit_test(value,left_edge+width*0.25F)!=static_cast<int>(offset) ||
                edit_font.edit_hit_test(value,left_edge+width*0.75F)!=static_cast<int>(offset+bytes))throw std::runtime_error("UI mouse hit-test does not use its displayed glyph metrics");
            left_edge+=width;offset+=bytes;
        }
        if(edit_font.edit_hit_test(value,-10)!=0 || edit_font.edit_hit_test(value,left_edge+10)!=static_cast<int>(value.size()))throw std::runtime_error("UI hit-test outside text is not clamped to an endpoint");
        // Actual field alignment/scroll is removed before glyph lookup. Test a
        // right-aligned 50.00 with left clearance and a scrolled caption alike.
        for(float origin:{16.0F,-40.0F})expect(static_cast<float>(edit_font.edit_hit_test(value,(origin+1+left_edge)-origin-1)),static_cast<float>(value.size()));
    }
    const auto button_ink=font.text_ink(16),help_ink=font.text_ink(14);
    const float gap=button_text_bottom_padding(28,button_ink.bitmap_height,button_ink.bottom);
    if(gap<=0)throw std::runtime_error("UI explanatory text has no button-equivalent lower clearance");
    const float first_origin=28+gap-help_ink.top,first_bottom=first_origin+help_ink.bottom;
    const float second_origin=first_bottom+gap-help_ink.top;
    expect(first_origin+help_ink.top-28,gap);
    expect(second_origin+help_ink.top-first_bottom,gap);
    for(unsigned size:{14,16,20,24}) {
        const auto line=font.line_metrics(size);
        expect(line.baseline,std::round(line.baseline));expect(line.height,std::round(line.height));
        if(line.top<0 || line.baseline>line.height)throw std::runtime_error("UI font line box is invalid");
        const auto single=font.rasterize(L"\u4e2d",size,false),prefixed=font.rasterize(L"i\u4e2d",size,false);
        const auto advance=font.measure(L"i",size,false).first-2;
        if(single.height!=prefixed.height)throw std::runtime_error("UI prefix changes the glyph baseline box");
        for(unsigned y=0;y<single.height;++y)for(unsigned x=1;x+1<single.width;++x) {
            if(single.rgba[(static_cast<size_t>(y)*single.width+x)*4+3]!=prefixed.rgba[(static_cast<size_t>(y)*prefixed.width+x+advance)*4+3])
                throw std::runtime_error("UI CJK glyph coverage changes with a prefix (pixel-grid drift)");
        }
    }
    for(const auto* text:{L"A B English",L"插件工作目录 简体中文",L"0.35 s 100%"}) {
        const auto measured=font.measure(text,16,false),bold=font.measure(text,16,true);
        const auto pixels=font.rasterize(text,16,false);
        if(pixels.width!=measured.first||pixels.height!=measured.second||!bold.first)throw std::runtime_error("UI font measure and bitmap disagree");
        unsigned visible=0,antialiased=0;
        for(size_t i=0;i<pixels.rgba.size();i+=4) {
            if(pixels.rgba[i]!=255||pixels.rgba[i+1]!=255||pixels.rgba[i+2]!=255)throw std::runtime_error("UI font coverage contains color fringes");
            visible+=pixels.rgba[i+3]!=0;antialiased+=pixels.rgba[i+3]!=0&&pixels.rgba[i+3]!=255;
        }
        if(!visible||!antialiased)throw std::runtime_error("UI font has no antialiased glyph coverage");
    }
    const auto letter=font.rasterize(L"L",32,false);
    unsigned upper=0,lower=0;
    for(unsigned y=0;y<letter.height;++y)for(unsigned x=0;x<letter.width;++x) {
        const auto alpha=letter.rgba[(static_cast<size_t>(y)*letter.width+x)*4+3];
        if(y<letter.height/2)upper+=alpha;else lower+=alpha;
    }
    if(lower<=upper)throw std::runtime_error("UI glyph bitmap is vertically inverted (L foot is above its stem)");
}
