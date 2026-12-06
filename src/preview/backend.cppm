module;

#if defined(_WIN32)
    #include <stdlib.h>
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #include <GL/gl.h>
    #include <d3dcommon.h>
    #include <d3d11.h>
    #include <dxgi.h>
#endif

export module preview.backend;

import std;
import core.text;
import core.system;

export enum class graphics_backend {
    auto_select,
    d3d11,
    gl
};

export result<graphics_backend> parse_graphics_backend(std::string_view text) {
    std::string v = to_lower(trim(text));
    if (v == "auto") return graphics_backend::auto_select;
    if (v == "d3d11" || v == "dx11" || v == "directx") return graphics_backend::d3d11;
    if (v == "gl" || v == "opengl") return graphics_backend::gl;
    return fail("Invalid --backend '{}' (expected auto, d3d11, or gl)", text);
}

export enum class key_code {
    none,
    escape,
    space,
    left,
    right,
    minus,
    plus,
    digit_0,
    q, w, a, d, z, c, e, r,
    b, g, j, l, i, k, u, o, s
};

export enum class event_kind {
    close,
    redraw,
    key_down
};

export struct preview_event {
    event_kind kind = event_kind::redraw;
    key_code key = key_code::none;
    bool shift = false;
};

export struct frame_transform {
    bool stabilized = false;
    double scale = 1.0;
    double shift_x_norm = 0.0;
    double shift_y_norm = 0.0;
    double angle_deg = 0.0;
    bool show_grid = false;
};

#if defined(_WIN32)

using d3d_compile_fn = HRESULT(WINAPI*)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

constexpr GUID iid_id3d11_texture2d = {
    0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}
};

constexpr const char* preview_hlsl = R"(
cbuffer Params : register(b0) {
    float4 xform;
    float4 shift;
    float4 color;
};
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VSOut vs_main(uint id : SV_VertexID) {
    VSOut o;
    o.uv = float2(0.0, 0.0);
    if (shift.w < 0.5) {
        float2 p = float2((id & 1) ? 1.0 : -1.0, (id & 2) ? 1.0 : -1.0);
        o.pos = float4(p, 0.0, 1.0);
    } else if (shift.w < 1.5) {
        float ax = xform.x;
        float2 v = float2((id & 1) ? ax : -ax, (id & 2) ? 1.0 : -1.0);
        o.uv = float2((id & 1) ? 1.0 : 0.0, (id & 2) ? 0.0 : 1.0);
        float2 r = float2(v.x * xform.z - v.y * xform.w, v.x * xform.w + v.y * xform.z);
        float2 s = (r + shift.xy) * xform.y;
        o.pos = float4(s.x / ax, s.y, 0.0, 1.0);
    } else {
        uint line_idx = id / 2;
        bool end = (id & 1) != 0;
        float c = float(int(line_idx % 3) - 1) / 3.0;
        float2 p = (line_idx < 3)
            ? float2(c, end ? 1.0 : -1.0)
            : float2(end ? 1.0 : -1.0, c);
        o.pos = float4(p, 0.0, 1.0);
    }
    return o;
}
Texture2D frame_tex : register(t0);
SamplerState frame_smp : register(s0);
float4 ps_main(VSOut inp) : SV_Target {
    if (shift.w > 0.5 && shift.w < 1.5) return frame_tex.Sample(frame_smp, inp.uv);
    return color;
}
)";

struct cb_params {
    float xform[4];
    float shift[4];
    float color[4];
};

