#include "../src/discovery/d3d12_command_context_identity.hpp"
#include <map>
#include <iostream>
#include <stdexcept>

struct Object {unsigned identity;bool live=true;unsigned queries=0;};
struct Context {unsigned recording_identity=0;unsigned binding=0;};
int main() {
    try {
        std::map<Object*,Context> contexts;
        auto resolve=[](Object* value) {
            if(!value->live)throw std::runtime_error("Queried a retired command list");
            ++value->queries;return value->identity;
        };
        Object retired{1},current{2},facade{2},unknown{3};
        auto& first=twinmeleon::d3d12_command_context_identity::remember(contexts,&retired,resolve);
        first.binding=17;
        twinmeleon::d3d12_command_context_identity::remember(contexts,&retired,resolve);
        if(retired.queries!=1 || first.binding!=17)throw std::runtime_error("Repeated metadata updates queried COM again");
        retired.live=false;
        auto& second=twinmeleon::d3d12_command_context_identity::remember(contexts,&current,resolve);
        second.binding=29;
        const auto exact=twinmeleon::d3d12_command_context_identity::find(contexts,&current,resolve);
        if(exact==contexts.end() || exact->second.binding!=29 || current.queries!=1)
            throw std::runtime_error("Exact identity lookup changed the recording");
        const auto alias=twinmeleon::d3d12_command_context_identity::find(contexts,&facade,resolve);
        if(alias==contexts.end() || alias->second.binding!=29 || facade.queries!=1 || retired.queries!=1)
            throw std::runtime_error("Facade lookup queried historical objects or lost its bindings");
        if(twinmeleon::d3d12_command_context_identity::find(contexts,&unknown,resolve)!=contexts.end() || retired.queries!=1)
            throw std::runtime_error("Missing identity lookup touched a retired object");
        contexts.erase(&retired);retired={4};
        const auto& reused=twinmeleon::d3d12_command_context_identity::remember(contexts,&retired,resolve);
        if(reused.recording_identity!=4 || reused.binding || retired.queries!=1)
            throw std::runtime_error("Retired address reuse retained the old recording");
        std::cout<<"{\"commandContextIdentity\":true,\"retiredKeysNeverQueried\":true,\"facadeBindingsPreserved\":true,\"singleLiveResolution\":true,\"addressReuseReset\":true}\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
