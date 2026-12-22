#pragma once

#include <d3d11.h>
#include <dxgi1_4.h>
#include <atomic>
#include <string>
#include <intrin.h>
#include "graphics_pointer_hook.h"

// Diagnostic Sky-only route: observe the swap chain produced by the game,
// rather than constructing a second device/window/swap chain.
namespace sky_capture {
using FrameCallback = void(*)(IDXGISwapChain*);
using LogCallback = void(*)(const std::string&);
inline bgm_graphics::PointerHooks hooks;
inline FrameCallback render = nullptr;
inline LogCallback log = nullptr;
inline std::atomic<IDXGISwapChain*> captured{nullptr};
inline std::atomic<bool> ready{false};
inline thread_local unsigned presentDepth = 0;
using Present = HRESULT (WINAPI*)(IDXGISwapChain*, UINT, UINT);
using Present1 = HRESULT (WINAPI*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
struct PresentScope {
    bool outer = presentDepth++ == 0;
    ~PresentScope() { --presentDepth; }
};
inline void draw(IDXGISwapChain* chain, UINT flags, bool outer) {
    if (outer && !(flags & DXGI_PRESENT_TEST) && ready.load() && captured.load() == chain)
        render(chain);
}
inline HRESULT WINAPI on_present(IDXGISwapChain* chain, UINT interval, UINT flags) {
    auto original = hooks.original<Present>(bgm_graphics::vtable_slot(chain, 8));
    if (!original) return E_UNEXPECTED;
    PresentScope scope;
    draw(chain, flags, scope.outer);
    return original(chain, interval, flags);
}
inline HRESULT WINAPI on_present1(IDXGISwapChain1* chain, UINT interval, UINT flags,
                                  const DXGI_PRESENT_PARAMETERS* parameters) {
    auto original = hooks.original<Present1>(bgm_graphics::vtable_slot(chain, 22));
    if (!original) return E_UNEXPECTED;
    PresentScope scope;
    draw(chain, flags, scope.outer);
    return original(chain, interval, flags, parameters);
}
inline void capture(IDXGISwapChain* chain) {
    if (!chain) return;
    ID3D11Device* device = nullptr;
    if (FAILED(chain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&device))) || !device)
        return;
    device->Release();
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(chain->GetDesc(&desc)) || !desc.OutputWindow) return;
    DWORD process = 0;
    GetWindowThreadProcessId(desc.OutputWindow, &process);
    if (process != GetCurrentProcessId()) return;
    bool present = hooks.install(bgm_graphics::vtable_slot(chain, 8), reinterpret_cast<void*>(&on_present));
    IDXGISwapChain1* chain1 = nullptr;
    bool present1 = false;
    if (SUCCEEDED(chain->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&chain1))) && chain1) {
        // DXGI's inherited interfaces normally share their base pointer.
        // Only accept that identity here; avoid dispatching to the wrong object.
        if (static_cast<IDXGISwapChain*>(chain1) == chain)
            present1 = hooks.install(bgm_graphics::vtable_slot(chain1, 22), reinterpret_cast<void*>(&on_present1));
        chain1->Release();
    }
    if (present || present1) {
        captured.store(chain);
        log("Sky capture: real D3D11 swap chain acquired.");
    }
}
using CreateChain = HRESULT (WINAPI*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateHwndChain = HRESULT (WINAPI*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
inline bool is_host_caller(void* address) {
    HMODULE module = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(address), &module) &&
        module == GetModuleHandleW(nullptr);
}
inline thread_local unsigned factoryDepth = 0;
struct FactoryScope {
    bool outer = factoryDepth++ == 0;
    ~FactoryScope() { --factoryDepth; }
};
inline HRESULT WINAPI on_create_chain(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** chain) {
    auto original = hooks.original<CreateChain>(bgm_graphics::vtable_slot(factory, 10));
    if (!original) return E_UNEXPECTED;
    const bool gameCaller = is_host_caller(_ReturnAddress());
    FactoryScope scope;
    HRESULT hr = original(factory, device, desc, chain);
    if (gameCaller && scope.outer && SUCCEEDED(hr) && chain) capture(*chain);
    return hr;
}
inline HRESULT WINAPI on_create_hwnd_chain(IDXGIFactory2* factory, IUnknown* device, HWND window, const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output, IDXGISwapChain1** chain) {
    auto original = hooks.original<CreateHwndChain>(bgm_graphics::vtable_slot(factory, 15));
    if (!original) return E_UNEXPECTED;
    const bool gameCaller = is_host_caller(_ReturnAddress());
    FactoryScope scope;
    HRESULT hr = original(factory, device, window, desc, fullscreen, output, chain);
    if (gameCaller && scope.outer && SUCCEEDED(hr) && chain) capture(*chain);
    return hr;
}
inline void watch_factory(IUnknown* object) {
    if (!object) return;
    IDXGIFactory* factory = nullptr;
    if (SUCCEEDED(object->QueryInterface(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory))) && factory) {
        hooks.install(bgm_graphics::vtable_slot(factory, 10), reinterpret_cast<void*>(&on_create_chain));
        factory->Release();
    }
    IDXGIFactory2* factory2 = nullptr;
    if (SUCCEEDED(object->QueryInterface(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2))) && factory2) {
        hooks.install(bgm_graphics::vtable_slot(factory2, 10), reinterpret_cast<void*>(&on_create_chain));
        hooks.install(bgm_graphics::vtable_slot(factory2, 15), reinterpret_cast<void*>(&on_create_hwnd_chain));
        factory2->Release();
    }
}
inline void watch_device(ID3D11Device* device) {
    IDXGIDevice* dxgi = nullptr;
    if (!device || FAILED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) || !dxgi) return;
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter) {
        IDXGIFactory* factory = nullptr;
        if (SUCCEEDED(adapter->GetParent(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory))) && factory) {
            watch_factory(factory);
            factory->Release();
        }
        adapter->Release();
    }
    dxgi->Release();
}
inline void** deviceSlot = nullptr;
inline void** combinedSlot = nullptr;
inline void** factorySlots[3]{};
inline HRESULT WINAPI on_device(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
    const D3D_FEATURE_LEVEL* levels, UINT count, UINT sdk, ID3D11Device** device,
    D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    auto original = hooks.original<PFN_D3D11_CREATE_DEVICE>(deviceSlot);
    HRESULT hr = original(adapter, type, software, flags, levels, count, sdk, device, level, context);
    if (SUCCEEDED(hr) && device) watch_device(*device);
    return hr;
}
inline HRESULT WINAPI on_combined(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
    const D3D_FEATURE_LEVEL* levels, UINT count, UINT sdk, const DXGI_SWAP_CHAIN_DESC* desc,
    IDXGISwapChain** chain, ID3D11Device** device, D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    auto original = hooks.original<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(combinedSlot);
    HRESULT hr = original(adapter, type, software, flags, levels, count, sdk, desc, chain, device, level, context);
    if (SUCCEEDED(hr) && chain) capture(*chain);
    return hr;
}
template<int Index>
HRESULT WINAPI on_factory(REFIID iid, void** factory) {
    auto original = hooks.original<HRESULT(WINAPI*)(REFIID, void**)>(factorySlots[Index]);
    HRESULT hr = original(iid, factory);
    if (SUCCEEDED(hr) && factory) watch_factory(static_cast<IUnknown*>(*factory));
    return hr;
}
inline HRESULT WINAPI on_factory2(UINT flags, REFIID iid, void** factory) {
    auto original = hooks.original<HRESULT(WINAPI*)(UINT, REFIID, void**)>(factorySlots[2]);
    HRESULT hr = original(flags, iid, factory);
    if (SUCCEEDED(hr) && factory) watch_factory(static_cast<IUnknown*>(*factory));
    return hr;
}
inline bool install(FrameCallback callback, LogCallback logger) {
    render = callback;
    log = logger;
    auto host = GetModuleHandleW(nullptr);
    bool installed = false;
    auto add = [&](void**& slot, const char* library, const char* name, void* replacement) {
        slot = bgm_graphics::find_import(host, library, name);
        if (slot && hooks.install(slot, replacement)) {
            installed = true;
            log(std::string("Sky capture: intercepted host import ") + name);
        }
    };
    add(deviceSlot, "d3d11.dll", "D3D11CreateDevice", reinterpret_cast<void*>(&on_device));
    add(combinedSlot, "d3d11.dll", "D3D11CreateDeviceAndSwapChain", reinterpret_cast<void*>(&on_combined));
    add(factorySlots[0], "dxgi.dll", "CreateDXGIFactory", reinterpret_cast<void*>(&on_factory<0>));
    add(factorySlots[1], "dxgi.dll", "CreateDXGIFactory1", reinterpret_cast<void*>(&on_factory<1>));
    add(factorySlots[2], "dxgi.dll", "CreateDXGIFactory2", reinterpret_cast<void*>(&on_factory2));
    return installed;
}
}
