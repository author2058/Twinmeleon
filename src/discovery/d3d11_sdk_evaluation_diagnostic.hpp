#pragma once
#include <string>

namespace twinmeleon
{
class d3d11_action_probe;
// SDK-named entry points are read-only diagnostics, not matcher/capture inputs.
bool start_d3d11_sdk_evaluation_diagnostic(d3d11_action_probe *probe,
    const wchar_t *directory, std::string &error);
void stop_d3d11_sdk_evaluation_diagnostic(d3d11_action_probe *probe) noexcept;
}
