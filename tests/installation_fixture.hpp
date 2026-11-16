#pragma once
#include "../src/installation/product_paths.hpp"

namespace twinmeleon::test {
struct installation_fixture {
    std::filesystem::path previous_root=installation::public_root_override;
    std::filesystem::path previous_runtime=installation::execution_runtime_override;
    std::filesystem::path previous_game=installation::source_directory;
    installation_fixture(const std::filesystem::path& root,const std::filesystem::path& workspace,
        const std::filesystem::path& runtime={}) {
        installation::public_root_override=root;installation::execution_runtime_override=runtime;
        std::filesystem::create_directories(root);
        std::ofstream file(root/L"Settings.ini",std::ios::binary);
        file<<"[General]\nformat=1\nworkspace="<<installation::utf8(workspace.native())<<'\n';
        file.close();if(!file)throw std::runtime_error("Cannot write isolated installation settings");
    }
    ~installation_fixture() {
        installation::public_root_override=previous_root;installation::execution_runtime_override=previous_runtime;
        installation::source_directory=previous_game;
    }
};
}
