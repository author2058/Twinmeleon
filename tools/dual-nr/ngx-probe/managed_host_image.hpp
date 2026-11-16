#pragma once
#include "../../../src/installation/component_files.hpp"

namespace ngx_managed {
// An ordinary Windows installation can resolve files relative to the process
// image as well as its current directory. Keep both in the lane's state root;
// the selected runtime remains the sole source of the host implementation.
inline bool SameHostImage(const std::filesystem::path& source,const std::filesystem::path& image) {
    return twinmeleon::installation::same_component(source,image);
}
inline std::filesystem::path PrepareHostImage(const std::filesystem::path& source,const std::filesystem::path& state) {
    const auto image=state/source.filename();
    if(source.lexically_normal()!=image.lexically_normal() && !SameHostImage(source,image))
        std::filesystem::copy_file(source,image,std::filesystem::copy_options::overwrite_existing);
    return image;
}
}
