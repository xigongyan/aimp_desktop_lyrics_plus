#include "lyrics_window_graphics.h"

#include "lyrics_render_internal.h"

#include <algorithm>
#include <d2d1effects.h>
#include <dxgi.h>
#include <winternl.h>
#include <wrl/client.h>

using lyrics_render::RenderLock;

namespace {

bool IsWindows7Runtime() {
    using RtlGetVersionProc = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto rtl_get_version = ntdll ? reinterpret_cast<RtlGetVersionProc>(
        GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    RTL_OSVERSIONINFOW version = {};
    version.dwOSVersionInfoSize = sizeof(version);
    if (rtl_get_version && rtl_get_version(&version) == 0)
        return version.dwMajorVersion == 6 && version.dwMinorVersion == 1;

    // RtlGetVersion is present on every supported system.  Keep a conservative
    // fallback for unusual compatibility environments.
    OSVERSIONINFOW legacy = {};
    legacy.dwOSVersionInfoSize = sizeof(legacy);
#pragma warning(push)
#pragma warning(disable: 4996)
    if (GetVersionExW(&legacy))
        return legacy.dwMajorVersion == 6 && legacy.dwMinorVersion == 1;
#pragma warning(pop)
    return false;
}

} // namespace

ID2D1RenderTarget* LyricsWindow::RenderTarget() const {
    if (m_device_context)
        return static_cast<ID2D1RenderTarget*>(m_device_context);
    return m_dc_target;
}

void LyricsWindow::DiscardTargetResources() {
    if (m_split_layer) { m_split_layer->Release(); m_split_layer = nullptr; }
    if (m_effect_brush) { m_effect_brush->Release(); m_effect_brush = nullptr; }
    if (m_brush)       { m_brush->Release();       m_brush       = nullptr; }
    if (m_fill_brush)  { m_fill_brush->Release();  m_fill_brush  = nullptr; }
    if (m_grad_cur)    { m_grad_cur->Release();    m_grad_cur    = nullptr; }
    if (m_grad_next)   { m_grad_next->Release();   m_grad_next   = nullptr; }
}

void LyricsWindow::DiscardDeviceContextBackend() {
    if (m_device_context) m_device_context->SetTarget(nullptr);
    if (m_target_bitmap) { m_target_bitmap->Release(); m_target_bitmap = nullptr; }
    if (m_gdi_interop) { m_gdi_interop->Release(); m_gdi_interop = nullptr; }
    if (m_device_context) {
        m_device_context->Release();
        m_device_context = nullptr;
    }
    if (m_d2d_device) { m_d2d_device->Release(); m_d2d_device = nullptr; }
    if (m_d3d_device) { m_d3d_device->Release(); m_d3d_device = nullptr; }
}

bool LyricsWindow::InitDeviceContextBackend(ID2D1Factory1* factory) {
    if (!factory) return false;

    static const D3D_FEATURE_LEVEL feature_levels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
        D3D_FEATURE_LEVEL_9_3,
    };
    D3D_FEATURE_LEVEL selected_level = D3D_FEATURE_LEVEL_9_3;
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, feature_levels,
        ARRAYSIZE(feature_levels), D3D11_SDK_VERSION, &m_d3d_device,
        &selected_level, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, feature_levels,
            ARRAYSIZE(feature_levels), D3D11_SDK_VERSION, &m_d3d_device,
            &selected_level, nullptr);
    }
    if (FAILED(hr)) {
        DiscardDeviceContextBackend();
        return false;
    }

    IDXGIDevice* dxgi_device = nullptr;
    hr = m_d3d_device->QueryInterface(__uuidof(IDXGIDevice),
                                      reinterpret_cast<void**>(&dxgi_device));
    if (SUCCEEDED(hr))
        hr = factory->CreateDevice(dxgi_device, &m_d2d_device);
    if (dxgi_device) dxgi_device->Release();
    if (SUCCEEDED(hr))
        hr = m_d2d_device->CreateDeviceContext(
            D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_device_context);
    if (SUCCEEDED(hr))
        hr = m_device_context->QueryInterface(
            __uuidof(ID2D1GdiInteropRenderTarget),
            reinterpret_cast<void**>(&m_gdi_interop));
    if (FAILED(hr)) {
        DiscardDeviceContextBackend();
        return false;
    }

    // Querying the newer interface does not introduce a static d2d1_3.dll
    // dependency.  It merely records the highest interface exposed by the
    // already-created runtime object.
    ID2D1DeviceContext2* context2 = nullptr;
    if (SUCCEEDED(m_device_context->QueryInterface(
            __uuidof(ID2D1DeviceContext2),
            reinterpret_cast<void**>(&context2)))) {
        m_render_backend = LyricRenderBackend::Direct2D13;
        context2->Release();
    } else {
        m_render_backend = LyricRenderBackend::Direct2D11;
    }

    // Treat effects as a runtime capability rather than assuming that every
    // successful 1.1 device exposes the two effects used by future style
    // settings.  This flag drives UI visibility and the soft/hard fallback.
    ID2D1Effect* blur = nullptr;
    ID2D1Effect* shadow = nullptr;
    const bool has_blur = SUCCEEDED(m_device_context->CreateEffect(
        CLSID_D2D1GaussianBlur, &blur));
    const bool has_shadow = SUCCEEDED(m_device_context->CreateEffect(
        CLSID_D2D1Shadow, &shadow));
    if (blur) blur->Release();
    if (shadow) shadow->Release();
    m_effects_available = has_blur && has_shadow;
    return true;
}

