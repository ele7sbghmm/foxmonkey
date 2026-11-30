// dear imgui: Renderer Backend for DirectX8 (C++latest)
// Modeled after imgui_impl_dx9 for Dear ImGui v1.93.1

#include "imgui.h"
#ifndef IMGUI_DISABLE
#include "imgui_impl_dx8.h"

#include <d3d8.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <utility>

namespace
{
    inline constexpr DWORD kCustomVertexFvf = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;
    inline constexpr int kInitialVertexBufferSize = 5000;
    inline constexpr int kInitialIndexBufferSize = 10000;
    inline constexpr int kVertexGrowMargin = 5000;
    inline constexpr int kIndexGrowMargin = 10000;
    inline constexpr int kMaxTextureSize = 2048;

    struct CustomVertex
    {
        std::array<float, 3> pos;
        D3DCOLOR col;
        std::array<float, 2> uv;
    };
    static_assert(sizeof(CustomVertex) == 24);

    template <typename T>
    class ComPtr
    {
    public:
        constexpr ComPtr() noexcept = default;
        constexpr ComPtr(std::nullptr_t) noexcept {}
        explicit ComPtr(T* ptr) noexcept : ptr_(ptr) {}

        ComPtr(const ComPtr&) = delete;
        ComPtr& operator=(const ComPtr&) = delete;

        constexpr ComPtr(ComPtr&& other) noexcept
            : ptr_(std::exchange(other.ptr_, nullptr))
        {
        }

        ComPtr& operator=(ComPtr&& other) noexcept
        {
            if (this != &other)
            {
                reset(std::exchange(other.ptr_, nullptr));
            }
            return *this;
        }

        ~ComPtr() noexcept
        {
            reset();
        }

        void reset(T* ptr = nullptr) noexcept
        {
            if (ptr_)
            {
                ptr_->Release();
            }
            ptr_ = ptr;
        }

        [[nodiscard]] T* get() const noexcept { return ptr_; }
        [[nodiscard]] T** put() noexcept { reset(); return &ptr_; }
        [[nodiscard]] T* operator->() const noexcept { return ptr_; }
        [[nodiscard]] explicit operator bool() const noexcept { return ptr_ != nullptr; }

    private:
        T* ptr_ = nullptr;
    };

    class StateBlockGuard
    {
    public:
        StateBlockGuard() noexcept = default;
        StateBlockGuard(const StateBlockGuard&) = delete;
        StateBlockGuard& operator=(const StateBlockGuard&) = delete;

