#pragma once
#include "unified_panel.hpp"
#include "comparison_output_status.hpp"
#include "dual_nr_overlay_snapshot.hpp"
#include "../compositor/compositor_types.hpp"
#include <d3d11.h>
#include <array>

namespace twinmeleon::ui {
constexpr const char* game_api_label(reshade::api::device_api api) {
    switch(api) {
    case reshade::api::device_api::d3d11:return "Dx11";
    case reshade::api::device_api::d3d12:return "Dx12";
    case reshade::api::device_api::opengl:return "OpenGL";
    case reshade::api::device_api::vulkan:return "Vulkan";
    default:return "Unknown";
    }
}
bool game_ngx_running() noexcept;
enum class dual_nr_ui_phase : unsigned {management,publication,source_overlay};
bool begin_dual_nr_ui_frame(reshade::api::effect_runtime*,bool&,dual_nr_ui_phase);
void end_dual_nr_ui_frame();
class dual_nr_ui_frame {
    bool locked_=false,ready_;
public:
    explicit dual_nr_ui_frame(reshade::api::effect_runtime* runtime,dual_nr_ui_phase phase=dual_nr_ui_phase::management):ready_(begin_dual_nr_ui_frame(runtime,locked_,phase)){}
    dual_nr_ui_frame(const dual_nr_ui_frame&)=delete;
    dual_nr_ui_frame& operator=(const dual_nr_ui_frame&)=delete;
    ~dual_nr_ui_frame(){if(locked_)end_dual_nr_ui_frame();}
    explicit operator bool()const{return ready_;}
    bool native_fg()const{return locked_ || !ready_;}
};
// Internal module boundary inside Twinmeleon.addon64. Source ownership and
// final-surface consumers remain separate; no module/export lookup is needed.
// Borrow the backend's one input sample; UI-only synchronization passes nullptr.
struct dual_nr_ui_input {
    const keyboard_snapshot& keyboard;
    float delta_seconds;
};
using dual_nr_ui_v5=unsigned(*)(reshade::api::effect_runtime*,panel_state*,panel_widgets*,bool,bool*,const dual_nr_ui_input*);
unsigned draw_dual_nr_ui(reshade::api::effect_runtime*,panel_state*,panel_widgets*,bool,bool*,const dual_nr_ui_input*);
inline dual_nr_ui_v5 dual_nr_ui() {
    return &draw_dual_nr_ui;
}
inline bool dual_nr_available(reshade::api::effect_runtime* runtime) {
    const auto api=runtime->get_device()->get_api();
    return dual_nr_ui() && (api==reshade::api::device_api::d3d11 || api==reshade::api::device_api::d3d12);
}

struct dual_nr_startup_state {
    bool preparing{},failed{};
    std::array<lane_indicator_state,2> lanes{};
};
dual_nr_startup_state read_dual_nr_startup(reshade::api::effect_runtime*,double seconds);

struct dual_nr_comparison_labels : dual_nr_overlay_frame {
    std::array<std::string,2> identities;
};
dual_nr_comparison_labels read_dual_nr_comparison_labels(reshade::api::effect_runtime*);
dual_nr_overlay_frame read_dual_nr_overlay_frame(reshade::api::effect_runtime*);
dual_nr_overlay_frame read_completed_dual_nr_overlay_frame(reshade::api::effect_runtime*);
void report_deferred_dual_nr_overlay(bool rendered);
// The source component owns the final real-frame boundary. A physical FG
// present must not finalize a different surface or the next game's source.
void complete_dual_nr_post_effects(reshade::api::effect_runtime*);

// Read the completed composition, never the next input position. The core's
// existing final-surface renderer owns drawing and API interop.
using dual_nr_divider_v1=bool(*)(reshade::api::effect_runtime*,float*,std::uint64_t*);
bool completed_dual_nr_divider(reshade::api::effect_runtime*,float*,std::uint64_t*);
bool select_dual_nr_display_mode(reshade::api::effect_runtime*,display_mode);
inline dual_nr_divider_v1 dual_nr_divider() {
    return &completed_dual_nr_divider;
}

// Owning snapshots and cross-API fences stay in the source component. The
// product consumes borrowed views inside this callback and then signals its
// GPU completion; the source cannot overwrite them before that signal.
struct dual_nr_audience_pair {
    ID3D11ShaderResourceView *a{}, *b{};
    unsigned width{}, height{};
    DXGI_FORMAT format{};
    std::uint64_t serial{}, generation{};
    display_mode mode{};
    float wipe{0.5F}, crop{0.5F};
    unsigned game_post_effects_mask{};
    unsigned available_mask{}; // Current comparison sides; missing sides use the final game surface.
    unsigned unavailable_mask{}; // No current plugin output; native sides are excluded from black screenshots.
    unsigned pending_mask{}; // Player results awaiting this audience transport, not failed lanes.
    layout_animation_frame animation{};
    unsigned a_stage{},b_stage{};
    std::uint64_t a_source_sequence{},b_source_sequence{};
};
using dual_nr_audience_draw=bool(*)(void*,const dual_nr_audience_pair&);
using dual_nr_audience_v3=bool(*)(reshade::api::effect_runtime*,ID3D11Device*,ID3D11DeviceContext*,bool,void*,dual_nr_audience_draw);
bool consume_dual_nr_audience(reshade::api::effect_runtime*,ID3D11Device*,ID3D11DeviceContext*,bool,void*,dual_nr_audience_draw);
inline dual_nr_audience_v3 dual_nr_audience() {
    return &consume_dual_nr_audience;
}
bool dual_nr_overlay_view(std::uint64_t id);
void generate_dual_nr_audience_frame(reshade::api::effect_runtime*,ID3D11DeviceContext*,ID3D11Texture2D*,bool full_sbs);
void observe_dual_panel_input(reshade::api::effect_runtime*,const panel_input_lifecycle&,bool,bool binding=false);
void reserve_dual_panel_shortcut(unsigned key,unsigned modifiers);
}
