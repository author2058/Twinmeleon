#include "../src/core/build_identity.hpp"
#include <iostream>
#include <stdexcept>
using namespace twinmeleon::build_identity;
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
int main(int argc,char** argv){try{
    const auto actual=parse(R"({"format":1,"version":"0.4.0","build":1001,"commit":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","dirty":false})");
    require(actual.has_value(),"Valid identity rejected");
    require(actual->label()=="0.4.0-build1001","Internal build label differs");
    auto dirty=*actual;dirty.dirty=true;require(dirty.label()=="0.4.0-build1001-dirty","Dirty label missing");
    require(!parse("{   ")&&!parse(R"({"format":1,"version":"0.4.0","build":1000})"),"Malformed identity accepted");
    require(text(R"({"nested":{"version":"9.9.9"},"version":"0.4.0"})","version")=="0.4.0","Nested identity escaped its owner");
    const std::string base=R"({"format":2,"version":"0.4.0","build":1019,"dirty":false,"componentBuilds":{"addon":1001,"host":1001},"release":")";
    require(select_label(*actual,actual,base+"beta2\"}")=="0.4.0-beta2","Matching beta was not selected");
    require(select_label(*actual,actual,base+"final\"}")=="0.4.0-final","Matching final was not selected");
    require(select_label(dirty,actual,base+"final\"}")==dirty.label(),"Publication metadata hid a dirty binary");
    require(select_label(*actual,actual,base+"\"}")=="0.4.0-build1019","Internal package build was not selected");
    auto replaced=*actual;replaced.build=1002;
    require(select_label(replaced,actual,base+"final\"}")==replaced.label(),"An old manifest overrode a replaced addon");
    require(select_label(*actual,replaced,base+"final\"}")==actual->label(),"An old manifest overrode a replaced host");
    require(release_name("beta10")&&release_name("final")&&!release_name("beta0")&&!release_name("Beta1"),"Release syntax differs");
    require(own().has_value(),"Build identity was not embedded in the executable");
    require(argc==2,"Expected own executable path");
    const auto file=read_file(std::filesystem::path(argv[1]));
    require(file&&file->build==own()->build&&file->commit==own()->commit,"File and loaded-image identity differ");
    std::cout<<"Build identity parsing, publication matching and embedded resource passed: "<<own()->label()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