        [[nodiscard]] bool capture(IDirect3DDevice8* device) noexcept
        {
            if (!device)
                return false;
            if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &token_)))
                return false;
            if (FAILED(device->CaptureStateBlock(token_)))
            {
                device->DeleteStateBlock(token_);
                token_ = 0;
                return false;
            }
            device_ = device;
            return true;
        }

        void arm_restore() noexcept
        {
            restore_on_exit_ = true;
        }

        ~StateBlockGuard() noexcept
        {
            if (device_ && token_ != 0)
            {
                if (restore_on_exit_)
                {
                    device_->ApplyStateBlock(token_);
                }
                device_->DeleteStateBlock(token_);
            }
        }

    private:
        IDirect3DDevice8* device_ = nullptr;
        DWORD token_ = 0;
        bool restore_on_exit_ = false;
    };

    struct BackendData
    {
        ComPtr<IDirect3DDevice8> device;
        ComPtr<IDirect3DVertexBuffer8> vertex_buffer;
        ComPtr<IDirect3DIndexBuffer8> index_buffer;
        int vertex_buffer_size = kInitialVertexBufferSize;
        int index_buffer_size = kInitialIndexBufferSize;
    };

    [[nodiscard]] constexpr D3DCOLOR to_dx8_argb(ImU32 col) noexcept
    {
#ifdef IMGUI_USE_BGRA_PACKED_COLOR
        return static_cast<D3DCOLOR>(col);
#else
        return static_cast<D3DCOLOR>(
            (col & 0xFF00FF00u) |
            ((col & 0x00FF0000u) >> 16) |
            ((col & 0x000000FFu) << 16));
#endif
    }

    [[nodiscard]] constexpr D3DMATRIX make_identity_matrix() noexcept
    {
        D3DMATRIX m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        m._44 = 1.0f;
        return m;
    }

    [[nodiscard]] constexpr D3DMATRIX make_ortho_projection(float l, float r, float t, float b) noexcept
    {
        D3DMATRIX m{};
        m._11 = 2.0f / (r - l);
        m._22 = 2.0f / (t - b);
        m._33 = 0.5f;
        m._41 = (l + r) / (l - r);
        m._42 = (t + b) / (b - t);
        m._43 = 0.5f;
        m._44 = 1.0f;
        return m;
    }

    [[nodiscard]] BackendData* get_backend_data() noexcept
    {
        return ImGui::GetCurrentContext()
            ? static_cast<BackendData*>(ImGui::GetIO().BackendRendererUserData)
            : nullptr;
    }

    void setup_render_state(const ImDrawData* draw_data, IDirect3DDevice8* device) noexcept
    {
        const D3DVIEWPORT8 vp{
            .X = 0,
            .Y = 0,
            .Width = static_cast<DWORD>(draw_data->DisplaySize.x * draw_data->FramebufferScale.x),
            .Height = static_cast<DWORD>(draw_data->DisplaySize.y * draw_data->FramebufferScale.y),
            .MinZ = 0.0f,
            .MaxZ = 1.0f,
        };
        device->SetViewport(&vp);

        device->SetPixelShader(0);
        device->SetVertexShader(kCustomVertexFvf);
        device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
        device->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_RANGEFOGENABLE, FALSE);
        device->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_CLIPPING, TRUE);
        device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        device->SetRenderState(D3DRS_LIGHTING, FALSE);

        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
        device->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
        device->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
        device->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
        device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);

        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

        constexpr D3DMATRIX identity = make_identity_matrix();
        device->SetTransform(D3DTS_WORLD, &identity);
        device->SetTransform(D3DTS_VIEW, &identity);

        const float l = draw_data->DisplayPos.x + 0.5f;
        const float r = draw_data->DisplayPos.x + draw_data->DisplaySize.x + 0.5f;
        const float t = draw_data->DisplayPos.y + 0.5f;
        const float b = draw_data->DisplayPos.y + draw_data->DisplaySize.y + 0.5f;
        const D3DMATRIX projection = make_ortho_projection(l, r, t, b);
        device->SetTransform(D3DTS_PROJECTION, &projection);
    }

    void draw_callback_reset_render_state(const ImDrawList*, const ImDrawCmd*) noexcept {}

    void draw_callback_set_sampler_linear(const ImDrawList*, const ImDrawCmd*) noexcept
    {
        if (auto* bd = get_backend_data(); bd && bd->device)
        {
            bd->device->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
            bd->device->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
        }
    }

    void draw_callback_set_sampler_nearest(const ImDrawList*, const ImDrawCmd*) noexcept
    {
        if (auto* bd = get_backend_data(); bd && bd->device)
        {
            bd->device->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
            bd->device->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
        }
    }

    struct ViewportData
    {
        ComPtr<IDirect3DSwapChain8> swap_chain;
        D3DPRESENT_PARAMETERS d3dpp{};
    };

    [[nodiscard]] D3DFORMAT resolve_viewport_backbuffer_format(IDirect3DDevice8* device) noexcept
    {
        D3DDISPLAYMODE display_mode{};
        if (SUCCEEDED(device->GetDisplayMode(&display_mode)) && display_mode.Format != D3DFMT_UNKNOWN)
        {
            return display_mode.Format;
        }

        ComPtr<IDirect3DSurface8> current_rt;
        if (SUCCEEDED(device->GetRenderTarget(current_rt.put())) && current_rt)
        {
            D3DSURFACE_DESC desc{};
            if (SUCCEEDED(current_rt->GetDesc(&desc)) && desc.Format != D3DFMT_UNKNOWN)
            {
                return desc.Format;
            }
        }

        return D3DFMT_X8R8G8B8;
    }

    void create_viewport_swap_chain(IDirect3DDevice8* device, ViewportData* vd, HWND hwnd, ImVec2 size) noexcept
    {
        if (!device || !vd || !hwnd)
            return;

        const D3DFORMAT backbuffer_format = resolve_viewport_backbuffer_format(device);

        vd->swap_chain.reset();
        vd->d3dpp = D3DPRESENT_PARAMETERS{
            .BackBufferWidth = static_cast<UINT>((std::max)(1.0f, size.x)),
            .BackBufferHeight = static_cast<UINT>((std::max)(1.0f, size.y)),
            .BackBufferFormat = backbuffer_format,
            .BackBufferCount = 1,
            .MultiSampleType = D3DMULTISAMPLE_NONE,
            .SwapEffect = D3DSWAPEFFECT_DISCARD,
            .hDeviceWindow = hwnd,
            .Windowed = TRUE,
            .EnableAutoDepthStencil = FALSE,
            .AutoDepthStencilFormat = D3DFMT_UNKNOWN,
            .Flags = 0,
            .FullScreen_RefreshRateInHz = 0,
            .FullScreen_PresentationInterval = 0,
        };

        HRESULT hr = device->CreateAdditionalSwapChain(&vd->d3dpp, vd->swap_chain.put());
        if (FAILED(hr))
        {
            vd->d3dpp.SwapEffect = D3DSWAPEFFECT_COPY;
            hr = device->CreateAdditionalSwapChain(&vd->d3dpp, vd->swap_chain.put());
        }

#ifdef _DEBUG
        if (FAILED(hr))
        {
            std::array<char, 128> msg{};
            std::snprintf(msg.data(), msg.size(),
                "[imgui_impl_dx8] CreateAdditionalSwapChain failed: hr=0x%08lX fmt=%u size=%ux%u\n",
                static_cast<unsigned long>(hr),
                static_cast<unsigned int>(backbuffer_format),
                vd->d3dpp.BackBufferWidth,
                vd->d3dpp.BackBufferHeight);
            ::OutputDebugStringA(msg.data());
        }
#endif
    }

    void viewport_create_window(ImGuiViewport* viewport)
    {
        auto* bd = get_backend_data();
        if (!bd || !bd->device || !viewport)
            return;

        auto* vd = IM_NEW(ViewportData)();
        viewport->RendererUserData = vd;

        HWND hwnd = static_cast<HWND>(viewport->PlatformHandleRaw ? viewport->PlatformHandleRaw : viewport->PlatformHandle);
        create_viewport_swap_chain(bd->device.get(), vd, hwnd, viewport->Size);
    }

    void viewport_destroy_window(ImGuiViewport* viewport)
    {
        if (!viewport)
            return;

        if (auto* vd = static_cast<ViewportData*>(viewport->RendererUserData))
        {
            vd->swap_chain.reset();
            IM_DELETE(vd);
        }
        viewport->RendererUserData = nullptr;
    }

    void viewport_set_window_size(ImGuiViewport* viewport, ImVec2 size)
    {
        auto* bd = get_backend_data();
        auto* vd = viewport ? static_cast<ViewportData*>(viewport->RendererUserData) : nullptr;
        if (!bd || !bd->device || !vd)
            return;

        create_viewport_swap_chain(bd->device.get(), vd, vd->d3dpp.hDeviceWindow, size);
    }

    void viewport_render_window(ImGuiViewport* viewport, void*)
    {
        auto* bd = get_backend_data();
        auto* vd = viewport ? static_cast<ViewportData*>(viewport->RendererUserData) : nullptr;
        if (!bd || !bd->device || !vd || !vd->swap_chain)
            return;

        IDirect3DDevice8* const device = bd->device.get();
        ComPtr<IDirect3DSurface8> render_target;
        if (FAILED(vd->swap_chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, render_target.put())) || !render_target)
            return;

        ComPtr<IDirect3DSurface8> old_rt;
        ComPtr<IDirect3DSurface8> old_ds;
        device->GetRenderTarget(old_rt.put());
        device->GetDepthStencilSurface(old_ds.put());

        if (SUCCEEDED(device->SetRenderTarget(render_target.get(), nullptr)))
        {
            if (SUCCEEDED(device->BeginScene()))
            {
                if ((viewport->Flags & ImGuiViewportFlags_NoRendererClear) == 0)
                {
                    device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
                }

                ImGui_ImplDX8_RenderDrawData(viewport->DrawData);
                device->EndScene();
            }

            device->SetRenderTarget(old_rt.get(), old_ds.get());
        }
    }

    void viewport_swap_buffers(ImGuiViewport* viewport, void*)
    {
        if (auto* vd = viewport ? static_cast<ViewportData*>(viewport->RendererUserData) : nullptr; vd && vd->swap_chain)
        {
            vd->swap_chain->Present(nullptr, nullptr, vd->d3dpp.hDeviceWindow, nullptr);
        }
    }

    void create_device_objects_for_platform_windows()
    {
        ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
        for (int i = 1; i < platform_io.Viewports.Size; ++i)
        {
            if (!platform_io.Viewports[i]->RendererUserData)
            {
                viewport_create_window(platform_io.Viewports[i]);
            }
        }
    }

    void invalidate_device_objects_for_platform_windows()
    {
        ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
        for (int i = 1; i < platform_io.Viewports.Size; ++i)
        {
            if (platform_io.Viewports[i]->RendererUserData)
            {
                viewport_destroy_window(platform_io.Viewports[i]);
            }
        }
    }

    void copy_texture_region(
        const std::uint32_t* src,
        int src_pitch_bytes,
        std::uint32_t* dst,
        int dst_pitch_bytes,
        int width,
        int height) noexcept
    {
        const auto* src_bytes = reinterpret_cast<const std::byte*>(src);
        auto* dst_bytes = reinterpret_cast<std::byte*>(dst);

        for (int y = 0; y < height; ++y)
        {
            const std::span<const ImU32> src_row{
                reinterpret_cast<const ImU32*>(src_bytes + static_cast<std::ptrdiff_t>(src_pitch_bytes) * y),
                static_cast<std::size_t>(width)
            };
            const std::span<D3DCOLOR> dst_row{
                reinterpret_cast<D3DCOLOR*>(dst_bytes + static_cast<std::ptrdiff_t>(dst_pitch_bytes) * y),
                static_cast<std::size_t>(width)
            };
            std::ranges::transform(src_row, dst_row.begin(), to_dx8_argb);
        }
    }
}

