#include "d3d11_spout_sender.hpp"

#include <SpoutDX.h>

namespace twinmeleon
{
d3d11_spout_sender::d3d11_spout_sender() = default;

d3d11_spout_sender::~d3d11_spout_sender()
{
    reset();
}

bool d3d11_spout_sender::initialize(ID3D11Device *device, const char *sender_name, bool local_frame_count)
{
    reset();
    if (device == nullptr || sender_name == nullptr || sender_name[0] == '\0')
        return false;

    auto sender = std::make_unique<spoutDX>();
    if (local_frame_count && !sender->IsFrameCountEnabled())
    {
        // Spout exposes its local counting flag only through a registry-writing
        // setter. Snapshot and immediately restore that setting: only this
        // sender retains the enabled flag, including in packaged games.
        constexpr auto key = L"Software\\Leading Edge\\Spout";
        DWORD value = 0, bytes = sizeof(value);
        const auto found = RegGetValueW(HKEY_CURRENT_USER, key, L"Framecount", RRF_RT_REG_DWORD, nullptr, &value, &bytes);
        if (found != ERROR_SUCCESS && found != ERROR_FILE_NOT_FOUND)
            return false;
        sender->frame.SetFrameCount(true);
        const auto restored = found == ERROR_SUCCESS
            ? RegSetKeyValueW(HKEY_CURRENT_USER, key, L"Framecount", REG_DWORD, &value, sizeof(value))
            : RegDeleteKeyValueW(HKEY_CURRENT_USER, key, L"Framecount");
        if (restored != ERROR_SUCCESS || !sender->IsFrameCountEnabled())
            return false;
    }
    if (!sender->OpenDirectX11(device) || !sender->SetSenderName(sender_name))
        return false;

    sender_ = std::move(sender);
    return true;
}

void d3d11_spout_sender::reset() noexcept
{
    if (sender_ == nullptr)
        return;

    sender_->ReleaseSender();
    sender_->CloseDirectX11();
    sender_.reset();
}

bool d3d11_spout_sender::send(ID3D11Texture2D *texture)
{
    return sender_ != nullptr && texture != nullptr && sender_->SendTexture(texture);
}

const char *d3d11_spout_sender::name() const noexcept
{
    return sender_ == nullptr ? "" : sender_->GetName();
}
} // namespace twinmeleon