bool LyricsWindow::InitD2D() {
    m_is_windows7 = IsWindows7Runtime();
    // Multi-threaded factory: rendering is serialized by m_render_cs but can
    // be entered from AIMP's callback thread and the animation timer thread.
    ID2D1Factory1* factory1 = nullptr;
    HRESULT hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), nullptr,
        reinterpret_cast<void**>(&factory1));
    if (SUCCEEDED(hr) && factory1) {
        m_has_d2d11_runtime = true;
        // Keep the reference through the base interface.  Factory1 inherits
        // ID2D1Factory, so geometry creation and the 1.0 fallback share it.
        m_d2d_factory = static_cast<ID2D1Factory*>(factory1);
        if (!m_embedded_preview) InitDeviceContextBackend(factory1);
    } else {
        m_has_d2d11_runtime = false;
        hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
                               &m_d2d_factory);
        if (FAILED(hr)) return false;
    }

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                              __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(&m_dw_factory));
    if (FAILED(hr)) return false;

    auto stroke = D2D1::StrokeStyleProperties();
    stroke.lineJoin = D2D1_LINE_JOIN_ROUND;
    m_d2d_factory->CreateStrokeStyle(stroke, nullptr, 0, &m_round_stroke);

    CreateFonts();
    if (!m_fmt_current || !m_fmt_normal) return false;

    return ResizeBuffer(m_width, m_height);
}

bool LyricsWindow::FallBackToD2D10() {
    DiscardTargetResources();
    DiscardDeviceContextBackend();
    m_render_backend = LyricRenderBackend::Direct2D10;
    m_effects_available = false;
    return ResizeBuffer(m_width, m_height);
}

void LyricsWindow::DiscardD2D() {
    RenderLock lock(m_render_cs);
    m_glyph_outlines.Clear();
    m_text_layouts.Clear();
    DiscardTargetResources();
    if (m_fmt_current) { m_fmt_current->Release(); m_fmt_current = nullptr; }
    if (m_fmt_normal)  { m_fmt_normal->Release();  m_fmt_normal  = nullptr; }
    if (m_dc_target)   { m_dc_target->Release();   m_dc_target   = nullptr; }
    DiscardDeviceContextBackend();
    if (m_dw_factory)  { m_dw_factory->Release();  m_dw_factory  = nullptr; }
    if (m_round_stroke) { m_round_stroke->Release(); m_round_stroke = nullptr; }
    if (m_d2d_factory) { m_d2d_factory->Release(); m_d2d_factory = nullptr; }

    if (m_old_bmp && m_buffer_dc) {
        SelectObject(m_buffer_dc, m_old_bmp);
        m_old_bmp = nullptr;
    }
    if (m_buffer_bmp) { DeleteObject(m_buffer_bmp); m_buffer_bmp = nullptr; }
    if (m_buffer_dc)  { DeleteDC(m_buffer_dc);       m_buffer_dc  = nullptr; }
}

