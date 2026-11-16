#pragma once
#include "display_control.hpp"
#include "native_ui_badge.hpp"
#include <array>
#include <string>
#include <nvrhi/nvrhi.h>
#include <donut/engine/CommonRenderPasses.h>
#include <donut/core/log.h>

namespace input_probe {
inline void DrawNativeUi(nvrhi::IDevice* device, nvrhi::ICommandList* list,
    donut::engine::CommonRenderPasses* passes, donut::engine::BindingCache* bindings, nvrhi::IFramebuffer* framebuffer, HWND window) {
    wchar_t enabled[2]{};
    if (!GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_NATIVE_UI", enabled, 2) || enabled[0] != L'1') return;
    const auto module = GetModuleHandleW(L"Twinmeleon.InputProducer.asi");
    const auto query = module ? reinterpret_cast<QueryNativeUi>(GetProcAddress(module, "TwinmeleonDualNrQueryNativeUi")) : nullptr;
    const auto complete = module ? reinterpret_cast<NativeUiComplete>(GetProcAddress(module, "TwinmeleonDualNrNativeUiComplete")) : nullptr;
    const auto sequence_complete = module ? reinterpret_cast<NativeUiComplete>(GetProcAddress(module, "TwinmeleonDualNrSequenceComplete")) : nullptr;
    const auto snapshot = module ? reinterpret_cast<SnapshotNativeUi>(GetProcAddress(module, "TwinmeleonDualNrSnapshotNativeUi")) : nullptr;
    if (!query || !complete || !sequence_complete || !snapshot || !passes) { donut::log::fatal("Native UI Sample/producer ABI missing"); return; }
    const auto update = reinterpret_cast<UpdateNativeUi>(GetProcAddress(module, "TwinmeleonDualNrUpdateNativeUi"));
    const auto exercise = reinterpret_cast<ExerciseNativeInput>(GetProcAddress(module, "TwinmeleonDualNrExerciseNativeInput"));
    if (!update || !exercise) { donut::log::fatal("Native UI input ABI missing"); return; }
    static bool final_notified = false;
    if (!final_notified) {
        wchar_t input[2]{};
        if (GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_EXERCISE_INPUT", input, 2) && input[0] == L'1') {
            static unsigned stage = 0;
            if (stage <= 49 && exercise(stage)) ++stage;
        }
        if (!update(window)) return;
    }
    NativeUiSurfaces state;
    if (!query(&state)) return; // No cached UI exists before the first pair.
    static std::array<nvrhi::TextureHandle, 2> textures;
    static void* identities[2]{};
    static unsigned generation = 0;
    if (generation != state.resource_generation) {
        if (!device->waitForIdle()) { donut::log::fatal("Native UI resource generation GPU retirement failed"); return; }
        bindings->Clear();
        textures = {}; identities[0] = identities[1] = nullptr;
        generation = state.resource_generation;
        donut::log::info("dual_nr_native_ui_generation generation=%u width=%u height=%u\n", generation, state.width, state.height);
    }
    for (unsigned lane = 0; lane < 2; ++lane) {
        if (textures[lane] && identities[lane] != state.resources[lane]) { donut::log::fatal("Native UI cache identity changed without resource generation handling"); return; }
        if (!textures[lane]) {
            nvrhi::TextureDesc desc;
            desc.width = state.width; desc.height = state.height; desc.format = nvrhi::Format::RGBA8_UNORM;
            desc.initialState = nvrhi::ResourceStates::Common; desc.keepInitialState = true;
            desc.debugName = "Twinmeleon native UI cache " + std::to_string(lane);
            textures[lane] = device->createHandleForNativeTexture(nvrhi::ObjectTypes::D3D12_Resource, state.resources[lane], desc);
            if (!textures[lane]) { donut::log::fatal("Native UI native texture import failed"); return; }
            identities[lane] = state.resources[lane];
        }
    }
    const bool final = !final_notified && sequence_complete();
    const bool capture = final && GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_UI_SNAPSHOT", enabled, 2) && enabled[0] == L'1';
    auto* output = framebuffer->getDesc().colorAttachments[0].texture;
    wchar_t exact[2]{};
    const char* extension = GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_UI_EXACT", exact, 2) && exact[0] == L'1' ? ".png" : ".webp";
    const auto prefix = "native-ui-" + std::to_string(GetCurrentProcessId());
    if (capture) {
        device->waitForIdle();
        if (!snapshot(output->getNativeObject(nvrhi::ObjectTypes::D3D12_Resource), (prefix + "-before" + std::string(extension)).c_str())) { donut::log::fatal("Native UI paused baseline screenshot failed; see producer log"); return; }
    }
    list->open();
    static std::array<nvrhi::TextureHandle,2> badges;
    for (unsigned lane=0; lane<2; ++lane) if (!badges[lane]) {
        badges[lane]=CreateBadge(device,list,lane);
        if (!badges[lane]) { donut::log::fatal("Native UI badge texture creation failed"); return; }
    }
    for (unsigned index = 0; index < 2; ++index) {
        const auto lane = index == 0 ? 1u - state.top_lane : state.top_lane;
        donut::engine::BlitParameters blit;
        blit.targetFramebuffer = framebuffer; blit.sourceTexture = textures[lane];
        blit.sampler = donut::engine::BlitSampler::Point;
        blit.blendState.blendEnable = true;
        blit.blendState.srcBlend = blit.blendState.srcBlendAlpha = nvrhi::BlendFactor::One;
        blit.blendState.destBlend = blit.blendState.destBlendAlpha = nvrhi::BlendFactor::InvSrcAlpha;
        passes->BlitTexture(list, blit, bindings);
        if (state.open[lane]) {
            const auto& box=state.menu_bounds[lane];
            const auto x=std::clamp(static_cast<int>(box.left)+8,0,std::max(0,static_cast<int>(state.width)-static_cast<int>(badge_width)));
            const auto y=std::clamp(static_cast<int>(box.top)+8,0,std::max(0,static_cast<int>(state.height)-static_cast<int>(badge_height)));
            blit.sourceTexture=badges[lane];
            blit.targetViewport=nvrhi::Viewport(static_cast<float>(x),static_cast<float>(x+badge_width),static_cast<float>(y),static_cast<float>(y+badge_height),0.f,1.f);
            passes->BlitTexture(list,blit,bindings);
        }
    }
    list->close(); device->executeCommandList(list);
    static unsigned previous_sequence = 0, previous_top = 2;
    if (previous_sequence != state.sequence || previous_top != state.top_lane) {
        donut::log::info("dual_nr_native_ui_draw frame=%llu sequence=%u top_lane=%u after_sample_ui=true surfaces=2\n", state.frame, state.sequence, state.top_lane);
        previous_sequence = state.sequence; previous_top = state.top_lane;
    }
    if (final) {
        device->waitForIdle();
        if (capture && !snapshot(output->getNativeObject(nvrhi::ObjectTypes::D3D12_Resource), (prefix + "-after" + std::string(extension)).c_str())) { donut::log::fatal("Native UI paused final screenshot failed; see producer log"); return; }
        if (!complete()) { donut::log::fatal("Native UI final completion failed; see producer log"); return; }
        final_notified = true;
        donut::log::info("dual_nr_native_ui_final_gpu_complete frame=%llu sequence=%u top_lane=%u diagnostic_snapshot=%d\n", state.frame, state.sequence, state.top_lane, capture ? 1 : 0);
    }
}
}
