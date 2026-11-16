#pragma once

namespace ngx_driver::shutdown_result {
inline thread_local unsigned ignored=0;
inline thread_local unsigned* requested=nullptr;
// A public device-only interceptor may discard RDX. Carry our result slot
// independently and restore it at the actual driver boundary.
struct Scope {
    unsigned* previous=requested;
    explicit Scope(unsigned* output){requested=output;}
    ~Scope(){requested=previous;}
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
inline unsigned* Destination(unsigned* fallback=&ignored){return requested?requested:fallback;}
}
