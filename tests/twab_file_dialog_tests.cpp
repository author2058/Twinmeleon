#include "../src/ui/async_file_dialog.hpp"
#include "../src/backends/reshade/generated_preset_workflow.hpp"
#include <fstream>
#include <thread>

namespace {
void require(bool yes,const char* reason){if(!yes)throw std::runtime_error(reason);}
std::string read(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("TWAB fixture read failed");return {std::istreambuf_iterator<char>(file),{}};}
twinmeleon::preset_generation_result preview(const std::wstring&,std::uint64_t,std::uint64_t) {
    twinmeleon::preset_generation_result result;result.candidates.push_back({"test","TWAB fixture UTF-8: \xE4\xB8\xAD\n",3,3});return result;
}
}
void run_twab_file_dialog_tests()
{
    using namespace twinmeleon;using namespace twinmeleon::ui;
    static_assert((async_file_dialog::selection_options(file_dialog_kind::save_twab)&FOS_STRICTFILETYPES)!=0);
    static_assert((async_file_dialog::selection_options(file_dialog_kind::save_twab)&FOS_OVERWRITEPROMPT)!=0);
    static_assert((async_file_dialog::selection_options(file_dialog_kind::open_twab)&FOS_FILEMUSTEXIST)!=0);
    static_assert((async_file_dialog::selection_options(file_dialog_kind::folder)&FOS_PICKFOLDERS)!=0);
    const auto parent=std::filesystem::current_path()/L"Temp/product/build/twab-file-tests";
    std::filesystem::create_directories(parent);
    const auto directory=parent/(std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    require(std::filesystem::create_directory(directory),"TWAB test directory already exists");
    const auto path=directory/L"用户预设.twab";std::wstring saved;
    const std::string original="TWAB fixture UTF-8: \xE4\xB8\xAD\n";
    require(write_confirmed_preset_to(path.native(),original,saved).empty(),"Unicode Save As path failed");
    require(read(path)==original && saved==path.native(),"TWAB bytes or selected destination changed");
    require(!write_confirmed_preset_to(path.native(),"replacement",saved).empty(),"Save overwrote a file without consent");
    require(read(path)==original,"Rejected overwrite damaged the existing file");
    require(write_confirmed_preset_to(path.native(),"replacement",saved,true).empty() && read(path)=="replacement","Confirmed overwrite failed");
    require(!write_confirmed_preset_to((directory/L"wrong.txt").native(),original,saved).empty() && !std::filesystem::exists(directory/L"wrong.txt"),"A non-TWAB extension was accepted");
    const auto blocked=directory/L"blocked.twab";std::filesystem::create_directory(blocked);
    require(!write_confirmed_preset_to(blocked.native(),original,saved,true).empty() && std::filesystem::is_directory(blocked),"A failed publication did not preserve the destination");
    for(const auto& entry:std::filesystem::directory_iterator(directory))require(entry.path().extension()!=L".tmp","Failed publication leaked its staging file");
    generated_preset_workflow workflow;
    const auto generated=directory/L"confirmed.twab";
    require(!workflow.save_to(generated.native(),1,saved),"An unpreviewed candidate was saved");
    workflow.capture_requested(false,1);workflow.capture_completed(false,1);
    workflow.capture_requested(true,2);workflow.capture_completed(true,2);
    require(workflow.begin_generation(directory.native(),preview,false),"TWAB test generation did not start");
    for(unsigned i=0;i<1000 && workflow.generation_running();++i) {
        workflow.poll_generation([&](std::size_t index){return workflow.preview(index,4,[](const std::string&){return std::pair{true,0U};});});
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(!workflow.generation_running() && workflow.preview_index()==0,"The first generated candidate was not previewed");
    require(!workflow.save_to(generated.native(),4,saved) && !std::filesystem::exists(generated),"Saving skipped the live-pair confirmation");
    require(workflow.save_to(generated.native(),5,saved) && read(generated)==original,"A live preview did not save its original program");
    std::filesystem::remove_all(directory); // Only this uniquely created fixture.
}
