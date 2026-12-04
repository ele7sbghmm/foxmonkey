#include "srr2_debug3d.h"

#include <d3d8.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace Srr2ImGui::Debug3D
{
    namespace
    {
        inline constexpr DWORD kDebugVertexFvf = D3DFVF_XYZ | D3DFVF_DIFFUSE;
        inline constexpr UINT kInitialTriVertices = 4096;
        inline constexpr UINT kInitialLineVertices = 8192;

        struct DebugVertex
        {
            float x;
            float y;
            float z;
            D3DCOLOR col;
        };
        static_assert(sizeof(DebugVertex) == 16);

        template <typename T>
        class ComPtr
        {
        public:
            constexpr ComPtr() noexcept = default;
            ComPtr(const ComPtr&) = delete;
            ComPtr& operator=(const ComPtr&) = delete;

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

            ~StateBlockGuard() noexcept
            {
                if (device_ && token_ != 0)
                {
                    device_->ApplyStateBlock(token_);
                    device_->DeleteStateBlock(token_);
                }
            }

        private:
            IDirect3DDevice8* device_ = nullptr;
            DWORD token_ = 0;
        };

        [[nodiscard]] constexpr D3DCOLOR to_dx8_argb(std::uint32_t abgr) noexcept
        {
            return static_cast<D3DCOLOR>(
                (abgr & 0xFF00FF00u) |
                ((abgr & 0x00FF0000u) >> 16) |
                ((abgr & 0x000000FFu) << 16));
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

        [[nodiscard]] D3DMATRIX make_pddi_perspective(const CameraParams& cam) noexcept
        {
            const float tan_half_fov = std::tan(cam.fov_rad * 0.5f);
            const float e = (std::abs(tan_half_fov) > 1e-6f) ? (1.0f / tan_half_fov) : 1.0f;
            const float f = e * cam.aspect;
            const float nea = (std::max)(cam.near_plane, 0.05f);
            const float fa = (std::max)(cam.far_plane, nea + 1.0f);
            const float c = fa / (fa - nea);
            const float d = -c * nea;

            D3DMATRIX m{};
            m._11 = e;
            m._22 = f;
            m._33 = c;
            m._34 = 1.0f;
            m._43 = d;
            return m;
        }

        struct BatchBuffer
        {
            ComPtr<IDirect3DVertexBuffer8> vb;
            UINT capacity = 0;

            bool upload(IDirect3DDevice8* device, const std::vector<DebugVertex>& vertices, UINT min_capacity) noexcept
            {
                if (vertices.empty())
                    return true;

                const UINT required = static_cast<UINT>(vertices.size());
                if (!vb || capacity < required)
                {
                    vb.reset();
                    capacity = (std::max)(required + (required / 2u), min_capacity);
                    if (FAILED(device->CreateVertexBuffer(
                        capacity * sizeof(DebugVertex),
                        D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
                        kDebugVertexFvf,
                        D3DPOOL_DEFAULT,
                        vb.put())))
                    {
                        capacity = 0;
                        return false;
                    }
                }

                BYTE* dst = nullptr;
                const UINT bytes = required * static_cast<UINT>(sizeof(DebugVertex));
                if (FAILED(vb->Lock(0, bytes, &dst, D3DLOCK_DISCARD)) || dst == nullptr)
                    return false;

                std::memcpy(dst, vertices.data(), bytes);
                vb->Unlock();
                return true;
            }
        };

        struct Debug3DState
        {
            CameraParams camera{};
            bool has_camera = false;
            bool depth_test = true;
            std::vector<DebugVertex> z_tris;
            std::vector<DebugVertex> z_lines;
            std::vector<DebugVertex> xray_tris;
            std::vector<DebugVertex> xray_lines;
            BatchBuffer tri_buffer;
            BatchBuffer line_buffer;
            BatchStats last_stats{};
        };

        Debug3DState g_State;
    }

    void BeginBatch(const CameraParams& camera, bool depth_test) noexcept
    {
        g_State.camera = camera;
        g_State.has_camera = (camera.fov_rad > 0.01f);
        g_State.depth_test = depth_test;
    }

    void AddLine(const Vec3& a, const Vec3& b, std::uint32_t abgr_color)
    {
        const D3DCOLOR col = to_dx8_argb(abgr_color);
        auto& dst = g_State.depth_test ? g_State.z_lines : g_State.xray_lines;
        dst.push_back(DebugVertex{ a.x, a.y, a.z, col });
        dst.push_back(DebugVertex{ b.x, b.y, b.z, col });
    }

    void AddTriangle(const Vec3& a, const Vec3& b, const Vec3& c, std::uint32_t abgr_color)
    {
        const D3DCOLOR col = to_dx8_argb(abgr_color);
        auto& dst = g_State.depth_test ? g_State.z_tris : g_State.xray_tris;
        dst.push_back(DebugVertex{ a.x, a.y, a.z, col });
        dst.push_back(DebugVertex{ b.x, b.y, b.z, col });
        dst.push_back(DebugVertex{ c.x, c.y, c.z, col });
    }

    void AddQuad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, std::uint32_t abgr_color)
    {
        const D3DCOLOR col = to_dx8_argb(abgr_color);
        auto& dst = g_State.depth_test ? g_State.z_tris : g_State.xray_tris;
        dst.push_back(DebugVertex{ a.x, a.y, a.z, col });
        dst.push_back(DebugVertex{ b.x, b.y, b.z, col });
        dst.push_back(DebugVertex{ c.x, c.y, c.z, col });

        dst.push_back(DebugVertex{ a.x, a.y, a.z, col });
        dst.push_back(DebugVertex{ c.x, c.y, c.z, col });
        dst.push_back(DebugVertex{ d.x, d.y, d.z, col });
    }

    BatchStats LastFrameStats() noexcept
    {
        return g_State.last_stats;
    }

    namespace Internal
    {
        void ResetFrame() noexcept
        {
            g_State.has_camera = false;
            g_State.z_tris.clear();
            g_State.z_lines.clear();
            g_State.xray_tris.clear();
            g_State.xray_lines.clear();
            g_State.last_stats = BatchStats{};
        }

        bool HasPendingGeometry() noexcept
        {
            return g_State.has_camera &&
                (!g_State.z_tris.empty() || !g_State.z_lines.empty() ||
                 !g_State.xray_tris.empty() || !g_State.xray_lines.empty());
        }

        void Flush(void* d3d_device) noexcept
        {
            auto* const device = static_cast<IDirect3DDevice8*>(d3d_device);
            if (!device || !HasPendingGeometry())
                return;

            ComPtr<IDirect3DSurface8> rt;
            if (FAILED(device->GetRenderTarget(rt.put())) || !rt)
                return;

            D3DSURFACE_DESC rt_desc{};
            if (FAILED(rt->GetDesc(&rt_desc)) || rt_desc.Width == 0 || rt_desc.Height == 0)
                return;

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

            const float vl = std::clamp(g_State.camera.view_l, 0.0f, 1.0f);
            const float vt = std::clamp(g_State.camera.view_t, 0.0f, 1.0f);
            const float vr = std::clamp(g_State.camera.view_r, 0.0f, 1.0f);
            const float vb = std::clamp(g_State.camera.view_b, 0.0f, 1.0f);
            const float width = static_cast<float>(rt_desc.Width);
            const float height = static_cast<float>(rt_desc.Height);

            const D3DVIEWPORT8 vp{
                .X = static_cast<DWORD>(vl * width),
                .Y = static_cast<DWORD>(vt * height),
                .Width = (std::max)(DWORD{ 1 }, static_cast<DWORD>((vr - vl) * width)),
                .Height = (std::max)(DWORD{ 1 }, static_cast<DWORD>((vb - vt) * height)),
                .MinZ = 0.0f,
                .MaxZ = 1.0f,
            };
            device->SetViewport(&vp);

            constexpr D3DMATRIX identity = make_identity_matrix();
            D3DMATRIX view_matrix{};
            std::memcpy(&view_matrix, g_State.camera.world_to_camera.data(), sizeof(D3DMATRIX));
            const D3DMATRIX proj_matrix = make_pddi_perspective(g_State.camera);

            device->SetTransform(D3DTS_WORLD, &identity);
            device->SetTransform(D3DTS_VIEW, &view_matrix);
            device->SetTransform(D3DTS_PROJECTION, &proj_matrix);

            device->SetPixelShader(0);
            device->SetVertexShader(kDebugVertexFvf);
            device->SetTexture(0, nullptr);
            device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
            device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
            device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            device->SetRenderState(D3DRS_LIGHTING, FALSE);
            device->SetRenderState(D3DRS_FOGENABLE, FALSE);
            device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
            device->SetRenderState(D3DRS_CLIPPING, TRUE);
            device->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
            device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
            device->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);

            device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

            int total_tris = 0;
            int total_lines = 0;
            int draw_calls = 0;

            const auto flush_pass = [&](const std::vector<DebugVertex>& tris, const std::vector<DebugVertex>& lines, DWORD z_enable) noexcept {
                const UINT tri_count = static_cast<UINT>(tris.size() / 3u);
                const UINT line_count = static_cast<UINT>(lines.size() / 2u);
                if (tri_count == 0 && line_count == 0)
                {
                    return;
                }

                device->SetRenderState(D3DRS_ZENABLE, z_enable);

                if (tri_count > 0 && g_State.tri_buffer.upload(device, tris, kInitialTriVertices))
                {
                    device->SetStreamSource(0, g_State.tri_buffer.vb.get(), sizeof(DebugVertex));
                    device->DrawPrimitive(D3DPT_TRIANGLELIST, 0, tri_count);
                    total_tris += static_cast<int>(tri_count);
                    ++draw_calls;
                }
                if (line_count > 0 && g_State.line_buffer.upload(device, lines, kInitialLineVertices))
                {
                    device->SetStreamSource(0, g_State.line_buffer.vb.get(), sizeof(DebugVertex));
                    device->DrawPrimitive(D3DPT_LINELIST, 0, line_count);
                    total_lines += static_cast<int>(line_count);
                    ++draw_calls;
                }
            };

            flush_pass(g_State.z_tris, g_State.z_lines, D3DZB_TRUE);
            flush_pass(g_State.xray_tris, g_State.xray_lines, D3DZB_FALSE);

            g_State.last_stats = BatchStats{
                .triangle_count = total_tris,
                .line_count = total_lines,
                .draw_calls = draw_calls,
            };

            device->SetStreamSource(0, last_vb.get(), last_stride);
            device->SetVertexShader(last_vshader);
            device->SetPixelShader(last_pshader);
            device->SetViewport(&last_viewport);
            device->SetTransform(D3DTS_WORLD, &last_world);
            device->SetTransform(D3DTS_VIEW, &last_view);
            device->SetTransform(D3DTS_PROJECTION, &last_projection);
        }

        void InvalidateDeviceObjects() noexcept
        {
            g_State.tri_buffer.vb.reset();
            g_State.tri_buffer.capacity = 0;
            g_State.line_buffer.vb.reset();
            g_State.line_buffer.capacity = 0;
        }
    }
}
