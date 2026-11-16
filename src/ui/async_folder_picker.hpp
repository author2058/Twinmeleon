#pragma once
#include "async_file_dialog.hpp"
namespace twinmeleon::ui {
// Workspace callers keep their existing folder-only interface.
using async_folder_picker=async_file_dialog;
}
