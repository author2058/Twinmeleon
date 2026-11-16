#include "host_feature_lifetimes.hpp"

void FeatureLifetimeTest() {
    ngx_parameters::FeatureLifetimes source;
    auto first=source.Create(11),second=source.Create(22);
    auto recorded=first;
    const auto live=source.Snapshot();
    assert((live->ids==std::vector<unsigned long long>{11,22}));
    struct State {
        unsigned long long id=0;
        std::unique_ptr<unsigned> handle;
        unsigned calls=0;
        bool rejected=false;
    };
    ngx_host::FeatureStates<State> host;
    std::vector<unsigned long long> released;
    auto destroy=[&](State& state){released.push_back(state.id);state=State{};};
    host.Sync(live,destroy);
    auto& active=host.Active();const auto* active_address=&active;
    unsigned creates=0;unsigned* handles[2]{};
    ngx_parameters::Frame frame;frame.feature=ngx_abi::super_sampling;frame.feature_id=11;frame.lifetimes=live;
    const auto bytes=ngx_parameters::Encode(frame);
    ngx_parameters::FeatureLifetimeView cache;
    auto decoded=ngx_parameters::Decode(bytes,&cache);
    assert(ngx_parameters::Encode(decoded)==bytes);
    const auto* cached=cache.get();
    for(unsigned i=0;i<10000;++i) {
        const auto slot=i%2;const auto id=slot?22ull:11ull;
        assert(source.Snapshot()==live);
        assert(ngx_parameters::Decode(bytes,&cache).lifetimes.get()==cached);
        host.Sync(live,destroy);host.Select(id);
        assert(&host.Active()==active_address);
        if(!active.handle){active.id=id;active.handle=std::make_unique<unsigned>(++creates);handles[slot]=active.handle.get();}
        assert(active.handle.get()==handles[slot]);++active.calls;
        if(!slot)active.rejected=true;
        else assert(!active.rejected);
    }
    assert(creates==2 && released.empty() && host.Size()==2);
    host.Select(11);assert(active.calls==5000 && active.rejected);
    host.Select(22);assert(active.calls==5000 && !active.rejected);
    first.reset();assert(source.Snapshot()==live);host.Sync(source.Snapshot(),destroy);assert(released.empty());
    recorded.reset();const auto remaining=source.Snapshot();
    assert((remaining->ids==std::vector<unsigned long long>{22}) && remaining->generation>live->generation);
    host.Sync(remaining,destroy);
    assert((released==std::vector<unsigned long long>{11}) && host.Size()==1 && active.id==22 && active.calls==5000);
    Reject([&]{host.Select(11);});Reject([&]{host.Sync(live,destroy);});
    second.reset();host.Sync(source.Snapshot(),destroy);
    assert((released==std::vector<unsigned long long>{11,22}) && host.Size()==0 && !active.handle);
    host.Clear(destroy);assert(released.size()==2);
    auto invalid=bytes;invalid[invalid.size()-8]=11;Reject([&]{ngx_parameters::Decode(invalid);});
    invalid=bytes;invalid[invalid.size()-24]=1;Reject([&]{ngx_parameters::Decode(invalid,&cache);});
    auto third=source.Create(33);host.Sync(source.Snapshot(),destroy);host.Select(33);
    active.id=33;active.handle=std::make_unique<unsigned>(++creates);
    host.Clear(destroy);assert(released.back()==33 && !active.handle && host.Size()==0);
    host.SelectLocal();active.handle=std::make_unique<unsigned>(99);
    third.reset();host.Sync(source.Snapshot(),destroy);assert(host.Size()==1 && *active.handle==99);
    host.Clear(destroy);assert(released.back()==0 && !active.handle);
    std::cout<<"{\"featureLifetime\":true,\"alternatingCalls\":10000,\"nativeCreates\":2,\"switchReleases\":0,\"independentHistory\":true,\"inFlightLease\":true,\"retirement\":true,\"shutdownCleanup\":true,\"metadataReused\":true}"<<std::endl;
}
