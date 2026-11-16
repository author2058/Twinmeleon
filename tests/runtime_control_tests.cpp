#include "../src/control/windows_mailbox.hpp"
#include "../src/control/layout_patch.hpp"
#include <fstream>
#include <iostream>

using namespace twinmeleon::control;
void require(bool result,const char* message){if(!result)throw std::runtime_error(message);}
template<class F> void rejected(F action,const char* expected) {
    try{action();}catch(const command_error& error){require(std::string(error.what()).find(expected)!=std::string::npos,"Wrong rejection reason");return;}
    throw std::runtime_error("Invalid request was accepted");
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==3 && std::wstring_view(argv[1])==L"--serve") {
            windows_mailbox server;server.open();
            {std::ofstream ready(argv[2],std::ios::binary);ready<<"{\"pid\":"<<GetCurrentProcessId()<<"}";}
            const auto started=GetTickCount64();
            while(GetTickCount64()-started<30000) {
                if(const auto text=server.receive()) {
                    const auto request=parse(*text);
                    if(request.operation=="test-stop"){server.send(response(request,"completed","{}"));return 0;}
                    if(request.operation=="test-error")server.send(response(request,"error","{}","sentinel original failure"));
                    else {
                        std::string result="{\"arguments\":{";bool first=true;
                        for(const auto& [key,value]:request.arguments){if(!first)result+=',';first=false;result+=json_string(key)+":"+json_string(value);}
                        result+="},\"plugins\":{\"changing\":false,\"failed\":false}}";
                        server.send(response(request,"applied",result));
                    }
                }else Sleep(1);
            }
            throw std::runtime_error("Mailbox fixture was not stopped by its client");
        }
        const std::string prefix="format=1\nid=0123456789abcdef0123456789abcdef\noperation=layout\n";
        const auto request=parse(prefix+"player=full_b\nwipe=0\nlabels=0\ndivider=0\n");
        const layout_patch patch(request);
        require(patch.player==twinmeleon::ui::layout::full_b && patch.wipe==0.0F && patch.labels==false && patch.divider==0U,"Zero-valued options were dropped");
        require(json_string("\"\\\n\t")=="\"\\\"\\\\\\u000a\\u0009\"","JSON error escaping is not lossless");
        rejected([&]{parse(prefix+"wipe=0.5\nwipe=0.6\n");},"Duplicate");
        rejected([&]{parse("\xef\xbb\xbf"+prefix);},"without BOM");
        rejected([&]{parse("format=2\nid=x\noperation=status\n");},"format");
        rejected([&]{parse("format=1\nid=x\noperation=status\n");},"UUID");
        rejected([&]{layout_patch invalid(parse(prefix+"player=follow\n"));},"follow itself");
        rejected([&]{layout_patch invalid(parse(prefix+"player=full_b\ndivider=1.5\n"));},"whole number");
        rejected([&]{layout_patch invalid(parse(prefix+"wipe=nan\n"));},"finite");
        rejected([&]{layout_patch invalid(parse(prefix+"wipe=1.01\n"));},"range");
        rejected([&]{layout_patch invalid(parse(prefix+"labels=yes\n"));},"0 or 1");
        rejected([&]{layout_patch invalid(parse(prefix+"extra=value\n"));},"Unknown");
        require(sizeof(mailbox_wire)==131096,"Wire offsets differ from the client contract");
        require(response(request,"error","{}","cause\nnext").find("cause\\u000anext")!=std::string::npos,"Response lost original diagnostic text");
        std::cout<<"Runtime control: 14 checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
