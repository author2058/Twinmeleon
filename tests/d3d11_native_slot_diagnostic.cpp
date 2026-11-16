#define NOMINMAX
#include <Windows.h>
#include <d3d11_4.h>
#include <wrl/client.h>
#include <d3dcompiler.h>
#include "../src/discovery/d3d11_native_entry_hooks.hpp"

#include <array>
#include <cstdlib>
#include <iostream>

extern "C" MH_STATUS WINAPI TwmnDual_MH_Initialize();
extern "C" MH_STATUS WINAPI TwmnDual_MH_Uninitialize();
extern "C" MH_STATUS WINAPI TwmnDual_MH_CreateHook(LPVOID, LPVOID, LPVOID *);
extern "C" MH_STATUS WINAPI TwmnDual_MH_EnableHook(LPVOID);

namespace
{
using Microsoft::WRL::ComPtr;
using dispatch_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, UINT, UINT, UINT);
dispatch_fn original_dispatch = nullptr;
using isolated_fn = int(WINAPI *)(int);
isolated_fn isolated_original = nullptr;
volatile LONG isolated_salt = 2;

__declspec(noinline) int WINAPI isolated_entry(int value)
{
    return value + InterlockedCompareExchange(&isolated_salt, 2, 2);
}

int WINAPI isolated_marker(int value)
{
    return isolated_original(value) + 11;
}

void check_isolated_hook(MH_STATUS status)
{
    if (status != MH_OK)
    {
        std::cerr << "Dual NR hook isolation: " << MH_StatusToString(status) << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void begin_isolated_hook()
{
    check_isolated_hook(TwmnDual_MH_Initialize());
    void *trampoline = nullptr;
    check_isolated_hook(TwmnDual_MH_CreateHook(reinterpret_cast<void *>(&isolated_entry),
        reinterpret_cast<void *>(&isolated_marker), &trampoline));
    isolated_original = reinterpret_cast<isolated_fn>(trampoline);
    check_isolated_hook(TwmnDual_MH_EnableHook(reinterpret_cast<void *>(&isolated_entry)));
    if (isolated_entry(1) != 14)
        std::exit(EXIT_FAILURE);
}

void STDMETHODCALLTYPE dispatch_marker(ID3D11DeviceContext *context, UINT x, UINT y, UINT z)
{
    original_dispatch(context, x, y, z);
}

void check(HRESULT result, const char *operation)
{
    if (FAILED(result))
    {
        std::cerr << operation << " failed: 0x" << std::hex << result << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void inspect(ID3D11DeviceContext *context, const char *phase)
{
    void **table = *reinterpret_cast<void ***>(context);
    const auto module = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"d3d11.dll"));
    std::cout << "Native D3D11 table: phase=" << phase << " context=" << context
              << " table=" << table
              << " marker_intact=" << (table[41] == reinterpret_cast<void *>(&dispatch_marker));
    for (const auto index : std::array{8U, 12U, 33U, 41U, 47U, 67U, 68U, 69U, 71U})
        std::cout << " [slot=" << std::dec << index << " value=" << table[index]
                  << " d3d11_relative=0x" << std::hex
                  << (reinterpret_cast<std::uintptr_t>(table[index]) - module) << ']';
    std::cout << std::dec << '\n';
}

dispatch_fn stable_original = nullptr;
unsigned int stable_dispatches = 0;

void STDMETHODCALLTYPE stable_dispatch_marker(ID3D11DeviceContext *context, UINT x, UINT y, UINT z)
{
    ++stable_dispatches;
    twinmeleon::d3d11_native_diagnostic::original_entry(stable_original)(context, x, y, z);
}

bool stable_entry_test()
{
    // The source library is active before the core begins its own diagnostic.
    begin_isolated_hook();
    namespace hooks = twinmeleon::d3d11_native_diagnostic;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = {};
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, &level, &context), "D3D11CreateDevice");
    ComPtr<ID3DBlob> bytecode, errors;
    constexpr char source[] = "[numthreads(1,1,1)] void main(uint3 id:SV_DispatchThreadID) {}";
    check(D3DCompile(source, sizeof(source) - 1, nullptr, nullptr, nullptr, "main", "cs_5_0",
        0, 0, &bytecode, &errors), "D3DCompile");
    ComPtr<ID3D11ComputeShader> shader;
    check(device->CreateComputeShader(bytecode->GetBufferPointer(), bytecode->GetBufferSize(),
        nullptr, &shader), "CreateComputeShader");
    ComPtr<ID3D11Multithread> multithread;
    check(context.As(&multithread), "ID3D11Multithread");
    std::string error;
    if (!hooks::begin(error))
    {
        std::cerr << error << '\n';
        std::exit(EXIT_FAILURE);
    }
    for (unsigned int iteration = 0; iteration < 12; ++iteration)
    {
        multithread->SetMultithreadProtected(iteration % 2 == 0 ? TRUE : FALSE);
        context->ClearState();
        context->Flush();
        context->CSSetShader(shader.Get(), nullptr, 0);
        void *entry = (*reinterpret_cast<void ***>(context.Get()))[41];
        using route = hooks::entry_route<&stable_dispatch_marker>;
        if (!route::install(entry, stable_original, error) || !hooks::apply(error))
        {
            std::cerr << error << '\n';
            std::exit(EXIT_FAILURE);
        }
        context->Dispatch(1, 1, 1);
        if (stable_dispatches != iteration + 1)
        {
            std::cerr << "Native entry lost or duplicated: " << stable_dispatches << '\n';
            std::exit(EXIT_FAILURE);
        }
        std::cout << "Native stable entry: iteration=" << iteration
                  << " protected=" << multithread->GetMultithreadProtected()
                  << " implementations=" << route::count
                  << " dispatches=" << stable_dispatches << '\n';
    }
    if (!hooks::stop(error))
    {
        std::cerr << error << '\n';
        std::exit(EXIT_FAILURE);
    }
    context->Dispatch(1, 1, 1);
    if (stable_dispatches != 12)
        std::exit(EXIT_FAILURE);
    std::cout << "Native stable entry forwarding/deduplication/cleanup passed.\n";
    if (isolated_entry(1) != 14)
    {
        std::cerr << "Core hook cleanup removed the dual NR hook.\n";
        std::exit(EXIT_FAILURE);
    }
    check_isolated_hook(TwmnDual_MH_Uninitialize());
    if (isolated_entry(1) != 3)
        std::exit(EXIT_FAILURE);
    std::cout << "Unified add-on hook initialization/cleanup isolation passed.\n";
    return true;
}
} // namespace

