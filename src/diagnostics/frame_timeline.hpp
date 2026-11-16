#pragma once
#include <windows.h>
#include <evntrace.h>
#include <TraceLoggingProvider.h>
#include <atomic>
#include <cstdint>
#include <stdexcept>
#include <string>
#pragma comment(lib,"advapi32.lib")

// 2026-10-17 15:27 Asia/Taipei. Explicit ETW experiment only: no own files,
// polling thread, frame readback or changed graphics synchronization.
namespace twinmeleon::frame_timeline {
struct Context {std::uint64_t source=0,transport=0;unsigned stage=0;int lane=-1;};
inline thread_local Context context;
inline std::atomic<bool> configured=false;
inline TraceLoggingHProvider Provider() {
    TRACELOGGING_DEFINE_PROVIDER_STORAGE(storage,"Twinmeleon.FrameTimeline",
        (0xb6a77ad5,0xfd01,0x44da,0xa5,0x6a,0x79,0xb2,0x95,0x7a,0x3f,0x31));
    struct Registration {
        TraceLoggingHProvider provider;
        explicit Registration(TraceLoggingHProvider value):provider(value) {
            const auto result=TraceLoggingRegister(provider);
            if(result!=ERROR_SUCCESS)throw std::runtime_error("Timeline ETW registration error="+std::to_string(result));
        }
        ~Registration(){TraceLoggingUnregister(provider);}
    };
    static Registration registration(&storage);
    return &storage;
}
inline void Configure(bool enabled) {configured=enabled;if(enabled)Provider();}
inline bool Active() {
    return configured.load(std::memory_order_relaxed)
        && TraceLoggingProviderEnabled(Provider(),TRACE_LEVEL_INFORMATION,1);
}
inline std::int64_t Now(){LARGE_INTEGER value{};QueryPerformanceCounter(&value);return value.QuadPart;}
inline std::int64_t Frequency(){static const auto value=[] {LARGE_INTEGER result{};QueryPerformanceFrequency(&result);return result.QuadPart;}();return value;}
inline void SetContext(std::uint64_t source,std::uint64_t transport,unsigned stage,int lane=-1) {context={source,transport,stage,lane};}
class LaneContext {
    Context previous_;
public:
    explicit LaneContext(int lane):previous_(context){context.lane=lane;}
    ~LaneContext(){context=previous_;}
};
struct Stamp {std::int64_t start=0;Context owner;};
inline Stamp Begin(){return Active()?Stamp{Now(),context}:Stamp{};}
inline void End(const Stamp& stamp,const char* name,std::uint64_t value=0,std::uint64_t object=0) {
    if(!stamp.start || !Active())return;
    const auto end=Now();auto provider=Provider();
    TraceLoggingWrite(provider,"Scope",TraceLoggingLevel(TRACE_LEVEL_INFORMATION),TraceLoggingKeyword(1),
        TraceLoggingString(name,"Name"),TraceLoggingInt64(stamp.start,"StartQpc"),TraceLoggingInt64(end,"EndQpc"),
        TraceLoggingInt64(Frequency(),"Frequency"),TraceLoggingUInt64(stamp.owner.source,"Source"),
        TraceLoggingUInt64(stamp.owner.transport,"Transport"),TraceLoggingUInt32(stamp.owner.stage,"Stage"),
        TraceLoggingInt32(stamp.owner.lane,"Lane"),TraceLoggingUInt64(value,"Value"),TraceLoggingUInt64(object,"Object"));
}
class Scope {
    Stamp stamp_;const char* name_;std::uint64_t value_,object_;
public:
    explicit Scope(const char* name,std::uint64_t value=0,std::uint64_t object=0):stamp_(Begin()),name_(name),value_(value),object_(object){}
    ~Scope(){End(stamp_,name_,value_,object_);}
};
inline void Mark(const char* name,std::uint64_t value=0,std::uint64_t object=0) {
    if(!Active())return;auto provider=Provider();
    TraceLoggingWrite(provider,"Boundary",TraceLoggingLevel(TRACE_LEVEL_INFORMATION),TraceLoggingKeyword(1),
        TraceLoggingString(name,"Name"),TraceLoggingInt64(Now(),"Qpc"),TraceLoggingInt64(Frequency(),"Frequency"),
        TraceLoggingUInt64(context.source,"Source"),TraceLoggingUInt64(context.transport,"Transport"),
        TraceLoggingUInt32(context.stage,"Stage"),TraceLoggingInt32(context.lane,"Lane"),
        TraceLoggingUInt64(value,"Value"),TraceLoggingUInt64(object,"Object"));
}
inline void Gpu(const char* name,double start,double end,std::uint64_t queue,const Context& owner) {
    if(!Active())return;auto provider=Provider();
    TraceLoggingWrite(provider,"GpuSpan",TraceLoggingLevel(TRACE_LEVEL_INFORMATION),TraceLoggingKeyword(1),
        TraceLoggingString(name,"Name"),TraceLoggingFloat64(start,"StartQpc"),TraceLoggingFloat64(end,"EndQpc"),
        TraceLoggingInt64(Frequency(),"Frequency"),TraceLoggingUInt64(queue,"Queue"),
        TraceLoggingUInt64(owner.source,"Source"),TraceLoggingUInt64(owner.transport,"Transport"),
        TraceLoggingUInt32(owner.stage,"Stage"),TraceLoggingInt32(owner.lane,"Lane"));
}
}
