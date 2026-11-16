#pragma once
#include <array>
#include <string_view>

namespace ngx_parameters {
enum class EvaluationType { resource, floating, uint, integer };
struct EvaluationField {
    std::string_view name;
    EvaluationType type;
    std::string_view alias{};
};

// Public DLSS SR evaluation contract, independently described from NVIDIA's
// 374959484e79a640feaba44c93ac8cfb0a03f5b5 API declarations. No SDK linkage.
inline constexpr std::array<EvaluationField,56> dlss_evaluation_fields={{
    {"Color",EvaluationType::resource,"#\x1e"},
    {"Output",EvaluationType::resource,"#\x22"},
    {"Depth",EvaluationType::resource,"#\x3d"},
    {"MotionVectors",EvaluationType::resource,"#\x27"},
    {"ExposureTexture",EvaluationType::resource},
    {"TransparencyMask",EvaluationType::resource},
    {"DLSS.Input.Bias.Current.Color.Mask",EvaluationType::resource},
    {"GBuffer.Albedo",EvaluationType::resource},
    {"GBuffer.Roughness",EvaluationType::resource},
    {"GBuffer.Metallic",EvaluationType::resource},
    {"GBuffer.Specular",EvaluationType::resource},
    {"GBuffer.Subsurface",EvaluationType::resource},
    {"GBuffer.Normals",EvaluationType::resource},
    {"GBuffer.ShadingModelId",EvaluationType::resource},
    {"GBuffer.MaterialId",EvaluationType::resource},
    {"GBuffer.Attrib.8",EvaluationType::resource},
    {"GBuffer.Attrib.9",EvaluationType::resource},
    {"GBuffer.Attrib.10",EvaluationType::resource},
    {"GBuffer.Attrib.11",EvaluationType::resource},
    {"GBuffer.Attrib.12",EvaluationType::resource},
    {"GBuffer.Attrib.13",EvaluationType::resource},
    {"GBuffer.Attrib.14",EvaluationType::resource},
    {"GBuffer.Attrib.15",EvaluationType::resource},
    {"MotionVectors3D",EvaluationType::resource},
    {"IsParticleMask",EvaluationType::resource},
    {"AnimatedTextureMask",EvaluationType::resource},
    {"DepthHighRes",EvaluationType::resource},
    {"Position.ViewSpace",EvaluationType::resource},
    {"RayTracingHitDistance",EvaluationType::resource},
    {"MotionVectorsReflection",EvaluationType::resource},
    {"Jitter.Offset.X",EvaluationType::floating},
    {"Jitter.Offset.Y",EvaluationType::floating},
    {"Sharpness",EvaluationType::floating,"#\x14"},
    {"Reset",EvaluationType::integer,"#\x25"},
    {"MV.Scale.X",EvaluationType::floating,"#\x2c"},
    {"MV.Scale.Y",EvaluationType::floating,"#\x2d"},
    {"TonemapperType",EvaluationType::uint},
    {"FrameTimeDeltaInMsec",EvaluationType::floating},
    {"DLSS.Input.Color.Subrect.Base.X",EvaluationType::uint},
    {"DLSS.Input.Color.Subrect.Base.Y",EvaluationType::uint},
    {"DLSS.Input.Depth.Subrect.Base.X",EvaluationType::uint},
    {"DLSS.Input.Depth.Subrect.Base.Y",EvaluationType::uint},
    {"DLSS.Input.MV.Subrect.Base.X",EvaluationType::uint},
    {"DLSS.Input.MV.Subrect.Base.Y",EvaluationType::uint},
    {"DLSS.Input.Translucency.Subrect.Base.X",EvaluationType::uint},
    {"DLSS.Input.Translucency.Subrect.Base.Y",EvaluationType::uint},
    {"DLSS.Input.Bias.Current.Color.Subrect.Base.X",EvaluationType::uint},
    {"DLSS.Input.Bias.Current.Color.Subrect.Base.Y",EvaluationType::uint},
    {"DLSS.Output.Subrect.Base.X",EvaluationType::uint},
    {"DLSS.Output.Subrect.Base.Y",EvaluationType::uint},
    {"DLSS.Render.Subrect.Dimensions.Width",EvaluationType::uint},
    {"DLSS.Render.Subrect.Dimensions.Height",EvaluationType::uint},
    {"DLSS.Pre.Exposure",EvaluationType::floating},
    {"DLSS.Exposure.Scale",EvaluationType::floating},
    {"DLSS.Indicator.Invert.X.Axis",EvaluationType::integer},
    {"DLSS.Indicator.Invert.Y.Axis",EvaluationType::integer},
}};

inline bool DlssEvaluationInput(std::string_view name) {
    for(const auto& field:dlss_evaluation_fields)
        if(name==field.name || (!field.alias.empty() && name==field.alias))return true;
    return false;
}
}
