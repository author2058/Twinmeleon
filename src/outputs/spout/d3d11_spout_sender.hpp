#pragma once

#include <d3d11.h>

#include <memory>

class spoutDX;

namespace twinmeleon
{
class d3d11_spout_sender
{
public:
    d3d11_spout_sender();
    ~d3d11_spout_sender();

    d3d11_spout_sender(const d3d11_spout_sender &) = delete;
    d3d11_spout_sender &operator=(const d3d11_spout_sender &) = delete;

    bool initialize(ID3D11Device *device, const char *sender_name = "Twinmeleon.Composite", bool local_frame_count = false);
    void reset() noexcept;
    bool send(ID3D11Texture2D *texture);
    const char *name() const noexcept;

private:
    std::unique_ptr<spoutDX> sender_;
};
} // namespace twinmeleon