void ImGui_ImplDX8_RenderDrawData(ImDrawData* draw_data)
{
    if (!draw_data || draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f)
        return;

    const int fb_width = static_cast<int>(draw_data->DisplaySize.x * draw_data->FramebufferScale.x);
    const int fb_height = static_cast<int>(draw_data->DisplaySize.y * draw_data->FramebufferScale.y);
    if (fb_width <= 0 || fb_height <= 0)
        return;

    auto* bd = get_backend_data();
    if (!bd || !bd->device)
        return;
    IDirect3DDevice8* device = bd->device.get();

    if (draw_data->Textures != nullptr)
    {
        for (ImTextureData* tex : *draw_data->Textures)
        {
            if (tex->Status != ImTextureStatus_OK)
            {
                ImGui_ImplDX8_UpdateTexture(tex);
            }
        }
    }

    if (draw_data->TotalVtxCount <= 0 || draw_data->TotalIdxCount <= 0)
        return;

    if (!bd->vertex_buffer || bd->vertex_buffer_size < draw_data->TotalVtxCount)
    {
        bd->vertex_buffer.reset();
        bd->vertex_buffer_size = draw_data->TotalVtxCount + kVertexGrowMargin;
        if (FAILED(device->CreateVertexBuffer(
            static_cast<UINT>(bd->vertex_buffer_size) * sizeof(CustomVertex),
            D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
            kCustomVertexFvf,
            D3DPOOL_DEFAULT,
            bd->vertex_buffer.put())))
        {
            return;
        }
    }

    if (!bd->index_buffer || bd->index_buffer_size < draw_data->TotalIdxCount)
    {
        bd->index_buffer.reset();
        bd->index_buffer_size = draw_data->TotalIdxCount + kIndexGrowMargin;
        const D3DFORMAT index_format = sizeof(ImDrawIdx) == 2 ? D3DFMT_INDEX16 : D3DFMT_INDEX32;
        if (FAILED(device->CreateIndexBuffer(
            static_cast<UINT>(bd->index_buffer_size) * sizeof(ImDrawIdx),
            D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
            index_format,
            D3DPOOL_DEFAULT,
            bd->index_buffer.put())))
        {
            return;
        }
    }

    StateBlockGuard state_guard;
    if (!state_guard.capture(device))
        return;

    D3DMATRIX last_world{}, last_view{}, last_projection{};
    device->GetTransform(D3DTS_WORLD, &last_world);
    device->GetTransform(D3DTS_VIEW, &last_view);
    device->GetTransform(D3DTS_PROJECTION, &last_projection);

    D3DVIEWPORT8 last_viewport{};
    device->GetViewport(&last_viewport);

    DWORD last_vshader = 0;
    DWORD last_pshader = 0;
    device->GetVertexShader(&last_vshader);
    device->GetPixelShader(&last_pshader);

    ComPtr<IDirect3DVertexBuffer8> last_vb;
    UINT last_stride = 0;
    device->GetStreamSource(0, last_vb.put(), &last_stride);

    ComPtr<IDirect3DIndexBuffer8> last_ib;
    UINT last_base_vtx = 0;
    device->GetIndices(last_ib.put(), &last_base_vtx);

    CustomVertex* vtx_dst = nullptr;
    ImDrawIdx* idx_dst = nullptr;
    if (FAILED(bd->vertex_buffer->Lock(
        0,
        static_cast<UINT>(draw_data->TotalVtxCount * sizeof(CustomVertex)),
        reinterpret_cast<BYTE**>(&vtx_dst),
        D3DLOCK_DISCARD)))
    {
        return;
    }
    if (FAILED(bd->index_buffer->Lock(
        0,
        static_cast<UINT>(draw_data->TotalIdxCount * sizeof(ImDrawIdx)),
        reinterpret_cast<BYTE**>(&idx_dst),
        D3DLOCK_DISCARD)))
    {
        bd->vertex_buffer->Unlock();
        return;
    }

    for (const ImDrawList* cmd_list : draw_data->CmdLists)
    {
        const std::span<const ImDrawVert> vtx_src{
            cmd_list->VtxBuffer.Data,
            static_cast<std::size_t>(cmd_list->VtxBuffer.Size)
        };
        for (const ImDrawVert& v : vtx_src)
        {
            *vtx_dst++ = CustomVertex{
                .pos = { v.pos.x, v.pos.y, 0.0f },
                .col = to_dx8_argb(v.col),
                .uv = { v.uv.x, v.uv.y },
            };
        }

        const auto idx_count = static_cast<std::size_t>(cmd_list->IdxBuffer.Size);
        std::memcpy(idx_dst, cmd_list->IdxBuffer.Data, idx_count * sizeof(ImDrawIdx));
        idx_dst += idx_count;
    }

    bd->vertex_buffer->Unlock();
    bd->index_buffer->Unlock();

    state_guard.arm_restore();
    setup_render_state(draw_data, device);
    device->SetStreamSource(0, bd->vertex_buffer.get(), sizeof(CustomVertex));

    int global_vtx_offset = 0;
    int global_idx_offset = 0;
    const ImVec2 clip_off = draw_data->DisplayPos;
    const ImVec2 clip_scale = draw_data->FramebufferScale;

    for (const ImDrawList* cmd_list : draw_data->CmdLists)
    {
        for (const ImDrawCmd& cmd : cmd_list->CmdBuffer)
        {
            if (cmd.UserCallback != nullptr)
            {
                if (cmd.UserCallback == draw_callback_reset_render_state)
                {
                    setup_render_state(draw_data, device);
                    device->SetStreamSource(0, bd->vertex_buffer.get(), sizeof(CustomVertex));
                }
                else
                {
                    cmd.UserCallback(cmd_list, &cmd);
                }
                continue;
            }

            const float clip_min_x = std::clamp((cmd.ClipRect.x - clip_off.x) * clip_scale.x, 0.0f, static_cast<float>(fb_width));
            const float clip_min_y = std::clamp((cmd.ClipRect.y - clip_off.y) * clip_scale.y, 0.0f, static_cast<float>(fb_height));
            const float clip_max_x = std::clamp((cmd.ClipRect.z - clip_off.x) * clip_scale.x, 0.0f, static_cast<float>(fb_width));
            const float clip_max_y = std::clamp((cmd.ClipRect.w - clip_off.y) * clip_scale.y, 0.0f, static_cast<float>(fb_height));
            if (clip_max_x <= clip_min_x || clip_max_y <= clip_min_y)
                continue;

            const D3DVIEWPORT8 vp{
                .X = static_cast<DWORD>(clip_min_x),
                .Y = static_cast<DWORD>(clip_min_y),
                .Width = static_cast<DWORD>(clip_max_x - clip_min_x),
                .Height = static_cast<DWORD>(clip_max_y - clip_min_y),
                .MinZ = 0.0f,
                .MaxZ = 1.0f,
            };
            if (vp.Width == 0 || vp.Height == 0)
                continue;

            device->SetViewport(&vp);

            const float l = clip_off.x + (static_cast<float>(vp.X) / clip_scale.x) + 0.5f;
            const float r = clip_off.x + (static_cast<float>(vp.X + vp.Width) / clip_scale.x) + 0.5f;
            const float t = clip_off.y + (static_cast<float>(vp.Y) / clip_scale.y) + 0.5f;
            const float b = clip_off.y + (static_cast<float>(vp.Y + vp.Height) / clip_scale.y) + 0.5f;
            const D3DMATRIX proj = make_ortho_projection(l, r, t, b);
            device->SetTransform(D3DTS_PROJECTION, &proj);

            auto* texture = reinterpret_cast<IDirect3DTexture8*>(static_cast<std::uintptr_t>(cmd.GetTexID()));
            device->SetTexture(0, texture);
            device->SetIndices(bd->index_buffer.get(), static_cast<UINT>(global_vtx_offset + cmd.VtxOffset));
            device->DrawIndexedPrimitive(
                D3DPT_TRIANGLELIST,
                0,
                static_cast<UINT>(cmd_list->VtxBuffer.Size),
                static_cast<UINT>(global_idx_offset + cmd.IdxOffset),
                cmd.ElemCount / 3);
        }
        global_idx_offset += cmd_list->IdxBuffer.Size;
        global_vtx_offset += cmd_list->VtxBuffer.Size;
    }

    device->SetStreamSource(0, last_vb.get(), last_stride);
    device->SetIndices(last_ib.get(), last_base_vtx);
    device->SetVertexShader(last_vshader);
    device->SetPixelShader(last_pshader);
    device->SetViewport(&last_viewport);
    device->SetTransform(D3DTS_WORLD, &last_world);
    device->SetTransform(D3DTS_VIEW, &last_view);
    device->SetTransform(D3DTS_PROJECTION, &last_projection);
}

