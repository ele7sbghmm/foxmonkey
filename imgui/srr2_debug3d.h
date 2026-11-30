#pragma once

#include <array>
#include <cstdint>

namespace Srr2ImGui::Debug3D
{
    struct Vec3
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    struct CameraParams
    {
        std::array<float, 16> world_to_camera{};
        float fov_rad = 1.0f;
        float aspect = 1.0f;
        float near_plane = 0.5f;
        float far_plane = 1000.0f;
        float view_l = 0.0f;
        float view_t = 0.0f;
        float view_r = 1.0f;
        float view_b = 1.0f;
    };

    struct BatchStats
    {
        int triangle_count = 0;
        int line_count = 0;
        int draw_calls = 0;
    };

    void BeginBatch(const CameraParams& camera, bool depth_test) noexcept;
    void AddLine(const Vec3& a, const Vec3& b, std::uint32_t abgr_color);
    void AddTriangle(const Vec3& a, const Vec3& b, const Vec3& c, std::uint32_t abgr_color);
    void AddQuad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, std::uint32_t abgr_color);
    [[nodiscard]] BatchStats LastFrameStats() noexcept;

    namespace Internal
    {
        void ResetFrame() noexcept;
        [[nodiscard]] bool HasPendingGeometry() noexcept;
        void Flush(void* d3d_device) noexcept;
        void InvalidateDeviceObjects() noexcept;
    }
}