template <typename ComPtr>
void safe_release(ComPtr*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

int next_power_of_two(int value) noexcept {
    int p = 1;
    while (p < value) p <<= 1;
    return p;
}

key_code map_win32_key(WPARAM wp) noexcept {
    switch (wp) {
        case VK_ESCAPE:    return key_code::escape;
        case VK_SPACE:     return key_code::space;
        case VK_LEFT:      return key_code::left;
        case VK_RIGHT:     return key_code::right;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:  return key_code::minus;
        case VK_OEM_PLUS:
        case VK_ADD:       return key_code::plus;
        case '0':
        case VK_NUMPAD0:   return key_code::digit_0;
        case 'Q': return key_code::q;
        case 'W': return key_code::w;
        case 'A': return key_code::a;
        case 'D': return key_code::d;
        case 'Z': return key_code::z;
        case 'C': return key_code::c;
        case 'E': return key_code::e;
        case 'R': return key_code::r;
        case 'B': return key_code::b;
        case 'G': return key_code::g;
        case 'J': return key_code::j;
        case 'L': return key_code::l;
        case 'I': return key_code::i;
        case 'K': return key_code::k;
        case 'U': return key_code::u;
        case 'O': return key_code::o;
        case 'S': return key_code::s;
        default:  return key_code::none;
    }
}

struct d3d11_state {
    HMODULE d3d11_dll = nullptr;
    HMODULE compiler_dll = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap_chain = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* cbuf = nullptr;
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11RasterizerState* rasterizer = nullptr;
    int swap_w = 0;
    int swap_h = 0;
    int tex_w = 0;
    int tex_h = 0;

    void release() noexcept {
        safe_release(rasterizer);
        safe_release(sampler);
        safe_release(srv);
        safe_release(tex);
        safe_release(cbuf);
        safe_release(ps);
        safe_release(vs);
        safe_release(rtv);
        safe_release(swap_chain);
        safe_release(context);
        safe_release(device);
        if (compiler_dll) { FreeLibrary(compiler_dll); compiler_dll = nullptr; }
        if (d3d11_dll)    { FreeLibrary(d3d11_dll);    d3d11_dll = nullptr; }
    }

    bool rebuild_rtv() noexcept {
        safe_release(rtv);
        ID3D11Texture2D* back = nullptr;
        if (FAILED(swap_chain->GetBuffer(0, iid_id3d11_texture2d, reinterpret_cast<void**>(&back))) || !back) {
            return false;
        }
        HRESULT hr = device->CreateRenderTargetView(back, nullptr, &rtv);
        back->Release();
        return SUCCEEDED(hr) && rtv != nullptr;
    }

    bool init(HWND hwnd, int width, int height) noexcept {
        tex_w = width;
        tex_h = height;

        d3d11_dll = LoadLibraryW(L"d3d11.dll");
        if (!d3d11_dll) return false;
        auto create_fn = reinterpret_cast<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(
            GetProcAddress(d3d11_dll, "D3D11CreateDeviceAndSwapChain"));
        if (!create_fn) return false;

        compiler_dll = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!compiler_dll) compiler_dll = LoadLibraryW(L"d3dcompiler_43.dll");
        if (!compiler_dll) return false;
        auto compile_fn = reinterpret_cast<d3d_compile_fn>(GetProcAddress(compiler_dll, "D3DCompile"));
        if (!compile_fn) return false;

        RECT client{};
        GetClientRect(hwnd, &client);
        swap_w = std::max(1, int(client.right));
        swap_h = std::max(1, int(client.bottom));

        const D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };

        auto try_swap = [&](UINT count, DXGI_SWAP_EFFECT effect) -> HRESULT {
            DXGI_SWAP_CHAIN_DESC desc{};
            desc.BufferCount = count;
            desc.BufferDesc.Width = UINT(swap_w);
            desc.BufferDesc.Height = UINT(swap_h);
            desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.OutputWindow = hwnd;
            desc.SampleDesc.Count = 1;
            desc.Windowed = TRUE;
            desc.SwapEffect = effect;
            return create_fn(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                             levels, 3, D3D11_SDK_VERSION,
                             &desc, &swap_chain, &device, nullptr, &context);
        };

        if (FAILED(try_swap(2, static_cast<DXGI_SWAP_EFFECT>(4)))) {
            if (FAILED(try_swap(1, DXGI_SWAP_EFFECT_DISCARD))) return false;
        }
        if (!rebuild_rtv()) return false;

        ID3DBlob* vs_blob = nullptr;
        ID3DBlob* ps_blob = nullptr;
        std::size_t src_len = std::strlen(preview_hlsl);
        HRESULT hr_vs = compile_fn(preview_hlsl, src_len, nullptr, nullptr, nullptr,
                                   "vs_main", "vs_4_0", 0, 0, &vs_blob, nullptr);
        HRESULT hr_ps = compile_fn(preview_hlsl, src_len, nullptr, nullptr, nullptr,
                                   "ps_main", "ps_4_0", 0, 0, &ps_blob, nullptr);
        if (FAILED(hr_vs) || FAILED(hr_ps) || !vs_blob || !ps_blob) {
            safe_release(vs_blob);
            safe_release(ps_blob);
            return false;
        }

        hr_vs = device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &vs);
        hr_ps = device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &ps);
        safe_release(vs_blob);
        safe_release(ps_blob);
        if (FAILED(hr_vs) || FAILED(hr_ps)) return false;

        D3D11_BUFFER_DESC cb_desc{};
        cb_desc.ByteWidth = sizeof(cb_params);
        cb_desc.Usage = D3D11_USAGE_DYNAMIC;
        cb_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&cb_desc, nullptr, &cbuf))) return false;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = UINT(tex_w);
        td.Height = UINT(tex_h);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DYNAMIC;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateTexture2D(&td, nullptr, &tex))) return false;
        if (FAILED(device->CreateShaderResourceView(tex, nullptr, &srv))) return false;

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sd, &sampler))) return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&rd, &rasterizer))) return false;

        return true;
    }

    void upload(std::span<const std::uint8_t> rgba) noexcept {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(tex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        std::size_t row_bytes = std::size_t(tex_w) * 4;
        if (mapped.RowPitch == row_bytes) {
            std::memcpy(mapped.pData, rgba.data(), row_bytes * std::size_t(tex_h));
        } else {
            auto* dst = static_cast<std::uint8_t*>(mapped.pData);
            const std::uint8_t* src = rgba.data();
            for (int y = 0; y < tex_h; ++y) {
                std::memcpy(dst + std::size_t(y) * mapped.RowPitch, src + std::size_t(y) * row_bytes, row_bytes);
            }
        }
        context->Unmap(tex, 0);
    }

    void write_cb(const cb_params& params) noexcept {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(cbuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &params, sizeof(params));
            context->Unmap(cbuf, 0);
        }
    }

    void render(HWND hwnd, double aspect, const frame_transform& xf) noexcept {
        RECT client{};
        GetClientRect(hwnd, &client);
        int cw = std::max(1, int(client.right));
        int ch = std::max(1, int(client.bottom));
        if (cw != swap_w || ch != swap_h) {
            context->OMSetRenderTargets(0, nullptr, nullptr);
            safe_release(rtv);
            if (SUCCEEDED(swap_chain->ResizeBuffers(0, UINT(cw), UINT(ch), DXGI_FORMAT_UNKNOWN, 0))) {
                swap_w = cw;
                swap_h = ch;
            }
            if (!rebuild_rtv()) return;
        }

        const float bg[4] = {0.08f, 0.09f, 0.11f, 1.0f};
        context->OMSetRenderTargets(1, &rtv, nullptr);
        context->ClearRenderTargetView(rtv, bg);

        int vw = cw;
        int vh = std::max(1, int(std::lround(cw / aspect)));
        if (vh > ch) {
            vh = ch;
            vw = std::max(1, int(std::lround(ch * aspect)));
        }
        D3D11_VIEWPORT vp{
            float((cw - vw) / 2), float((ch - vh) / 2),
            float(vw), float(vh), 0.0f, 1.0f
        };

        context->RSSetViewports(1, &vp);
        context->RSSetState(rasterizer);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(vs, nullptr, 0);
        context->PSSetShader(ps, nullptr, 0);
        context->VSSetConstantBuffers(0, 1, &cbuf);
        context->PSSetConstantBuffers(0, 1, &cbuf);
        context->PSSetShaderResources(0, 1, &srv);
        context->PSSetSamplers(0, 1, &sampler);

        // 1. Clear active frame rectangle to black (matches vidstabtransform crop=black).
        cb_params params{};
        params.xform[0] = float(aspect);
        params.xform[1] = 1.0f;
        params.xform[2] = 1.0f;
        params.shift[3] = 0.0f;
        params.color[3] = 1.0f;
        write_cb(params);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->Draw(4, 0);

        // 2. Draw stabilized or raw frame quad.
        double rad = xf.stabilized ? (xf.angle_deg * std::numbers::pi / 180.0) : 0.0;
        params.xform[0] = float(aspect);
        params.xform[1] = xf.stabilized ? float(xf.scale) : 1.0f;
        params.xform[2] = float(std::cos(rad));
        params.xform[3] = float(std::sin(rad));
        params.shift[0] = xf.stabilized ? float(-xf.shift_x_norm * 2.0 * aspect) : 0.0f;
        params.shift[1] = xf.stabilized ? float(+xf.shift_y_norm * 2.0) : 0.0f;
        params.shift[3] = 1.0f;
        write_cb(params);
        context->Draw(4, 0);

        // 3. Optional 3x3 alignment grid.
        if (xf.show_grid) {
            params.shift[3] = 2.0f;
            params.color[0] = 0.25f;
            params.color[1] = 0.85f;
            params.color[2] = 0.55f;
            params.color[3] = 1.0f;
            write_cb(params);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            context->Draw(12, 0);
        }

        swap_chain->Present(0, 0);
    }
};