bool LyricsWindow::ResizeBuffer(int w, int h) {
    m_width = w;
    m_height = h;
    DiscardTargetResources();

    if (m_device_context) {
        m_device_context->SetTarget(nullptr);
        if (m_target_bitmap) {
            m_target_bitmap->Release();
            m_target_bitmap = nullptr;
        }

        const D2D1_BITMAP_PROPERTIES1 bitmap_props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_GDI_COMPATIBLE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                              D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        HRESULT hr = m_device_context->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(w), static_cast<UINT32>(h)),
            nullptr, 0, bitmap_props, &m_target_bitmap);
        if (FAILED(hr)) return FallBackToD2D10();
        m_device_context->SetTarget(m_target_bitmap);
        m_buffer_size = {w, h};

        hr = m_device_context->CreateSolidColorBrush(
            D2D1::ColorF(1, 1, 1, 1), &m_brush);
        if (SUCCEEDED(hr))
            hr = m_device_context->CreateSolidColorBrush(
                D2D1::ColorF(1, 1, 1, 1), &m_fill_brush);
        if (FAILED(hr)) return FallBackToD2D10();
        RebuildGradientBrushes();
        return true;
    }

    if (m_dc_target) { m_dc_target->Release(); m_dc_target = nullptr; }
    if (m_old_bmp && m_buffer_dc) {
        SelectObject(m_buffer_dc, m_old_bmp);
        m_old_bmp = nullptr;
    }
    if (m_buffer_bmp) { DeleteObject(m_buffer_bmp); m_buffer_bmp = nullptr; }

    if (!m_buffer_dc) {
        HDC screen = GetDC(nullptr);
        m_buffer_dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
    }

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize        = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    m_buffer_bmp = CreateDIBSection(m_buffer_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!m_buffer_bmp) return false;

    m_old_bmp = (HBITMAP)SelectObject(m_buffer_dc, m_buffer_bmp);
    m_buffer_size = {w, h};

    D2D1_RENDER_TARGET_PROPERTIES props =
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

    HRESULT hr = m_d2d_factory->CreateDCRenderTarget(&props, &m_dc_target);
    if (FAILED(hr)) return false;

    RECT rc = {0, 0, w, h};
    hr = m_dc_target->BindDC(m_buffer_dc, &rc);
    if (FAILED(hr)) return false;

    hr = m_dc_target->CreateSolidColorBrush(D2D1::ColorF(1,1,1,1), &m_brush);
    if (FAILED(hr)) return false;
    hr = m_dc_target->CreateSolidColorBrush(D2D1::ColorF(1,1,1,1), &m_fill_brush);
    if (FAILED(hr)) return false;

    RebuildGradientBrushes();
    return true;
}

bool LyricsWindow::PresentFrame(const lyrics_render::FrameSurface& surface) {
    const auto& [target, wr, w, h] = surface;
    // Present.  The 1.1/1.3 path exposes its GDI-compatible target bitmap
    // through GetDC; the 1.0 fallback keeps using the DIB section.
    BLENDFUNCTION blend = {};
    blend.BlendOp             = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat         = AC_SRC_ALPHA;

    if (m_embedded_preview) {
        const HRESULT result = target->EndDraw();
        if (result == D2DERR_RECREATE_TARGET) return ResizeBuffer(w, h);
        if (SUCCEEDED(result)) {
            const HDC dc = GetDC(m_hwnd);
            if (dc) {
                const RECT bounds{0, 0, w, h};
                const auto previous_color = SetDCBrushColor(dc, RGB(30, 32, 36));
                FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                SetDCBrushColor(dc, previous_color);
                AlphaBlend(dc, 0, 0, w, h, m_buffer_dc, 0, 0, w, h, blend);
                ReleaseDC(m_hwnd, dc);
            }
        }
        return false;
    }

    HDC screen_dc = GetDC(nullptr);
    POINT pt_src  = {0, 0};
    POINT pt_dst  = {wr.left, wr.top};
    SIZE  sz      = {w, h};

    if (m_device_context && m_gdi_interop) {
        HDC target_dc = nullptr;
        const HRESULT dc_hr = m_gdi_interop->GetDC(
            D2D1_DC_INITIALIZE_MODE_COPY, &target_dc);
        if (SUCCEEDED(dc_hr) && target_dc) {
            UpdateLayeredWindow(m_hwnd, screen_dc, &pt_dst, &sz,
                                target_dc, &pt_src, 0, &blend, ULW_ALPHA);
            m_gdi_interop->ReleaseDC(nullptr);
        }
        const HRESULT end_hr = target->EndDraw();
        ReleaseDC(nullptr, screen_dc);
        if (FAILED(dc_hr) || FAILED(end_hr)) {
            // Device/interop loss is a session-local failure: keep the lyrics
            // usable immediately through the Direct2D 1.0 DCRenderTarget.
            return FallBackToD2D10();
        }
        return false;
    }

    const HRESULT end_hr = target->EndDraw();
    if (SUCCEEDED(end_hr)) {
        UpdateLayeredWindow(m_hwnd, screen_dc, &pt_dst, &sz,
                            m_buffer_dc, &pt_src, 0, &blend, ULW_ALPHA);
    } else if (end_hr == D2DERR_RECREATE_TARGET && ResizeBuffer(w, h)) {
        ReleaseDC(nullptr, screen_dc);
        return true;
    }
    ReleaseDC(nullptr, screen_dc);
    return false;
}
