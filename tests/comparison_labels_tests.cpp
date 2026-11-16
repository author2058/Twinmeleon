#include "../src/ui/comparison_labels.hpp"
#include "../src/ui/comparison_output_status.hpp"
#include "../src/ui/panel_text_rasterizer.hpp"
#include <map>
#include <stdexcept>
#include <type_traits>

void run_comparison_labels_tests()
{
    using namespace twinmeleon;
    using namespace twinmeleon::ui;
    const auto require=[](bool value){if(!value)throw std::runtime_error("Comparison label contract failed");};
    const auto equals=[&](float a,float b){require(std::abs(a-b)<0.01F);};
    // Observe absent image input, initialization, completion without
    // an image, success and explicit faults without guessing plugin internals.
    lane_output_facts facts;
    require(classify_lane_output(facts)==lane_output_state::not_loaded);
    facts.selected=true;
    require(classify_lane_output(facts)==lane_output_state::waiting_input);
    facts.starting=true;require(classify_lane_output(facts)==lane_output_state::starting);
    facts.starting=false;facts.image_input_observed=true;
    require(classify_lane_output(facts)==lane_output_state::no_image);
    facts.image=true;require(classify_lane_output(facts)==lane_output_state::ready);
    facts.image_input_observed=false;require(classify_lane_output(facts)==lane_output_state::ready);
    facts.starting=true;require(classify_lane_output(facts)==lane_output_state::starting); // outgoing image is not a new lane
    facts.starting=false;facts.rebuilding=true;
    require(classify_lane_output(facts)==lane_output_state::preparing_image);
    facts.rebuilding=false;
    require(classify_lane_output(facts)==lane_output_state::ready);
    facts.failed=true;require(classify_lane_output(facts)==lane_output_state::error);
    facts.enabled=false;require(classify_lane_output(facts)==lane_output_state::disabled);
    comparison_labels labels;
    // Unload A, then B, and unload-all must resolve to the same native labels.
    // Availability is physical-slot data; native-vs-B maps B onto comparison B.
    const std::array<std::string,2> captions{"Custom A","Custom B"};
    const std::array<std::array<int,2>,3> slots{{{0,1},{0,-1},{-1,1}}};
    for(unsigned pair=0;pair<3;++pair) {
        for(unsigned side=0;side<2;++side) {
            require(comparison_plugin_slot(pair,side)==slots[pair][side]);
            require(comparison_replay_side(pair,side)==(pair==1?1u-side:side));
        }
        for(unsigned mask=0;mask<4;++mask) {
            require(comparison_plugin_mask(pair,mask)==(pair==0?mask:pair==1?mask&1u:mask&2u));
            require(comparison_replay_mask(pair,mask)==(pair==1?((mask&1u)<<1)|((mask&2u)>>1):mask));
        }
    }
    const auto resolved=[](comparison_output_status value) {
        for(unsigned slot=0;slot<2;++slot)for(unsigned target=0;target<2;++target) {
            const unsigned bit=1u<<slot;
            lane_output_facts observed;
            observed.selected=(value.selected&bit)!=0;observed.failed=(value.failed&bit)!=0;
            observed.starting=(value.preparing&bit)!=0;observed.image_input_observed=true;
            observed.image=((target?value.audience:value.display)&bit)!=0;
            (target?value.spectator:value.player)[slot]=classify_lane_output(observed);
        }
        return value;
    };
    auto outputs=resolved({3,3,3,0,0});
    auto content=comparison_output_labels(captions,"Native",0,outputs,false);
    require(content.captions==captions && !content.unavailable);
    outputs.selected=2;outputs.clear(1);
    content=comparison_output_labels(captions,"Native",2,outputs,false);
    require(content.captions==std::array<std::string,2>{"Native","Custom B"} && !content.unavailable);
    outputs.selected=0;outputs.clear(2);
    for(unsigned pair=0;pair<3;++pair) {
        content=comparison_output_labels(captions,"Native",pair,outputs,false);
        require(content.captions==std::array<std::string,2>{"Native","Native"} && !content.unavailable);
    }
    outputs=resolved({3,3,1,0,0});
    require(!outputs.unavailable(false) && outputs.unavailable(true)==2);
    content=comparison_output_labels(captions,"Native",2,outputs,true);
    require(content.captions==std::array<std::string,2>{"Native","Custom B"} && content.unavailable==2);
    content=comparison_output_labels(captions,"Native",1,outputs,true);
    require(!content.unavailable && content.captions==std::array<std::string,2>{"Custom A","Native"});
    outputs.audience=2;outputs=resolved(outputs);
    content=comparison_output_labels(captions,"Native",1,outputs,true);
    require(content.unavailable==1 && content.captions==std::array<std::string,2>{"Custom A","Native"});
    require(!comparison_output_labels(captions,"Native",1,outputs,false).unavailable);
    outputs=resolved({3,0,0,3,0});require(!outputs.unavailable(false));
    for(const bool audience:{false,true}) {
        content=comparison_output_labels(captions,"Native",0,outputs,audience);
        require(content.captions==captions && content.preparing==3 && !content.unavailable);
        content=comparison_output_labels(captions,"Native",1,outputs,audience);
        require(content.captions==std::array<std::string,2>{"Custom A","Native"} && content.preparing==1);
    }
    outputs.failed=2;outputs=resolved(outputs);require(outputs.unavailable(false)==2);
    content=comparison_output_labels(captions,"Native",0,outputs,false);
    require(content.captions==captions && content.preparing==1 && content.unavailable==2);
    comparison_label_notice notice{false,false,{lane_output_state::waiting_input,lane_output_state::error},"Press F7 for details"};
    require(notice.status_mask()==3 && std::string(notice.title_for(0))=="Waiting for input" && !notice.has_hint(0));
    require(std::string(notice.title_for(1))=="Error" && notice.has_hint(1));
    for(const auto value:{lane_output_state::starting,lane_output_state::waiting_input,
        lane_output_state::preparing_image,lane_output_state::no_image,lane_output_state::error}) {
        notice.states[0]=value;
        for(const bool chinese:{false,true}) {
            notice.chinese=chinese;
            require(std::string(notice.title_for(0))==lane_output_text(value,chinese)); // indicator tooltip uses this same function
            require(notice.has_hint(0)==(value==lane_output_state::error));
        }
    }
    outputs.player={lane_output_state::ready,lane_output_state::waiting_input};
    outputs.spectator={lane_output_state::error,lane_output_state::ready};
    auto projected=comparison_output_labels(captions,"Native",0,outputs,false);
    require(projected.states==outputs.player);
    projected=comparison_output_labels(captions,"Native",0,outputs,true);
    require(projected.states==outputs.spectator);
    outputs.selected=0;require(!outputs.unavailable(false) && !outputs.unavailable(true));
    content=comparison_output_labels(captions,"Native",0,outputs,true);
    require(!content.preparing && content.captions==std::array<std::string,2>{"Native","Native"});
    require(labels.font_family==comparison_labels::system_default_font);
    require(labels.reset_source(2,{"environment-a","environment-b"},{"A路","B路"}));
    labels.captions[0]="自定义 A";
    require(!labels.reset_source(2,{"environment-a","environment-b"},{"A路","B路"}));
    require(labels.captions[0]=="自定义 A");
    require(labels.reset_source(2,{"environment-a","environment-c"},{"A路","B路"}));
    require(labels.captions[0]=="自定义 A" && labels.captions[1]=="B路");
    require(labels.reset_source(0,{"before","after"},{"ReShade 效果前","ReShade 效果后"}));
    require(labels.captions[0]=="ReShade 效果前" && labels.captions[1]=="ReShade 效果后");
    labels.padding=0;
    const std::array<std::array<float,2>,2> sizes{{{200,54},{200,54}}};
    auto positioned=position_labels(labels,display_mode::wipe,0.5F,1920,1080,sizes);
    equals(positioned[0].bounds.x,54);equals(positioned[1].bounds.x,1666);
    equals(positioned[0].bounds.y,54);equals(positioned[1].bounds.y,54);
    labels.alignment[0].horizontal=label_alignment::close_to_split;
    positioned=position_labels(labels,display_mode::wipe,0.25F,1920,1080,sizes);
    equals(positioned[0].bounds.x,226);equals(positioned[1].bounds.x,534);
    equals(positioned[0].clip.width,480);equals(positioned[1].clip.x,480);
    labels.separate_margins=true;
    positioned=position_labels(labels,display_mode::wipe,0.25F,1920,1080,sizes);
    equals(positioned[0].bounds.x,184);equals(positioned[1].bounds.x,576);
    positioned=position_labels(labels,display_mode::full_a,0.5F,1920,1080,sizes);
    require(positioned[0].visible && !positioned[1].visible);equals(positioned[0].bounds.x,96);
    positioned=position_labels(labels,display_mode::full_b,0.5F,1920,1080,sizes);
    require(!positioned[0].visible && positioned[1].visible);
    labels.alignment[static_cast<unsigned>(label_layout_group::full_b)]={label_alignment::end,label_alignment::end};
    positioned=position_labels(labels,display_mode::full_b,0.5F,1920,1080,sizes);
    equals(positioned[1].bounds.x,1624);equals(positioned[1].bounds.y,972);
    positioned=position_labels(labels,display_mode::full_a,0.5F,1920,1080,sizes);
    equals(positioned[0].bounds.x,96);equals(positioned[0].bounds.y,54);
    labels.alignment[2].horizontal=label_alignment::center;
    positioned=position_labels(labels,display_mode::side_by_side,0.5F,3840,1080,sizes);
    equals(positioned[0].bounds.x,860);equals(positioned[1].bounds.x,2780);
    labels.alignment[3].vertical=label_alignment::close_to_split;
    positioned=position_labels(labels,display_mode::top_bottom,0.5F,1920,2160,sizes);
    equals(positioned[0].bounds.y,918);equals(positioned[1].bounds.y,1188);
    labels.alignment[3].vertical=label_alignment::away_from_split;
    positioned=position_labels(labels,display_mode::crop_top_bottom,0.5F,1080,1920,sizes);
    equals(positioned[0].bounds.y,96);equals(positioned[1].bounds.y,1770);
    positioned=position_labels(labels,display_mode::wipe,0,1920,1080,sizes);
    require(!positioned[0].visible && positioned[1].visible);
    positioned=position_labels(labels,display_mode::wipe,1,1920,1080,sizes);
    require(positioned[0].visible && !positioned[1].visible);

    // Caption, status and hint retain their own widths but share the box's anchor.
    comparison_labels aligned;
    const std::array<std::array<float,2>,5> anchors{{{0,0},{0.5F,0.5F},{1,1},{1,0},{0,1}}};
    const float padding=1080*aligned.font_height*aligned.padding;
    for(unsigned alignment=0;alignment<anchors.size();++alignment) {
        aligned.alignment[0].horizontal=static_cast<label_alignment>(alignment);
        const auto boxes=position_labels(aligned,display_mode::wipe,0.5F,1920,1080,sizes);
        for(unsigned side=0;side<2;++side)for(const float line_width:{200.0F,80.0F,140.0F}) {
            const auto line=position_label_line(boxes[side],padding,54,line_width,16);
            equals(boxes[side].horizontal_anchor,anchors[alignment][side]);
            equals(line.x+line.width*anchors[alignment][side],boxes[side].bounds.x+padding+200*anchors[alignment][side]);
            equals(line.y,boxes[side].bounds.y+padding+54);
            equals(line.width,line_width);equals(line.height,16);
        }
    }
    aligned.alignment[0].horizontal=label_alignment::away_from_split;
    aligned.alignment[1].horizontal=label_alignment::center;
    layout_animation_frame animation{};animation.from_layout=static_cast<unsigned>(pair_layout::split);
    animation.to_layout=static_cast<unsigned>(pair_layout::full_a);animation.progress=0.5F;
    animation.from.lanes[0].destination[2]=0.5F;
    const auto moving=position_animated_labels(aligned,animation,1920,1080,sizes);
    equals(moving[0].horizontal_anchor,0.25F);equals(moving[1].horizontal_anchor,0.75F);

    // Every persisted field uses the same backend-independent configuration path.
    std::map<std::string,std::string> stored;
    labels.captions[0]="标签名";labels.font_height=0.1F;labels.padding=0.6F;labels.display=false;labels.background_opacity=0.4F;labels.font_bold=true;labels.font_italic=true;
    labels.config([&](const std::string& key,auto& value){stored[key]=std::to_string(value);},[&](const std::string& key,std::string& value){stored[key]=value;});
    comparison_labels restored;
    restored.config([&](const std::string& key,auto& value){
        using T=std::remove_reference_t<decltype(value)>;
        if constexpr(std::is_floating_point_v<T>)value=std::stof(stored.at(key));
        else value=static_cast<T>(std::stoul(stored.at(key)));
    },[&](const std::string& key,std::string& value){value=stored.at(key);});
    require(restored.captions==labels.captions && restored.identities==labels.identities && !restored.display && restored.audience);
    require(stored.at("FontFamily")=="system-default" && restored.font_family==comparison_labels::system_default_font);
    require(restored.font_bold && restored.font_italic);
    equals(restored.font_height,0.1F);equals(restored.padding,0.6F);equals(restored.background_opacity,0.4F);
    require(restored.alignment[3].vertical==label_alignment::away_from_split);
    require(restored.alignment[4].horizontal==label_alignment::end && restored.alignment[4].vertical==label_alignment::end);

    panel_text_rasterizer font;
    NONCLIENTMETRICSW system_metrics{};system_metrics.cbSize=sizeof(system_metrics);
    require(SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof(system_metrics),&system_metrics,0)!=FALSE);
    require(windows_message_font_family()==system_metrics.lfMessageFont.lfFaceName);
    require(!windows_ui_languages().empty() && font.text_locale()==windows_ui_languages().front());
    require(preferred_chinese_ui({L"ja-JP",L"zh-TW",L"en-US"}));
    require(!preferred_chinese_ui({L"en-GB",L"zh-CN"}) && !preferred_chinese_ui({L"ko-KR"}));
    panel_text_rasterizer explicit_system_font;explicit_system_font.set_family(system_metrics.lfMessageFont.lfFaceName);
    require(font.rasterize(L"A 标签",16,false).rgba==explicit_system_font.rasterize(L"A 标签",16,false).rgba);
    float advances=0;for(const wchar_t glyph:std::wstring(L"0123456789.-+eE"))advances+=font.advance(std::wstring(1,glyph),16);
    equals(advances,font.advance(L"0123456789.-+eE",16));
    const auto pixels=font.pixels_for_line_height(54);
    require(font.line_metrics(pixels).height<=54 && font.line_metrics(pixels+1).height>54);
    const auto families=font.system_families();require(!families.empty());
    font.set_family(L"Arial");
    const auto arial=font.pixels_for_line_height(54);
    require(font.line_metrics(arial).height<=54);
    const auto glyphs=font.rasterize(L"A 标签",arial,false);require(glyphs.width>0 && glyphs.height>0);
    std::array<std::vector<unsigned char>,4> styled_images;
    for(unsigned style=0;style<4;++style) {
        font.set_family(L"Arial",(style&1)!=0,(style&2)!=0);
        const auto styled=font.rasterize(L"AB I",24,false);
        require(styled.width>0 && styled.height>0);styled_images[style]=styled.rgba;
        if(style)require(styled_images[style]!=styled_images[0]);
    }
    font.set_family(L"Arial",false,true);
    for(unsigned size:{16U,24U,54U})for(const auto* sample:{L"f",L"jf",L"AB I"}) {
        const auto tight=font.rasterize(sample,size,false),spaced=font.rasterize(std::wstring(sample)+L"   ",size,false);
        for(unsigned y=0;y<std::min(tight.height,spaced.height);++y)for(unsigned x=tight.width;x<spaced.width;++x)
            if(spaced.rgba[(static_cast<size_t>(y)*spaced.width+x)*4+3])throw std::runtime_error("Italic glyph ink was cropped beyond bitmap width "+std::to_string(tight.width)+" at font size "+std::to_string(size));
    }
}