struct gl_state {
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    GLuint texture = 0;
    int tex_w = 0;
    int tex_h = 0;
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;

    void release(HWND hwnd) noexcept {
        if (rc) {
            wglMakeCurrent(dc, rc);
            if (texture) { glDeleteTextures(1, &texture); texture = 0; }
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(rc);
            rc = nullptr;
        }
        if (dc && hwnd) {
            ReleaseDC(hwnd, dc);
            dc = nullptr;
        }
    }

    bool init(HWND hwnd, int width, int height) {
        tex_w = width;
        tex_h = height;
        dc = GetDC(hwnd);
        if (!dc) return false;

        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 24;

        int pf = ChoosePixelFormat(dc, &pfd);
        if (!pf || !SetPixelFormat(dc, pf, &pfd)) return false;

        rc = wglCreateContext(dc);
        if (!rc || !wglMakeCurrent(dc, rc)) return false;

        int pot_w = next_power_of_two(width);
        int pot_h = next_power_of_two(height);
        std::vector<std::uint8_t> black(std::size_t(pot_w) * std::size_t(pot_h) * 4, 0);

        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pot_w, pot_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, black.data());

        u0 = 0.5f / float(pot_w);
        v0 = 0.5f / float(pot_h);
        u1 = (float(width) - 0.5f) / float(pot_w);
        v1 = (float(height) - 0.5f) / float(pot_h);
        return true;
    }

    void upload(std::span<const std::uint8_t> rgba) noexcept {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_w, tex_h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    }

    void render(HWND hwnd, double aspect, const frame_transform& xf) noexcept {
        RECT client{};
        GetClientRect(hwnd, &client);
        int cw = std::max(1, int(client.right));
        int ch = std::max(1, int(client.bottom));

        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, cw, ch);
        glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        int vw = cw;
        int vh = std::max(1, int(std::lround(cw / aspect)));
        if (vh > ch) {
            vh = ch;
            vw = std::max(1, int(std::lround(ch * aspect)));
        }
        int vx = (cw - vw) / 2;
        int vy = (ch - vh) / 2;

        glEnable(GL_SCISSOR_TEST);
        glScissor(vx, vy, vw, vh);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glViewport(vx, vy, vw, vh);

        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(-aspect, aspect, -1.0, 1.0, -1.0, 1.0);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        if (xf.stabilized) {
            glScaled(xf.scale, xf.scale, 1.0);
            glTranslated(-xf.shift_x_norm * 2.0 * aspect, +xf.shift_y_norm * 2.0, 0.0);
            glRotated(xf.angle_deg, 0.0, 0.0, 1.0);
        }

        glEnable(GL_TEXTURE_2D);
        glColor3f(1.0f, 1.0f, 1.0f);
        glBegin(GL_QUADS);
        glTexCoord2f(u0, v1); glVertex2d(-aspect, -1.0);
        glTexCoord2f(u1, v1); glVertex2d(aspect, -1.0);
        glTexCoord2f(u1, v0); glVertex2d(aspect, 1.0);
        glTexCoord2f(u0, v0); glVertex2d(-aspect, 1.0);
        glEnd();
        glDisable(GL_TEXTURE_2D);

        if (xf.show_grid) {
            glLoadIdentity();
            glColor3f(0.25f, 0.85f, 0.55f);
            glBegin(GL_LINES);
            for (int i = -1; i <= 1; ++i) {
                glVertex2d(aspect * i / 3.0, -1.0); glVertex2d(aspect * i / 3.0, 1.0);
                glVertex2d(-aspect, i / 3.0);       glVertex2d(aspect, i / 3.0);
            }
            glEnd();
        }

        glDisable(GL_SCISSOR_TEST);
        SwapBuffers(dc);
    }
};