bool run_d3d11_native_slot_diagnostic()
{
    wchar_t enabled[2] = {};
    if (GetEnvironmentVariableW(L"TWMN_TEST_D3D11_NATIVE_ENTRIES", enabled, 2) == 1 && enabled[0] == L'1')
        return stable_entry_test();
    if (GetEnvironmentVariableW(L"TWMN_TEST_D3D11_NATIVE_SLOTS", enabled, 2) != 1 || enabled[0] != L'1')
        return false;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = {};
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, &level, &context), "D3D11CreateDevice");
    ComPtr<ID3D11Device1> device1;
    ComPtr<ID3D11DeviceContext1> context1;
    check(device.As(&device1), "ID3D11Device1");
    check(context.As(&context1), "ID3D11DeviceContext1");
    inspect(context.Get(), "created");
    ComPtr<ID3D11Multithread> multithread;
    check(context.As(&multithread), "ID3D11Multithread");
    multithread->SetMultithreadProtected(TRUE);
    inspect(context.Get(), "after-multithread-TRUE");
    multithread->SetMultithreadProtected(FALSE);
    inspect(context.Get(), "after-multithread-FALSE");

    // Only this private test context is patched. No game, ReShade, OptiScaler,
    // swap chain or graphics work is required to observe runtime table changes.
    void **table = *reinterpret_cast<void ***>(context.Get());
    DWORD previous = 0, ignored = 0;
    if (!VirtualProtect(table + 41, sizeof(void *), PAGE_READWRITE, &previous))
        std::exit(EXIT_FAILURE);
    original_dispatch = reinterpret_cast<dispatch_fn>(table[41]);
    InterlockedExchangePointer(table + 41, reinterpret_cast<void *>(&dispatch_marker));
    if (!VirtualProtect(table + 41, sizeof(void *), previous, &ignored))
        std::exit(EXIT_FAILURE);
    inspect(context.Get(), "marker-installed");
    context->ClearState();
    inspect(context.Get(), "after-ClearState");
    context->PSSetShaderResources(0, 0, nullptr);
    inspect(context.Get(), "after-PSSetShaderResources");
    context->Flush();
    inspect(context.Get(), "after-Flush");

    ComPtr<ID3DDeviceContextState> state, captured;
    check(device1->CreateDeviceContextState(0, &level, 1, D3D11_SDK_VERSION,
        __uuidof(ID3D11Device1), nullptr, &state), "CreateDeviceContextState");
    inspect(context.Get(), "after-CreateDeviceContextState");
    context1->SwapDeviceContextState(state.Get(), &captured);
    inspect(context.Get(), "after-SwapDeviceContextState");
    context1->SwapDeviceContextState(captured.Get(), nullptr);
    inspect(context.Get(), "after-state-restore");
    multithread->SetMultithreadProtected(TRUE);
    inspect(context.Get(), "final-multithread-TRUE");
    return true;
}