void ImGui_ImplDX8_UpdateTexture(ImTextureData* tex) noexcept
{
    auto* bd = get_backend_data();
    if (!bd || !bd->device || !tex)
        return;

    if (tex->Status == ImTextureStatus_WantCreate)
    {
        IM_ASSERT(tex->TexID == ImTextureID_Invalid && tex->BackendUserData == nullptr);
        IM_ASSERT(tex->Format == ImTextureFormat_RGBA32);

        IDirect3DTexture8* dx_tex = nullptr;
        const HRESULT hr = bd->device->CreateTexture(
            static_cast<UINT>(tex->Width),
            static_cast<UINT>(tex->Height),
            1,
            0,
            D3DFMT_A8R8G8B8,
            D3DPOOL_MANAGED,
            &dx_tex);
        if (FAILED(hr) || !dx_tex)
        {
            IM_ASSERT(SUCCEEDED(hr) && "Backend failed to create D3D8 texture!");
            return;
        }

        D3DLOCKED_RECT locked_rect{};
        if (SUCCEEDED(dx_tex->LockRect(0, &locked_rect, nullptr, 0)))
        {
            copy_texture_region(
                static_cast<const std::uint32_t*>(tex->GetPixels()),
                tex->Width * 4,
                static_cast<std::uint32_t*>(locked_rect.pBits),
                static_cast<int>(locked_rect.Pitch),
                tex->Width,
                tex->Height);
            dx_tex->UnlockRect(0);
        }

        tex->SetTexID(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(dx_tex)));
        tex->SetStatus(ImTextureStatus_OK);
    }
    else if (tex->Status == ImTextureStatus_WantUpdates)
    {
        auto* backend_tex = reinterpret_cast<IDirect3DTexture8*>(static_cast<std::uintptr_t>(tex->TexID));
        const RECT update_rect{
            .left = static_cast<LONG>(tex->UpdateRect.x),
            .top = static_cast<LONG>(tex->UpdateRect.y),
            .right = static_cast<LONG>(tex->UpdateRect.x + tex->UpdateRect.w),
            .bottom = static_cast<LONG>(tex->UpdateRect.y + tex->UpdateRect.h),
        };
        D3DLOCKED_RECT locked_rect{};
        if (SUCCEEDED(backend_tex->LockRect(0, &locked_rect, &update_rect, 0)))
        {
            for (const ImTextureRect& r : tex->Updates)
            {
                auto* dst_base = static_cast<std::uint32_t*>(locked_rect.pBits)
                    + (r.x - update_rect.left)
                    + (r.y - update_rect.top) * (locked_rect.Pitch / 4);
                copy_texture_region(
                    static_cast<const std::uint32_t*>(tex->GetPixelsAt(r.x, r.y)),
                    tex->Width * 4,
                    dst_base,
                    static_cast<int>(locked_rect.Pitch),
                    r.w,
                    r.h);
            }
            backend_tex->UnlockRect(0);
        }
        tex->SetStatus(ImTextureStatus_OK);
    }
    else if (tex->Status == ImTextureStatus_WantDestroy)
    {
        if (tex->TexID != ImTextureID_Invalid)
        {
            if (auto* backend_tex = reinterpret_cast<IDirect3DTexture8*>(static_cast<std::uintptr_t>(tex->TexID)))
            {
                backend_tex->Release();
                tex->SetTexID(ImTextureID_Invalid);
            }
        }
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
}

