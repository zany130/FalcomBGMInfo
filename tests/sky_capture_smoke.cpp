// Synthetic D3D11 host. Unlike the plugin smoke test, it actually creates a
// swap chain (WARP on CI), and checks both creation paths and real presents.
#define NOMINMAX
#include <windows.h>
#include <iostream>
#include "../src/FalcomModernBGMInfo/sky_swapchain_capture.h"

static unsigned frames = 0;
static void Render(IDXGISwapChain*) { ++frames; }
static void Log(const std::string& line) { std::cout << line << '\n'; }

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    if (!sky_capture::install(Render, Log)) return 3;
    HWND window = CreateWindowExW(0, L"STATIC", L"Sky capture smoke",
        WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, nullptr, nullptr, nullptr, nullptr);
    if (!window) return 4;
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferCount = 2;
    desc.BufferDesc.Width = 320;
    desc.BufferDesc.Height = 240;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = window;
    desc.SampleDesc.Count = 1;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    IDXGISwapChain* chain = nullptr;
    ID3D11Device* device = nullptr;
    HRESULT hr = E_FAIL;
    if (std::strcmp(argv[1], "combined") == 0) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &desc, &chain, &device, nullptr, nullptr);
    } else if (std::strcmp(argv[1], "factory") == 0) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
        if (SUCCEEDED(hr)) {
            IDXGIFactory1* factory = nullptr;
            hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory));
            if (SUCCEEDED(hr)) {
                hr = factory->CreateSwapChain(device, &desc, &chain);
                factory->Release();
            }
        }
    }
    if (FAILED(hr) || !chain || !device) {
        std::cerr << "Graphics initialization failed: " << std::hex << hr << '\n';
        return 5;
    }
    if (sky_capture::captured.load() != chain) return 6;
    chain->Present(0, DXGI_PRESENT_TEST);
    if (frames != 0) return 7;
    chain->Present(0, 0); // not ready yet
    if (frames != 0) return 8;
    sky_capture::ready.store(true);
    chain->Present(0, DXGI_PRESENT_TEST);
    if (frames != 0) return 9;
    chain->Present(0, 0);
    if (frames != 1) return 10;
    chain->Release();
    device->Release();
    DestroyWindow(window);
    std::cout << "Real swap chain callback verified\n";
    return 0;
}