struct preview_window_impl {
    HWND hwnd = nullptr;
    bool using_d3d11 = false;
    bool destroyed = false;
    d3d11_state d3d;
    gl_state gl;
    std::vector<preview_event> queue;
    std::string last_title;

    ~preview_window_impl() {
        if (using_d3d11) d3d.release();
        else gl.release(hwnd);
        if (hwnd) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
    }
};

LRESULT CALLBACK preview_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    auto* impl = reinterpret_cast<preview_window_impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!impl) return DefWindowProcW(hwnd, msg, wp, lp);

    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        impl->queue.push_back({event_kind::redraw});
        return 0;
    }
    if (msg == WM_SIZE) {
        impl->queue.push_back({event_kind::redraw});
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (msg == WM_CLOSE) {
        impl->queue.push_back({event_kind::close});
        return 0;
    }
    if (msg == WM_DESTROY) {
        impl->destroyed = true;
        return 0;
    }
    if (msg == WM_KEYDOWN) {
        key_code k = map_win32_key(wp);
        if (k != key_code::none) {
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            impl->queue.push_back({event_kind::key_down, k, shift});
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

#else

struct preview_window_impl {};

#endif

struct preview_window_impl;

export class preview_window {
public:
    preview_window() noexcept;
    ~preview_window() noexcept;
    preview_window(preview_window&& other) noexcept;
    preview_window& operator=(preview_window&& other) noexcept;
    preview_window(const preview_window&) = delete;
    preview_window& operator=(const preview_window&) = delete;

    static result<preview_window> create(int window_width,
                                         int window_height,
                                         int frame_width,
                                         int frame_height,
                                         std::string_view title,
                                         graphics_backend requested);

    std::string_view backend_name() const noexcept;
    void upload_rgba(std::span<const std::uint8_t> rgba) noexcept;
    void render(double aspect, const frame_transform& xf) noexcept;
    void set_title(std::string_view title);
    bool poll_events(std::vector<preview_event>& out);
    bool wait_event(std::optional<std::chrono::milliseconds> timeout) noexcept;

private:
    preview_window_impl* impl_ = nullptr;
};

preview_window::preview_window() noexcept = default;

preview_window::~preview_window() noexcept {
    delete impl_;
}

preview_window::preview_window(preview_window&& other) noexcept
    : impl_(std::exchange(other.impl_, nullptr)) {}

preview_window& preview_window::operator=(preview_window&& other) noexcept {
    if (this != &other) {
        delete impl_;
        impl_ = std::exchange(other.impl_, nullptr);
    }
    return *this;
}

result<preview_window> preview_window::create(int window_width,
                                              int window_height,
                                              int frame_width,
                                              int frame_height,
                                              std::string_view title,
                                              graphics_backend requested) {
#if defined(_WIN32)
    auto impl = std::make_unique<preview_window_impl>();

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = preview_wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"EngineLiveWindow";
    RegisterClassW(&wc);

    RECT rect{0, 0, window_width, window_height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

    auto wide_title = filesystem::path(title).native();
    impl->hwnd = CreateWindowExW(
        0, wc.lpszClassName, wide_title.c_str(),
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr, inst, impl.get());
    if (!impl->hwnd) return fail("CreateWindowExW failed");

    if (requested != graphics_backend::gl) {
        if (impl->d3d.init(impl->hwnd, frame_width, frame_height)) {
            impl->using_d3d11 = true;
        } else {
            impl->d3d.release();
            if (requested == graphics_backend::d3d11) {
                return fail("Failed to initialize Direct3D 11 preview backend");
            }
        }
    }

    if (!impl->using_d3d11) {
        if (!impl->gl.init(impl->hwnd, frame_width, frame_height)) {
            return fail("Failed to initialize OpenGL preview backend");
        }
    }

    preview_window win;
    win.impl_ = impl.release();
    return win;
#else
    (void)window_width;
    (void)window_height;
    (void)frame_width;
    (void)frame_height;
    (void)title;
    (void)requested;
    return fail("Native live preview window is currently only implemented on Windows");
#endif
}

std::string_view preview_window::backend_name() const noexcept {
#if defined(_WIN32)
    return (impl_ && impl_->using_d3d11) ? "d3d11" : "gl";
#else
    return "none";
#endif
}

void preview_window::upload_rgba(std::span<const std::uint8_t> rgba) noexcept {
#if defined(_WIN32)
    if (!impl_) return;
    if (impl_->using_d3d11) impl_->d3d.upload(rgba);
    else impl_->gl.upload(rgba);
#else
    (void)rgba;
#endif
}

void preview_window::render(double aspect, const frame_transform& xf) noexcept {
#if defined(_WIN32)
    if (!impl_) return;
    if (impl_->using_d3d11) impl_->d3d.render(impl_->hwnd, aspect, xf);
    else impl_->gl.render(impl_->hwnd, aspect, xf);
#else
    (void)aspect;
    (void)xf;
#endif
}

void preview_window::set_title(std::string_view title) {
#if defined(_WIN32)
    if (!impl_ || title == impl_->last_title) return;
    auto wide = filesystem::path(title).native();
    SetWindowTextW(impl_->hwnd, wide.c_str());
    impl_->last_title = std::string(title);
#else
    (void)title;
#endif
}

bool preview_window::poll_events(std::vector<preview_event>& out) {
    out.clear();
#if defined(_WIN32)
    if (!impl_ || impl_->destroyed) return false;
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    out.swap(impl_->queue);
    return !impl_->destroyed;
#else
    return false;
#endif
}

bool preview_window::wait_event(std::optional<std::chrono::milliseconds> timeout) noexcept {
#if defined(_WIN32)
    if (!impl_ || impl_->destroyed) return false;
    if (!timeout) return WaitMessage() != 0;
    DWORD ms = DWORD(std::clamp<long long>(timeout->count(), 1, 16));
    MsgWaitForMultipleObjects(0, nullptr, FALSE, ms, QS_ALLINPUT);
    return true;
#else
    (void)timeout;
    return false;
#endif
}
