#include "frames.h"
#ifdef HUG_NATIVE
#include <d3d11.h>
#include <roapi.h>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <condition_variable>
#include <mutex>

namespace hug {
using namespace winrt;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
using namespace std::chrono_literals;
namespace {
struct Apartment {
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(hr)) RoUninitialize(); }
};
// FrameArrived does not map textures, encode, or queue work. Keep just the newest GPU frame.
struct Slot {
    std::mutex lock;
    std::condition_variable changed;
    Direct3D11CaptureFrame latest{nullptr};
    void push(const Direct3D11CaptureFramePool &pool) noexcept {
        try {
            auto next = pool.TryGetNextFrame();
            if (!next) return;
            {
                std::lock_guard guard(lock);
                latest = std::move(next);
            }
            changed.notify_one();
        } catch (...) { /* Closing a pool may race the last notification. */ }
    }
};
}
struct WindowFrames::Stream {
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> staging;
    IDirect3DDevice runtime{nullptr};
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    std::shared_ptr<Slot> slot;
    winrt::Windows::Graphics::SizeInt32 size{};
    HWND bound{};
    QRect area;

    explicit Stream(const Target &target) : bound(target.window), area(target.area) {
        if (!GraphicsCaptureSession::IsSupported()) throw hresult_not_implemented();
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            device.put(), nullptr, context.put()));
        auto dxgi = device.as<IDXGIDevice>();
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),
            reinterpret_cast<::IInspectable **>(put_abi(runtime))));
        auto factory = get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        check_hresult(factory->CreateForWindow(bound, guid_of<GraphicsCaptureItem>(), put_abi(item)));
        size = item.Size();
        if (size.Width <= 0 || size.Height <= 0 || int64_t(size.Width)*size.Height > 18000000)
            throw hresult_invalid_argument();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = area.width(); desc.Height = area.height();
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
    }
    void open() {
        close();
        slot = std::make_shared<Slot>();
        pool = Direct3D11CaptureFramePool::CreateFreeThreaded(runtime,
            DirectXPixelFormat::B8G8R8A8UIntNormalized, 3, size);
        pool.FrameArrived([sink=slot](auto const &sender, auto const &) { sink->push(sender); });
        session = pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        session.StartCapture();
    }
    void close() noexcept {
        try { if (session) session.Close(); } catch (...) {}
        session = nullptr;
        slot.reset();
        try { if (pool) pool.Close(); } catch (...) {}
        pool = nullptr;
    }
    ~Stream() { close(); }

    QImage read(const Target &target, const std::atomic_bool &stopped) {
        if (target.window != bound || area != target.area) return {};
        // SystemRelativeTime uses QPC. Never reuse a pre-approval frame for verification.
        LARGE_INTEGER tick{}, freq{};
        QueryPerformanceCounter(&tick); QueryPerformanceFrequency(&freq);
        const auto minimum = tick.QuadPart / freq.QuadPart * 10000000 +
                             tick.QuadPart % freq.QuadPart * 10000000 / freq.QuadPart;
        Direct3D11CaptureFrame frame{nullptr};
        for (int attempt = 0; attempt < 2 && !frame; ++attempt) {
            if (stopped || !target.current()) return {};
            // Static windows may not emit another frame. Restart only the same window's session.
            const bool restart = !session || attempt;
            if (restart) open();
            auto deadline = std::chrono::steady_clock::now() + (restart ? 1000ms : 150ms);
            std::unique_lock guard(slot->lock);
            while (!stopped && std::chrono::steady_clock::now() < deadline) {
                if (!slot->changed.wait_for(guard, 30ms, [&] { return bool(slot->latest); })) continue;
                auto candidate = std::exchange(slot->latest, nullptr);
                if (candidate.SystemRelativeTime().count() >= minimum) { frame = std::move(candidate); break; }
            }
        }
        if (!frame || stopped || !target.current()) return {};
        auto dimensions = frame.ContentSize();
        RECT bounds{};
        if (dimensions.Width != size.Width || dimensions.Height != size.Height ||
            FAILED(DwmGetWindowAttribute(bound, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) ||
            bounds.right-bounds.left != size.Width || bounds.bottom-bounds.top != size.Height) return {};
        const auto crop = area.translated(-bounds.left, -bounds.top);
        if (!QRect(0,0,size.Width,size.Height).contains(crop)) return {};
        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture;
        check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
        const D3D11_BOX box{UINT(crop.x()), UINT(crop.y()), 0, UINT(crop.right()+1), UINT(crop.bottom()+1), 1};
        context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, texture.get(), 0, &box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        auto image = QImage(static_cast<const uchar *>(mapped.pData), area.width(), area.height(),
                            mapped.RowPitch, QImage::Format_RGB32).copy();
        context->Unmap(staging.get(), 0);
        return image;
    }
};
#else
namespace hug {
struct WindowFrames::Stream {};
#endif
bool WindowFrames::nativeAvailable() {
#ifdef HUG_NATIVE
    return true;
#else
    return false;
#endif
}
WindowFrames::WindowFrames(bool accelerated) : gpu(accelerated) {}
WindowFrames::~WindowFrames() {
#ifdef HUG_NATIVE
    Apartment apartment;
    stream.reset();
#endif
}
QImage WindowFrames::capture(const Target &target) {
    if (stopped || !target.current()) return {};
    if (!gpu) return target.capture();
#ifdef HUG_NATIVE
    Apartment apartment;
    if (FAILED(apartment.hr)) return {};
    try {
        if (!stream) stream = std::make_unique<Stream>(target);
        auto image = stream->read(target, stopped);
        if (!stopped && target.current()) return image;
    } catch (...) { stream.reset(); }
#endif
    return {};
}
}
