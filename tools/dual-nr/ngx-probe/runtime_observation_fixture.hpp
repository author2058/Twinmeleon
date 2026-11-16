#pragma once
#include <cstdint>
struct ObservationFixtureState {
    unsigned attaches=0,entry_mode=0;
    bool source_api_at_load=false;
    unsigned registrations=0,subscriptions=0,unsubscriptions=0,unregistrations=0;
    unsigned initializations=0,allocations=0,capabilities=0,creations=0,evaluations=0,releases=0,destroys=0,shutdowns=0;
    void* module=nullptr;
    void* callback=nullptr;
    void* list=nullptr;
    unsigned event=0,feature=0;
    unsigned present_calls=0,present_dirty=0;
    void* present_queue=nullptr;
    void* present_swapchain=nullptr;
    unsigned runtime_calls=0,effects_calls=0,device_calls=0;
    void* runtime_object=nullptr;
};
