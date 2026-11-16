#pragma once
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <atomic>
#include <future>
#include <memory>
#include <filesystem>
#include <stdexcept>

namespace twinmeleon::ui {
enum class file_dialog_kind { folder,open_twab,save_twab };
class shell_dialog_error:public std::runtime_error {
public:
    shell_dialog_error(HRESULT result,const char* operation):std::runtime_error(std::string(operation)+": HRESULT="+std::to_string(static_cast<unsigned long>(result))){}
};
// The shell UI owns an independent STA and no game HWND. Cross-thread window
// ownership can re-enter the game's rendering callback and deadlock it.
class async_file_dialog {
    struct state {std::atomic<HWND> window{};std::atomic<bool> cancel{};};
    std::shared_ptr<state> state_=std::make_shared<state>();
    std::future<std::filesystem::path> future_;
    static void check(HRESULT result,const char* operation) {if(FAILED(result))throw shell_dialog_error(result,operation);}
    class events final:public IFileDialogEvents {
        state& state_;
        void remember(IFileDialog* dialog) {
            Microsoft::WRL::ComPtr<IOleWindow> window;
            if(SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&window)))) {
                HWND hwnd=nullptr;if(SUCCEEDED(window->GetWindow(&hwnd))){state_.window=hwnd;if(state_.cancel)PostMessageW(hwnd,WM_CLOSE,0,0);}
            }
        }
    public:
        explicit events(state& value):state_(value){}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** object)override {
            if(!object)return E_POINTER;
            if(iid==__uuidof(IUnknown)||iid==__uuidof(IFileDialogEvents)){*object=static_cast<IFileDialogEvents*>(this);AddRef();return S_OK;}
            *object=nullptr;return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef()override{return 1;}
        ULONG STDMETHODCALLTYPE Release()override{return 1;}
        HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog* dialog)override{remember(dialog);return S_OK;}
        HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog* dialog,IShellItem*)override{remember(dialog);return S_OK;}
        HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog* dialog)override{remember(dialog);return S_OK;}
        HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog* dialog)override{remember(dialog);return S_OK;}
        HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog*,IShellItem*,FDE_SHAREVIOLATION_RESPONSE* response)override{*response=FDESVR_DEFAULT;return S_OK;}
        HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog* dialog)override{remember(dialog);return S_OK;}
        HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog*,IShellItem*,FDE_OVERWRITE_RESPONSE* response)override{*response=FDEOR_DEFAULT;return S_OK;}
    };
    static std::filesystem::path choose(const std::shared_ptr<state>& state,const std::filesystem::path& initial,file_dialog_kind kind,bool chinese) {
        check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"File dialog apartment");
        struct apartment {~apartment(){CoUninitialize();}} apartment_scope;
        Microsoft::WRL::ComPtr<IFileDialog> dialog;
        check(CoCreateInstance(kind==file_dialog_kind::save_twab?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)),"File dialog creation");
        FILEOPENDIALOGOPTIONS options{};check(dialog->GetOptions(&options),"File dialog options");
        check(dialog->SetOptions(options|selection_options(kind)),"File selection options");
        if(kind!=file_dialog_kind::folder) {
            const COMDLG_FILTERSPEC type{L"Twinmeleon AB preset (*.twab)",L"*.twab"};
            check(dialog->SetFileTypes(1,&type),"TWAB file type");check(dialog->SetFileTypeIndex(1),"TWAB file type selection");
            check(dialog->SetDefaultExtension(L"twab"),"TWAB extension");
            check(dialog->SetTitle(kind==file_dialog_kind::save_twab?(chinese?L"保存 Twinmeleon 预设":L"Save Twinmeleon preset"):(chinese?L"选择本地 TWAB":L"Choose local TWAB")),"TWAB dialog title");
            if(kind==file_dialog_kind::save_twab)check(dialog->SetFileName(L"MyEffect.twab"),"TWAB initial file name");
        }
        if(!initial.empty()) {
            Microsoft::WRL::ComPtr<IShellItem> folder;
            check(SHCreateItemFromParsingName(initial.c_str(),nullptr,IID_PPV_ARGS(&folder)),"File dialog initial folder");
            check(dialog->SetFolder(folder.Get()),"File dialog initial location");
        }
        events observed(*state);DWORD cookie=0;check(dialog->Advise(&observed,&cookie),"File dialog events");
        const auto shown=state->cancel?HRESULT_FROM_WIN32(ERROR_CANCELLED):dialog->Show(nullptr);
        state->window=nullptr;const auto unadvised=dialog->Unadvise(cookie);
        if(shown!=HRESULT_FROM_WIN32(ERROR_CANCELLED))check(shown,"File selection");
        check(unadvised,"File dialog events release");
        if(shown==HRESULT_FROM_WIN32(ERROR_CANCELLED))return {};
        Microsoft::WRL::ComPtr<IShellItem> selected;check(dialog->GetResult(&selected),"Selected file item");
        PWSTR name=nullptr;check(selected->GetDisplayName(SIGDN_FILESYSPATH,&name),"Selected file path");
        const std::filesystem::path path(name);CoTaskMemFree(name);
        if(kind!=file_dialog_kind::folder && _wcsicmp(path.extension().c_str(),L".twab")!=0)throw shell_dialog_error(E_INVALIDARG,"TWAB extension contract");
        return path;
    }
public:
    static constexpr FILEOPENDIALOGOPTIONS selection_options(file_dialog_kind kind) {
        return FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|
            (kind==file_dialog_kind::folder?FOS_PICKFOLDERS:kind==file_dialog_kind::save_twab?FOS_STRICTFILETYPES|FOS_OVERWRITEPROMPT|FOS_NOREADONLYRETURN:FOS_FILEMUSTEXIST);
    }
    ~async_file_dialog(){cancel();}
    bool active()const{return future_.valid();}
    bool ready(){return active()&&future_.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;}
    void start(const std::filesystem::path& initial,file_dialog_kind kind=file_dialog_kind::folder,bool chinese=false) {
        if(active())throw std::logic_error("A file dialog is already active");
        state_->cancel=false;future_=std::async(std::launch::async,choose,state_,initial,kind,chinese);
    }
    std::filesystem::path take(){return future_.get();}
    void cancel(){state_->cancel=true;if(const auto window=state_->window.load())PostMessageW(window,WM_CLOSE,0,0);}
};
}