bool ImGui_ImplDX8_CreateDeviceObjects() noexcept
{
    const auto* bd = get_backend_data();
    if (!bd || !bd->device)
        return false;
    create_device_objects_for_platform_windows();
    return true;
}

void ImGui_ImplDX8_InvalidateDeviceObjects() noexcept
{
    auto* bd = get_backend_data();
    if (!bd || !bd->device)
        return;

    bd->vertex_buffer.reset();
    bd->index_buffer.reset();
    invalidate_device_objects_for_platform_windows();
}

void ImGui_ImplDX8_NewFrame() noexcept
{
    const auto* bd = get_backend_data();
    IM_ASSERT(bd != nullptr && "Context or backend not initialized! Did you call ImGui_ImplDX8_Init()?");
    IM_UNUSED(bd);
}

bool ImGui_ImplDX8_Init(IDirect3DDevice8* device) noexcept
{
    if (!device)
        return false;

    ImGuiIO& io = ImGui::GetIO();
    IMGUI_CHECKVERSION();
    IM_ASSERT(io.BackendRendererUserData == nullptr && "Already initialized a renderer backend!");

    auto* bd = IM_NEW(BackendData)();
    io.BackendRendererUserData = bd;
    io.BackendRendererName = "imgui_impl_dx8";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasViewports;

    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    platform_io.Renderer_TextureMaxWidth = kMaxTextureSize;
    platform_io.Renderer_TextureMaxHeight = kMaxTextureSize;
    platform_io.DrawCallback_ResetRenderState = &draw_callback_reset_render_state;
    platform_io.DrawCallback_SetSamplerLinear = &draw_callback_set_sampler_linear;
    platform_io.DrawCallback_SetSamplerNearest = &draw_callback_set_sampler_nearest;
    platform_io.Renderer_CreateWindow = &viewport_create_window;
    platform_io.Renderer_DestroyWindow = &viewport_destroy_window;
    platform_io.Renderer_SetWindowSize = &viewport_set_window_size;
    platform_io.Renderer_RenderWindow = &viewport_render_window;
    platform_io.Renderer_SwapBuffers = &viewport_swap_buffers;

    device->AddRef();
    bd->device.reset(device);

    return true;
}

void ImGui_ImplDX8_Shutdown() noexcept
{
    auto* bd = get_backend_data();
    IM_ASSERT(bd != nullptr && "No renderer backend to shutdown, or already shutdown?");
    ImGuiIO& io = ImGui::GetIO();
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();

    ImGui::DestroyPlatformWindows();

    for (ImTextureData* tex : platform_io.Textures)
    {
        if (tex->RefCount == 1)
        {
            tex->SetStatus(ImTextureStatus_WantDestroy);
            ImGui_ImplDX8_UpdateTexture(tex);
        }
    }

    ImGui_ImplDX8_InvalidateDeviceObjects();
    bd->device.reset();

    io.BackendRendererName = nullptr;
    io.BackendRendererUserData = nullptr;
    io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasViewports);
    platform_io.ClearRendererHandlers();
    IM_DELETE(bd);
}

#endif // #ifndef IMGUI_DISABLE
