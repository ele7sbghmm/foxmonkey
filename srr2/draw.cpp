#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d8.h>

#include <cmath>
#include <cctype>
#include <cstdint>
#include <algorithm>
#include <vector>

#include <p3d/utility.hpp>
#include <p3d/context.hpp>
#include <p3d/view.hpp>
#include <p3d/camera.hpp>
#include <p3d/pointcamera.hpp>
#include <pddi/dx8/display.hpp>
#include <worldsim/avatarmanager.h>
#include <worldsim/avatar.h>
#include <worldsim/coins/coinmanager.h>
#include <worldsim/redbrick/vehicle.h>
#include <worldsim/vehiclecentral.h>
#include <worldsim/character/character.h>
#include <camera/supercammanager.h>
#include <camera/supercamcentral.h>
#include <camera/supercam.h>
#include <presentation/gui/guisystem.h>
#include <presentation/gui/ingame/guimanageringame.h>
#include <presentation/gui/ingame/guiscreenhud.h>
#include <presentation/gui/utility/hudmap.h>
#include <presentation/gui/utility/hudmapcam.h>
#include <pure3dobject.h>
#include <render/RenderManager/RenderManager.h>
#include <render/Culling/WorldScene.h>
#include <render/Culling/SpatialTreeIter.h>
#include <render/Culling/SpatialTree.h>
#include <render/Culling/SpatialNode.h>
#include <render/Culling/SphereSP.h>
#include <render/Culling/BoxPts.h>
#include <render/DSG/FenceEntityDSG.h>
#include <meta/triggervolumetracker.h>
#include <meta/triggervolume.h>
#include <meta/recttriggervolume.h>
#include <meta/spheretriggervolume.h>
#include <meta/triggerlocator.h>
#include <meta/locator.h>
#include <meta/locatortypes.h>
#include <meta/occlusionlocator.h>
#include <meta/eventlocator.h>
#include <meta/zoneeventlocator.h>

#include "draw.h"
#include "gui.h"
#include "server.h"

namespace Draw {

enum Axis : char { LEAF = -1, X, Y, Z };

constexpr DWORD FVF_3D = D3DFVF_XYZ | D3DFVF_DIFFUSE;
constexpr DWORD FVF_2D = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

static IDirect3DDevice8* s_device = nullptr;
static IDirect3DDevice8* s_stateBlockDevice = nullptr;
static DWORD             s_stateBlock = 0;

static std::vector<Vertex3D> s_linesDepth;
static std::vector<Vertex3D> s_linesOverlay;
static std::vector<Vertex2D> s_lines2D;
static std::vector<Vertex2D> s_tris2D;

static constexpr float kPi = 3.14159265358979323846f;

void Init(IDirect3DDevice8* device) {
    s_device = device;
}

//------------------------------------------------------------------------------
// Vector helpers
//------------------------------------------------------------------------------
static float Dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static Vec3 Cross(Vec3 a, Vec3 b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

static float LengthSq(Vec3 v) {
    return Dot(v, v);
}

static Vec3 Normalize(Vec3 v) {
    float lenSq = LengthSq(v);
    if (lenSq <= 1e-12f) {
        return { 0.0f, 0.0f, 0.0f };
    }
    float invLen = 1.0f / std::sqrt(lenSq);
    return v * invLen;
}

// Builds two unit axes (u, v) spanning the plane perpendicular to unit normal n.
static void OrthonormalBasis(Vec3 n, Vec3& u, Vec3& v) {
    Vec3 ref = (std::fabs(n.y) < 0.99f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
    u = Normalize(Cross(n, ref));
    v = Cross(n, u);
}

static D3DMATRIX IdentityMatrix() {
    D3DMATRIX m{};
    m._11 = m._22 = m._33 = m._44 = 1.0f;
    return m;
}

static int ClampSegments(int segments) {
    if (segments < 3) return 3;
    if (segments > 4096) return 4096;
    return segments;
}

//------------------------------------------------------------------------------
// 3D Primitives (all decompose into AddLine)
//------------------------------------------------------------------------------
void AddLine(const Vec3& a, const Vec3& b, uint32_t color, bool depthTest) {
    auto& batch = depthTest ? s_linesDepth : s_linesOverlay;
    auto col = static_cast<DWORD>(color);
    batch.push_back({ { a.x, a.y, a.z }, col });
    batch.push_back({ { b.x, b.y, b.z }, col });
}

void AddRay(const Vec3& origin, const Vec3& dir, float length, uint32_t color, bool depthTest) {
    Vec3 n = Normalize(dir);
    if (LengthSq(n) <= 1e-12f) {
        return;
    }
    AddLine(origin, origin + n * length, color, depthTest);
}

void AddArrow(const Vec3& a, const Vec3& b, float headSize, uint32_t color, bool depthTest) {
    AddLine(a, b, color, depthTest);

    Vec3 delta = b - a;
    float lenSq = LengthSq(delta);
    if (lenSq <= 1e-10f) {
        return;
    }
    float len = std::sqrt(lenSq);
    Vec3 dir = delta * (1.0f / len);

    // Clamp arrowhead so very short arrows don't invert past the tail.
    float hs = (headSize > len * 0.5f) ? (len * 0.5f) : headSize;
    if (hs <= 0.0f) {
        return;
    }

    Vec3 u, v;
    OrthonormalBasis(dir, u, v);

    Vec3 base = b - dir * hs;
    float w = hs * 0.4f;
    AddLine(b, base + u * w, color, depthTest);
    AddLine(b, base - u * w, color, depthTest);
    AddLine(b, base + v * w, color, depthTest);
    AddLine(b, base - v * w, color, depthTest);
}

void AddPlus(const Vec3& center, float y, float size, uint32_t color, bool depthTest) {
    return;
    AddLine(Vec3{ center.x - size, y, center.z }, Vec3{ center.x + size, y, center.z }, color, depthTest);
    AddLine(Vec3{ center.x, y, center.z - size }, Vec3{ center.x, y, center.z + size }, color, depthTest);
}

void AddCross(const Vec3& center, float size, uint32_t color, bool depthTest) {
    AddLine(center - Vec3{ size, 0.0f, 0.0f }, center + Vec3{ size, 0.0f, 0.0f }, color, depthTest);
    AddLine(center - Vec3{ 0.0f, size, 0.0f }, center + Vec3{ 0.0f, size, 0.0f }, color, depthTest);
    AddLine(center - Vec3{ 0.0f, 0.0f, size }, center + Vec3{ 0.0f, 0.0f, size }, color, depthTest);
}

void AddAxes(const Vec3& origin, const Vec3& right, const Vec3& up, const Vec3& forward, float scale, bool depthTest) {
    AddLine(origin, origin + right   * scale, Color::Red,   depthTest);
    AddLine(origin, origin + up      * scale, Color::Green, depthTest);
    AddLine(origin, origin + forward * scale, Color::Blue,  depthTest);
}

void AddCircle(const Vec3& center, const Vec3& normal, float radius, uint32_t color, int segments, bool depthTest) {
    if (radius <= 0.0f) {
        return;
    }
    segments = ClampSegments(segments);

    Vec3 n = Normalize(normal);
    if (LengthSq(n) <= 1e-12f) {
        n = { 0.0f, 1.0f, 0.0f };
    }

    Vec3 u, v;
    OrthonormalBasis(n, u, v);

    const float step = (2.0f * kPi) / static_cast<float>(segments);
    Vec3 prev = center + u * radius;
    for (int i = 1; i <= segments; ++i) {
        float angle = (i == segments) ? 0.0f : (step * static_cast<float>(i));
        Vec3 curr = center + (u * std::cos(angle) + v * std::sin(angle)) * radius;
        AddLine(prev, curr, color, depthTest);
        prev = curr;
    }
}

void AddCircle(const Vec3& center, float radius, uint32_t color, int segments, bool depthTest) {
    AddCircle(center, Vec3{ 0.0f, 1.0f, 0.0f }, radius, color, segments, depthTest);
}

void AddSphere(const Vec3& center, float radius, uint32_t color, int segments, bool depthTest) {
    AddCircle(center, Vec3{ 1.0f, 0.0f, 0.0f }, radius, color, segments, depthTest);
    AddCircle(center, Vec3{ 0.0f, 1.0f, 0.0f }, radius, color, segments, depthTest);
    AddCircle(center, Vec3{ 0.0f, 0.0f, 1.0f }, radius, color, segments, depthTest);
}

void AddAABB(const Vec3& min, const Vec3& max, uint32_t color, bool depthTest) {
    Vec3 c[8] = {
        { min.x, min.y, min.z },
        { max.x, min.y, min.z },
        { max.x, min.y, max.z },
        { min.x, min.y, max.z },
        { min.x, max.y, min.z },
        { max.x, max.y, min.z },
        { max.x, max.y, max.z },
        { min.x, max.y, max.z },
    };

    for (int i = 0; i < 4; ++i) {
        int next = (i + 1) & 3;
        AddLine(c[i],     c[next],     color, depthTest); // Bottom face
        AddLine(c[i + 4], c[next + 4], color, depthTest); // Top face
        AddLine(c[i],     c[i + 4],    color, depthTest); // Vertical edges
    }
}

void AddBox(const Vec3& center, const Vec3& halfExtents, uint32_t color, bool depthTest) {
    AddAABB(center - halfExtents, center + halfExtents, color, depthTest);
}

void AddOBB(const Vec3& center, const Vec3& axisX, const Vec3& axisY, const Vec3& axisZ, const Vec3& halfExtents, uint32_t color, bool depthTest) {
    Vec3 ax = axisX * halfExtents.x;
    Vec3 ay = axisY * halfExtents.y;
    Vec3 az = axisZ * halfExtents.z;

    Vec3 c[8] = {
        center - ax - ay - az,
        center + ax - ay - az,
        center + ax - ay + az,
        center - ax - ay + az,
        center - ax + ay - az,
        center + ax + ay - az,
        center + ax + ay + az,
        center - ax + ay + az,
    };

    for (int i = 0; i < 4; ++i) {
        int next = (i + 1) & 3;
        AddLine(c[i],     c[next],     color, depthTest);
        AddLine(c[i + 4], c[next + 4], color, depthTest);
        AddLine(c[i],     c[i + 4],    color, depthTest);
    }
}

void AddRectXZ(float minX, float minZ, float maxX, float maxZ, float y, uint32_t color, bool depthTest) {
    Vec3 p0{ minX, y, minZ };
    Vec3 p1{ maxX, y, minZ };
    Vec3 p2{ maxX, y, maxZ };
    Vec3 p3{ minX, y, maxZ };
    AddLine(p0, p1, color, depthTest);
    AddLine(p1, p2, color, depthTest);
    AddLine(p2, p3, color, depthTest);
    AddLine(p3, p0, color, depthTest);
}

static Vec3 ToVec3(const rmt::Vector& v) {
    return Vec3{ v.x, v.y, v.z };
}

void AddPlaneGrid(const Vec3& center, const Vec3& right, const Vec3& up, float halfW, float halfH, int divs, uint32_t borderColor, uint32_t gridColor, bool depthTest) {
    if (divs < 1) divs = 1;
    if (divs > 64) divs = 64;

    Vec3 r = Normalize(right);
    Vec3 u = Normalize(up);
    if (LengthSq(r) <= 1e-12f || LengthSq(u) <= 1e-12f) return;

    Vec3 c0 = center - r * halfW - u * halfH;
    Vec3 c1 = center + r * halfW - u * halfH;
    Vec3 c2 = center + r * halfW + u * halfH;
    Vec3 c3 = center - r * halfW + u * halfH;

    AddLine(c0, c1, borderColor, depthTest);
    AddLine(c1, c2, borderColor, depthTest);
    AddLine(c2, c3, borderColor, depthTest);
    AddLine(c3, c0, borderColor, depthTest);

    for (int i = 1; i < divs; ++i) {
        float t = -1.0f + 2.0f * (static_cast<float>(i) / static_cast<float>(divs));
        AddLine(center + r * (halfW * t) - u * halfH, center + r * (halfW * t) + u * halfH, gridColor, depthTest);
        AddLine(center - r * halfW + u * (halfH * t), center + r * halfW + u * (halfH * t), gridColor, depthTest);
    }
}

void AddCone(const Vec3& apex, const Vec3& dir, float length, float halfAngleRad, uint32_t color, int segments, bool depthTest) {
    if (length <= 0.0f) return;
    segments = ClampSegments(segments);
    Vec3 d = Normalize(dir);
    if (LengthSq(d) <= 1e-12f) return;

    float radius = length * std::tan(halfAngleRad);
    Vec3 baseCenter = apex + d * length;
    AddCircle(baseCenter, d, radius, color, segments, depthTest);

    Vec3 u, v;
    OrthonormalBasis(d, u, v);
    const int spokes = (segments >= 4) ? 4 : segments;
    const float step = (2.0f * kPi) / static_cast<float>(spokes);
    for (int i = 0; i < spokes; ++i) {
        float a = step * static_cast<float>(i);
        Vec3 pt = baseCenter + (u * std::cos(a) + v * std::sin(a)) * radius;
        AddLine(apex, pt, color, depthTest);
    }
}

void AddCylinderXZ(const Vec3& center, float radius, float halfHeight, uint32_t color, int segments, bool depthTest) {
    if (radius <= 0.0f) return;
    segments = ClampSegments(segments);

    Vec3 top{ center.x, center.y + halfHeight, center.z };
    Vec3 bot{ center.x, center.y - halfHeight, center.z };
    AddCircle(top, radius, color, segments, depthTest);
    AddCircle(bot, radius, color, segments, depthTest);

    const float step = (2.0f * kPi) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        float a = step * static_cast<float>(i);
        float dx = std::cos(a) * radius;
        float dz = std::sin(a) * radius;
        AddLine(Vec3{ center.x + dx, bot.y, center.z + dz }, Vec3{ center.x + dx, top.y, center.z + dz }, color, depthTest);
    }
}

void AddFrustum(tCamera* cam, float nearDist, float farDist, uint32_t color, bool depthTest) {
    if (!cam) return;
    float fov = 0.0f, aspect = 1.0f;
    cam->GetFOV(&fov, &aspect);
    if (aspect <= 1e-6f) aspect = 1.0f;

    float halfW = std::tan(fov * 0.5f);
    float halfH = halfW / aspect;

    rmt::Vector n0(-halfW * nearDist,  halfH * nearDist, nearDist);
    rmt::Vector n1( halfW * nearDist,  halfH * nearDist, nearDist);
    rmt::Vector n2( halfW * nearDist, -halfH * nearDist, nearDist);
    rmt::Vector n3(-halfW * nearDist, -halfH * nearDist, nearDist);

    rmt::Vector f0(-halfW * farDist,  halfH * farDist, farDist);
    rmt::Vector f1( halfW * farDist,  halfH * farDist, farDist);
    rmt::Vector f2( halfW * farDist, -halfH * farDist, farDist);
    rmt::Vector f3(-halfW * farDist, -halfH * farDist, farDist);

    rmt::Vector wn[4], wf[4];
    cam->CameraToWorld(n0, &wn[0]);
    cam->CameraToWorld(n1, &wn[1]);
    cam->CameraToWorld(n2, &wn[2]);
    cam->CameraToWorld(n3, &wn[3]);
    cam->CameraToWorld(f0, &wf[0]);
    cam->CameraToWorld(f1, &wf[1]);
    cam->CameraToWorld(f2, &wf[2]);
    cam->CameraToWorld(f3, &wf[3]);

    for (int i = 0; i < 4; ++i) {
        int next = (i + 1) & 3;
        AddLine(ToVec3(wn[i]), ToVec3(wn[next]), color, depthTest);
        AddLine(ToVec3(wf[i]), ToVec3(wf[next]), color, depthTest);
        AddLine(ToVec3(wn[i]), ToVec3(wf[i]), color, depthTest);
    }
}

//------------------------------------------------------------------------------
// 2D Screen-space Primitives
//------------------------------------------------------------------------------
void AddLine2D(float x0, float y0, float x1, float y1, uint32_t color) {
    DWORD col = static_cast<DWORD>(color);
    s_lines2D.push_back({ x0, y0, 0.0f, 1.0f, col });
    s_lines2D.push_back({ x1, y1, 0.0f, 1.0f, col });
}

void AddRect2D(float x, float y, float w, float h, uint32_t color, bool filled) {
    if (!filled) {
        AddLine2D(x,     y,     x + w, y,     color);
        AddLine2D(x + w, y,     x + w, y + h, color);
        AddLine2D(x + w, y + h, x,     y + h, color);
        AddLine2D(x,     y + h, x,     y,     color);
        return;
    }

    DWORD col = static_cast<DWORD>(color);
    Vertex2D tl{ x,     y,     0.0f, 1.0f, col };
    Vertex2D tr{ x + w, y,     0.0f, 1.0f, col };
    Vertex2D br{ x + w, y + h, 0.0f, 1.0f, col };
    Vertex2D bl{ x,     y + h, 0.0f, 1.0f, col };

    s_tris2D.push_back(tl); s_tris2D.push_back(tr); s_tris2D.push_back(br);
    s_tris2D.push_back(tl); s_tris2D.push_back(br); s_tris2D.push_back(bl);
}

void AddCircle2D(float cx, float cy, float radius, uint32_t color, int segments) {
    if (radius <= 0.0f) {
        return;
    }
    segments = ClampSegments(segments);

    const float step = (2.0f * kPi) / static_cast<float>(segments);
    float px = cx + radius;
    float py = cy;
    for (int i = 1; i <= segments; ++i) {
        float angle = (i == segments) ? 0.0f : (step * static_cast<float>(i));
        float nx = cx + std::cos(angle) * radius;
        float ny = cy + std::sin(angle) * radius;
        AddLine2D(px, py, nx, ny, color);
        px = nx;
        py = ny;
    }
}

void AddCross2D(float cx, float cy, float size, uint32_t color) {
    AddLine2D(cx - size, cy, cx + size, cy, color);
    AddLine2D(cx, cy - size, cx, cy + size, color);
}

void AddArrow2D(float x0, float y0, float x1, float y1, float headSize, uint32_t color) {
    AddLine2D(x0, y0, x1, y1, color);
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 1e-4f || headSize <= 0.0f) return;

    float hs = (headSize > len * 0.5f) ? (len * 0.5f) : headSize;
    float ux = dx / len;
    float uy = dy / len;
    float px = -uy;
    float py = ux;
    float bx = x1 - ux * hs;
    float by = y1 - uy * hs;
    float w = hs * 0.45f;
    AddLine2D(x1, y1, bx + px * w, by + py * w, color);
    AddLine2D(x1, y1, bx - px * w, by - py * w, color);
}

bool ViewToDeviceXY(float viewX, float viewY, float& outX, float& outY) {
    if (!p3d::context || !p3d::display) return false;
    tView* view = p3d::context->GetView();
    if (!view) {
        float w = static_cast<float>(p3d::display->GetWidth());
        float h = static_cast<float>(p3d::display->GetHeight());
        float aspect = (h > 0.0f) ? (w / h) : (4.0f / 3.0f);
        outX = (viewX + 0.5f) * w;
        outY = (1.0f - (viewY * aspect + 0.5f)) * h;
        return std::isfinite(outX) && std::isfinite(outY);
    }

    rmt::Vector screen, dev;
    view->ViewToScreen(rmt::Vector(viewX, viewY, 1.0f), &screen);
    p3d::context->ScreenToDevice(screen, &dev);
    outX = dev.x;
    outY = dev.y;
    return std::isfinite(outX) && std::isfinite(outY);
}

//------------------------------------------------------------------------------
// Flush: save Pure3D's D3D8 state, render batches via DrawPrimitiveUP, restore
//------------------------------------------------------------------------------
static void ClearBatches() {
    s_linesDepth.clear();
    s_linesOverlay.clear();
}

static void ClearBatchesRHW() {
    s_lines2D.clear();
    s_tris2D.clear();
}

static IDirect3DDevice8* ResolveDevice() {
    if (s_device) return s_device;
    if (p3d::display) {
        return static_cast<d3dDisplay*>(p3d::display)->GetD3DDevice();
    }
    return nullptr;
}

static bool ValidateStateBlock(IDirect3DDevice8* dev) {
    if (!dev) return false;

    if (s_stateBlockDevice != dev) {
        if (s_stateBlock && s_stateBlockDevice) {
            s_stateBlockDevice->DeleteStateBlock(s_stateBlock);
        }
        s_stateBlock = 0;
        s_stateBlockDevice = dev;
    }
    if (!s_stateBlock) {
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &s_stateBlock))) {
            return false;
        }
    } else if (FAILED(dev->CaptureStateBlock(s_stateBlock))) {
        dev->DeleteStateBlock(s_stateBlock);
        s_stateBlock = 0;
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &s_stateBlock))) {
            return false;
        }
    }
    return true;
}

static void SetupDebugRenderState(IDirect3DDevice8* dev) {
    // Configure clean fixed-function vertex-color rendering without modifying
    // Pure3D's shadowed d3dState (ApplyStateBlock restores everything).
    dev->SetPixelShader(0);
    dev->SetTexture(0, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_COLORVERTEX, TRUE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_DISABLE);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE,
        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
}

void Flush() {
    if (Gui::g_DrawTriggerVolumes)     DrawTriggerVolumes();
    if (Gui::g_DrawCoinSingularity)    DrawCoinSingularity();
    if (Gui::g_DrawHudMapSingularity)  DrawHudMapSingularity();
    if (Gui::g_DrawCameraAlignment)    DrawCameraAlignmentSingularities();
    if (Gui::g_DrawOtherSingularities) DrawOtherWorldToViewAndHeadingBugs();

    if (s_linesDepth.empty() && s_linesOverlay.empty()) return;

    SendVertices(s_linesOverlay);

    IDirect3DDevice8* dev = ResolveDevice();
    if (!dev || !p3d::context || !ValidateStateBlock(dev)) {
        ClearBatches();
        return;
    }

    SetupDebugRenderState(dev);

    // Pure3D leaves D3DTS_VIEW as Identity and multiplies World*View into
    // D3DTS_WORLD, while keeping the active perspective D3DTS_PROJECTION.
    D3DMATRIX world = IdentityMatrix();
    dev->SetTransform(D3DTS_WORLD, &world);
    dev->SetTransform(D3DTS_VIEW, reinterpret_cast<const D3DMATRIX*>(p3d::context->GetViewMatrix()));
    dev->SetVertexShader(FVF_3D);

    if (s_linesDepth.size() >= 2) {
        dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        dev->DrawPrimitiveUP(D3DPT_LINELIST,
            static_cast<UINT>(s_linesDepth.size() / 2),
            s_linesDepth.data(), sizeof(Vertex3D));
    }

    if (s_linesOverlay.size() >= 2) {
        dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        dev->DrawPrimitiveUP(D3DPT_LINELIST,
            static_cast<UINT>(s_linesOverlay.size() / 2),
            s_linesOverlay.data(), sizeof(Vertex3D));
    }

    dev->ApplyStateBlock(s_stateBlock);
    ClearBatches();
}

void FlushRHW() {
    if (s_lines2D.empty() && s_tris2D.empty()) return;

    IDirect3DDevice8* dev = ResolveDevice();
    if (!dev || !p3d::context || !ValidateStateBlock(dev)) {
        ClearBatchesRHW();
        return;
    }

    SetupDebugRenderState(dev);

    // 2D screen-space batches: XYZRHW ignores World/View/Projection matrices.
    dev->SetVertexShader(FVF_2D);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);

    if (s_tris2D.size() >= 3) {
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,
            static_cast<UINT>(s_tris2D.size() / 3),
            s_tris2D.data(), sizeof(Vertex2D));
    }

    if (s_lines2D.size() >= 2) {
        dev->DrawPrimitiveUP(D3DPT_LINELIST,
            static_cast<UINT>(s_lines2D.size() / 2),
            s_lines2D.data(), sizeof(Vertex2D));
    }

    dev->ApplyStateBlock(s_stateBlock);
    ClearBatchesRHW();
}

//------------------------------------------------------------------------------
// Spatial / Vision Node Visualization (WorldScene debugging)
//------------------------------------------------------------------------------
static int CountNodeRenderables(const SpatialNode& node) {
    return node.mSEntityElems.mUseSize
         + node.mAnimCollElems.mUseSize
         + node.mAnimElems.mUseSize
         + node.mDPhysElems.mUseSize
         + node.mSPhysElems.mUseSize;
}

void AddFencesSpatialTree(const SpatialTree* tree) {
    if (!tree || !tree->mTreeNodes.mpData) return;

    for (int i = 0; i < tree->mTreeNodes.mSize; ++i) {
        const SpatialNode& node = tree->mTreeNodes.mpData[i].mData;
        for (int j = node.mFenceElems.mUseSize; j-- > 0;) {
            if (const FenceEntityDSG* fence = node.mFenceElems.mpData[j]) {
                AddFence(fence, true, false);
            }
        }
    }
}

void AddFence(const FenceEntityDSG* fence, bool active, bool overflow) {
    if (!fence) return;

    uint32_t color = overflow ? Color::Green : active ? Color::DarkRed : Color::White;
    Vec3 start{ fence->mStartPoint.x, 0.f, fence->mStartPoint.z };
    Vec3 end{ fence->mEndPoint.x, 0.f, fence->mEndPoint.z };
    AddLine(start, end, color, false);
}

void AddNodeAxis(const SpatialNode* node, bool isCurrentLeaf, bool intersect) {
    if (!node) return;

    auto axis = static_cast<Axis>(node->mSubDivPlane.mAxis);
    const auto& min = reinterpret_cast<const Vec3&>(node->mBBox.mBounds.mMin);
    const auto& max = reinterpret_cast<const Vec3&>(node->mBBox.mBounds.mMax);
    const float pos = node->mSubDivPlane.mPosn;

    uint32_t color = intersect ? Color::Green : (isCurrentLeaf ? Color::Red : Color::White);
    if (axis == X) {
        AddLine(Vec3{ pos, 0.f, min.z }, Vec3{ pos, 0.f, max.z }, color, false);
    } else if (axis == Z) {
        AddLine(Vec3{ min.x, 0.f, pos }, Vec3{ max.x, 0.f, pos }, color, false);
    }
}

void DrawNode(const SpatialNode* node, bool isCurrentLeaf, bool intersect) {
    if (!node) return;
    AddNodeAxis(node, isCurrentLeaf, intersect);
}

void DrawAllNodes(const WorldScene* ws) {
    if (!ws || !ws->mpStaticTree || !ws->mpStaticTree->mTreeNodes.mpData ||
        !ws->mStaticTreeWalker.mNodeMarks.mpData || !ws->mStaticTreeWalker.mpRootNode) {
        return;
    }

    const auto& binNodes = ws->mpStaticTree->mTreeNodes;
    const int nodeCount = (binNodes.mSize < ws->mStaticTreeWalker.mNodeMarks.mSize)
        ? binNodes.mSize
        : ws->mStaticTreeWalker.mNodeMarks.mSize;

    // A. Camera culling volumes: View Sphere vs. Vision Cone.
    const float drawDist = (ws->mDrawDist > 0.0f) ? ws->mDrawDist : 0.0f;
    const Vec3 camPos{ ws->mViewPosn.x, ws->mViewPosn.y, ws->mViewPosn.z };
    const Vec3 viewDir{ ws->mViewVector.x, ws->mViewVector.y, ws->mViewVector.z };
    const float viewSphereRadius = drawDist * 0.5f;
    const Vec3 viewSphereCenter = camPos + viewDir * viewSphereRadius;

    // Camera view direction ray.
    AddLine(camPos, camPos + viewDir * drawDist, Color::Yellow, false);

    // Vision cone (SetVisCone / IsSphereInCone) projected onto y = 0.
    if (ws->mViewCosSqr > 0.0f && ws->mViewCosSqr <= 1.0f && drawDist > 0.0f) {
        const float xzLenSq = viewDir.x * viewDir.x + viewDir.z * viewDir.z;
        if (xzLenSq > 1e-8f) {
            const float invXzLen = 1.0f / std::sqrt(xzLenSq);
            const float vx = viewDir.x * invXzLen;
            const float vz = viewDir.z * invXzLen;

            const float cosA = std::sqrt(ws->mViewCosSqr);
            const float sinSq = 1.0f - ws->mViewCosSqr;
            const float sinA = std::sqrt(sinSq > 0.0f ? sinSq : 0.0f);

            const Vec3 originXZ{ camPos.x, 0.f, camPos.z };
            const Vec3 leftDir{ vx * cosA - vz * sinA, 0.f, vz * cosA + vx * sinA };
            const Vec3 rightDir{ vx * cosA + vz * sinA, 0.f, vz * cosA - vx * sinA };
            const Vec3 leftEnd = originXZ + leftDir * drawDist;
            const Vec3 rightEnd = originXZ + rightDir * drawDist;

            AddLine(originXZ, leftEnd, Color::Orange, false);
            AddLine(originXZ, rightEnd, Color::Orange, false);
            AddLine(leftEnd, rightEnd, Color::Orange, false);
        }

        // SMALL_THING_CULL_DIST_SQR = 4000.0f cutoff ring for small objects (radius < 0.85f).
        AddCircle(Vec3{ camPos.x, 0.f, camPos.z }, std::sqrt(4000.0f), Color::Orange, 16, false);
    }

    // B. Gather actively tracked OcclusionLocators so we can detect STALE msFilterInvisible marks.
    std::vector<OcclusionLocator*> activeOccLocs;
    if (TriggerVolumeTracker* tvt = TriggerVolumeTracker::GetInstance()) {
        unsigned int trigCount = tvt->GetNumTriggers();
        for (unsigned int t = 0; t < trigCount; ++t) {
            TriggerVolume* tv = tvt->GetTrigger(t);
            if (!tv || !tv->IsPlayerTracking(0)) continue;
            TriggerLocator* tloc = tv->GetLocator();
            if (tloc && tloc->GetDataType() == LocatorType::OCCLUSION) {
                activeOccLocs.push_back(static_cast<OcclusionLocator*>(tloc));
            }
        }
    }

    auto isOwnedByActiveOccluder = [&](const Bounds3f& bounds) -> bool {
        for (OcclusionLocator* occLoc : activeOccLocs) {
            int numOcc = static_cast<int>(occLoc->GetNumOccTriggers());
            int total = static_cast<int>(occLoc->GetNumTriggers());
            int stop = (numOcc + 1 < total) ? (numOcc + 1) : total;
            for (int sub = 1; sub < stop; ++sub) {
                TriggerVolume* subVol = occLoc->GetTriggerVolume(sub);
                if (!subVol) continue;
                if (subVol->GetType() == TriggerVolume::SPHERE) {
                    rmt::Sphere s;
                    subVol->GetBoundingSphere(&s);
                    SphereSP occSphere;
                    occSphere.SetTo(s.centre, s.radius);
                    if (occSphere.CompareToXZ(bounds.mMin) <= 0.0f &&
                        occSphere.CompareToXZ(bounds.mMax) <= 0.0f) {
                        return true;
                    }
                } else {
                    rmt::Box3D b;
                    subVol->GetBoundingBox(&b);
                    BoxPts occBox;
                    occBox.mBounds.mMin.SetTo(b.low);
                    occBox.mBounds.mMax.SetTo(b.high);
                    if (occBox.CompareToXZ(bounds.mMin) <= 0.0f &&
                        occBox.CompareToXZ(bounds.mMax) <= 0.0f) {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    // C. Classify and draw all spatial tree nodes in pre-order.
    int occludedSubtreeEnd = -1;
    int staleSubtreeEnd = -1;
    Vector3f sphereCenter(viewSphereCenter.x, viewSphereCenter.y, viewSphereCenter.z);

    for (int i = 0; i < nodeCount; ++i) {
        auto& binNode = binNodes.mpData[i];
        const tMark mark = ws->mStaticTreeWalker.mNodeMarks.mpData[i];
        const SpatialNode& node = binNode.mData;

        Bounds3f bounds = node.mBBox.mBounds;
        const bool isOccludedRoot = (mark & SpatialTreeIter::msFilterInvisible) != 0;
        bool isStaleRoot = false;
        if (isOccludedRoot) {
            int subEnd = i + binNode.GetSubTreeSize();
            if (subEnd >= nodeCount) subEnd = nodeCount - 1;
            if (subEnd > occludedSubtreeEnd) occludedSubtreeEnd = subEnd;
            isStaleRoot = !isOwnedByActiveOccluder(bounds);
            if (isStaleRoot && subEnd > staleSubtreeEnd) staleSubtreeEnd = subEnd;
        }
        const bool isInOccludedSubtree = (i <= occludedSubtreeEnd);
        const bool isInStaleSubtree = (i <= staleSubtreeEnd);
        const bool isAlwaysVis = (mark & SpatialTreeIter::msFilterVisible) != 0;
        const bool isCamMarked = (mark & WorldScene::msVisible0) != 0;

        const bool intersectsViewSphere = bounds.IntersectsSphere(sphereCenter, viewSphereRadius);
        const int numRenderables = CountNodeRenderables(node);

        uint32_t color = Color::DarkGrey;
        if (isStaleRoot)
            color = Color::Red;
        else if (isInStaleSubtree)
            color = Color::Orange;
        else if (isOccludedRoot)
            color = Color::Magenta;
        else if (isInOccludedSubtree)
            color = RGBA(220, 40, 120, 220);
        else if (isAlwaysVis)
            color = Color::Cyan;
        else if (isCamMarked && !intersectsViewSphere)
            color = Color::Orange;
        else if (isCamMarked && numRenderables > 0)
            color = Color::Green;
        else if (isCamMarked)
            color = Color::White;
        else if (numRenderables > 0)
            color = Color::LightGrey;

        const float pos = node.mSubDivPlane.mPosn;
        const Axis axis = static_cast<Axis>(node.mSubDivPlane.mAxis);
        const auto& min = reinterpret_cast<const Vec3&>(node.mBBox.mBounds.mMin);
        const auto& max = reinterpret_cast<const Vec3&>(node.mBBox.mBounds.mMax);

        if (isStaleRoot) {
            AddRectXZ(min.x, min.z, max.x, max.z, 0.f, Color::Red, false);
            AddLine(Vec3{ min.x, 0.f, min.z }, Vec3{ max.x, 0.f, max.z }, Color::Red, false);
            AddLine(Vec3{ min.x, 0.f, max.z }, Vec3{ max.x, 0.f, min.z }, Color::Red, false);
            Vec3 mid{ (min.x + max.x) * 0.5f, 0.f, (min.z + max.z) * 0.5f };
            AddLine(mid, Vec3{ mid.x, 40.f, mid.z }, Color::Red, false);
        }

        if (axis == X) {
            AddLine(Vec3{ pos, 0.f, min.z }, Vec3{ pos, 0.f, max.z }, color, false);
        } else if (axis == Z) {
            AddLine(Vec3{ min.x, 0.f, pos }, Vec3{ max.x, 0.f, pos }, color, false);
        } else if (axis == LEAF) {
            Vec3 mid = (min + max) * 0.5f;
            mid.y = 0.f;
            AddPlus(mid, 0.f, 2.f, color, false);

            if ((isCamMarked || isAlwaysVis || isInStaleSubtree) && numRenderables > 0) {
                const float inset = 0.5f;
                if (max.x - min.x > inset * 2.f && max.z - min.z > inset * 2.f) {
                    AddRectXZ(min.x + inset, min.z + inset, max.x - inset, max.z - inset, 0.f, color, false);
                }
            }
            if (isInOccludedSubtree) {
                uint32_t xCol = isInStaleSubtree ? Color::Red : Color::Magenta;
                AddLine(Vec3{ mid.x - 1.5f, 0.f, mid.z - 1.5f }, Vec3{ mid.x + 1.5f, 0.f, mid.z + 1.5f }, xCol, false);
                AddLine(Vec3{ mid.x - 1.5f, 0.f, mid.z + 1.5f }, Vec3{ mid.x + 1.5f, 0.f, mid.z - 1.5f }, xCol, false);
            }
        }

        // Highlight Root Node (Node 0) if overflow elements fell back into it.
        if (i == 0 && numRenderables > 0) {
            AddRectXZ(min.x, min.z, max.x, max.z, 0.f, Color::Purple, false);
        }
    }

    // C. Highlight Player 0 position and the spatial leaf containing the player.
    if (GetAvatarManager()) {
        if (Avatar* av = GetAvatarManager()->GetAvatarForPlayer(0)) {
            if (av->IsInCar() ? (av->GetVehicle() != nullptr) : (av->GetCharacter() != nullptr)) {
                rmt::Vector p;
                av->GetPosition(p);
                Vec3 playerGround{ p.x, 0.f, p.z };
                AddPlus(playerGround, 0.f, 2.5f, Color::Magenta, false);
                AddCircle(playerGround, 3.0f, Color::Magenta, 16, false);

                Vector3f seekPt(p.x, p.y, p.z);
                const SpatialNode& playerLeaf = const_cast<WorldScene*>(ws)->mStaticTreeWalker.rSeekLeaf(seekPt);
                const auto& lmin = reinterpret_cast<const Vec3&>(playerLeaf.mBBox.mBounds.mMin);
                const auto& lmax = reinterpret_cast<const Vec3&>(playerLeaf.mBBox.mBounds.mMax);
                const float inset = 0.75f;
                if (lmax.x - lmin.x > inset * 2.f && lmax.z - lmin.z > inset * 2.f) {
                    AddRectXZ(lmin.x + inset, lmin.z + inset, lmax.x - inset, lmax.z - inset, 0.f, Color::Magenta, false);
                } else {
                    AddRectXZ(lmin.x, lmin.z, lmax.x, lmax.z, 0.f, Color::Magenta, false);
                }
            }
        }
    }
}

//------------------------------------------------------------------------------
// Singularity & Coordinate-Transform Bug Visualizers
//------------------------------------------------------------------------------
static tPointCamera* GetActivePlayerCamera() {
    if (!GetSuperCamManager()) return nullptr;
    SuperCamCentral* scc = GetSuperCamManager()->GetSCC(0);
    return scc ? scc->GetCamera() : nullptr;
}

static bool GetPlayerAvatarPos(rmt::Vector& outPos) {
    if (!GetAvatarManager()) return false;
    Avatar* av = GetAvatarManager()->GetAvatarForPlayer(0);
    if (!av) return false;
    if (av->IsInCar() ? (av->GetVehicle() == nullptr) : (av->GetCharacter() == nullptr)) {
        return false;
    }
    av->GetPosition(outPos);
    return true;
}

static uint32_t DepthRegimeColor(float camZ, float nearPlane) {
    if (camZ <= 0.0f) return Color::Red;
    if (camZ < nearPlane) return Color::Orange;
    return Color::Green;
}

static uint32_t DimColor(uint32_t base, uint8_t alpha = 140) {
    uint8_t r = static_cast<uint8_t>(((base >> 16) & 0xFF) / 2);
    uint8_t g = static_cast<uint8_t>(((base >>  8) & 0xFF) / 2);
    uint8_t b = static_cast<uint8_t>(( base        & 0xFF) / 2);
    return RGBA(r, g, b, alpha);
}

static uint32_t HsvToRGBA(float h, float s, float v, uint8_t alpha = 255) {
    h = h - std::floor(h);
    float r = v, g = v, b = v;
    float p = v * (1.0f - s);
    float sector = h * 6.0f;
    int i = static_cast<int>(std::floor(sector)) % 6;
    float f = sector - std::floor(sector);
    float q = v * (1.0f - s * f);
    float t = v * (1.0f - s * (1.0f - f));
    switch (i) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
    return RGBA(static_cast<uint8_t>(r * 255.0f),
                static_cast<uint8_t>(g * 255.0f),
                static_cast<uint8_t>(b * 255.0f),
                alpha);
}

static bool ContainsCaseInsensitive(const char* haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    if (!haystack || haystack[0] == '\0') return false;
    for (const char* p = haystack; *p != '\0'; ++p) {
        const char* h = p;
        const char* n = needle;
        while (*h != '\0' && *n != '\0' &&
               std::tolower(static_cast<unsigned char>(*h)) == std::tolower(static_cast<unsigned char>(*n))) {
            ++h;
            ++n;
        }
        if (*n == '\0') return true;
    }
    return false;
}

uint32_t GetLocatorTypeColor(int typeIdx, bool isActive) {
    uint32_t base = Color::LightGrey;
    switch (typeIdx) {
        case LocatorType::EVENT:             base = Color::Orange; break;
        case LocatorType::SCRIPT:            base = Color::Purple; break;
        case LocatorType::GENERIC:           base = Color::White; break;
        case LocatorType::CAR_START:         base = Color::Green; break;
        case LocatorType::SPLINE:            base = RGBA(90, 140, 255, 255); break;
        case LocatorType::DYNAMIC_ZONE:      base = Color::Cyan; break;
        case LocatorType::OCCLUSION:         base = Color::Yellow; break;
        case LocatorType::INTERIOR_ENTRANCE: base = Color::Magenta; break;
        case LocatorType::DIRECTIONAL:       base = RGBA(180, 220, 255, 255); break;
        case LocatorType::ACTION:            base = RGBA(255, 200, 120, 255); break;
        case LocatorType::FOV:               base = RGBA(100, 180, 255, 255); break;
        case LocatorType::BREAKABLE_CAMERA:  base = RGBA(140, 160, 255, 255); break;
        case LocatorType::STATIC_CAMERA:     base = RGBA(110, 140, 255, 255); break;
        case LocatorType::PED_GROUP:         base = RGBA(190, 255, 190, 255); break;
        case LocatorType::COIN:              base = RGBA(255, 230, 80, 255); break;
        case LocatorType::SPAWN_POINT:       base = RGBA(80, 255, 160, 255); break;
        default:                             base = Color::LightGrey; break; // NULL locator ambient trigger
    }
    return isActive ? base : DimColor(base);
}

uint32_t GetTriggerUniqueColor(unsigned int rawIndex, uint64_t uidHash, bool isActive) {
    uint32_t mixed = static_cast<uint32_t>((uidHash ^ (uidHash >> 32)) + rawIndex * 0x9E3779B9u);
    float hueOffset = static_cast<float>(mixed & 0xFFFFu) / 65536.0f;
    float h = std::fmod(static_cast<float>(rawIndex) * 0.61803398875f + hueOffset * 0.13f, 1.0f);
    float s = 0.65f + 0.30f * static_cast<float>((rawIndex ^ mixed) & 1u);
    float v = 0.85f + 0.15f * static_cast<float>(((rawIndex >> 1) ^ (mixed >> 1)) & 1u);
    uint32_t col = HsvToRGBA(h, s, v, 255);
    return isActive ? col : DimColor(col);
}

uint32_t GetTriggerDisplayColor(int typeIdx, unsigned int rawIndex, uint64_t uidHash, bool isActive, bool isTracking, bool isSelected) {
    if (isSelected) return Color::White;
    if (isTracking) return Color::Lime;
    if (Gui::g_ColorTriggersUniquely) {
        return GetTriggerUniqueColor(rawIndex, uidHash, isActive);
    }
    return GetLocatorTypeColor(typeIdx, isActive);
}

bool TriggerMatchesNameFilter(TriggerVolume* vol, TriggerLocator* loc) {
    if (Gui::g_TriggerNameFilter[0] == '\0') return true;
    int typeIdx = loc ? static_cast<int>(loc->GetDataType()) : 16;
    const char* typeName = (typeIdx >= 0 && typeIdx < LocatorType::NUM_TYPES) ? LocatorType::Name[typeIdx] : "No Locator";
    if (ContainsCaseInsensitive(typeName, Gui::g_TriggerNameFilter)) return true;
    if (loc && ContainsCaseInsensitive(loc->GetName(), Gui::g_TriggerNameFilter)) return true;
    if (vol && ContainsCaseInsensitive(vol->GetName(), Gui::g_TriggerNameFilter)) return true;
    if (loc) {
        unsigned int n = loc->GetNumTriggers();
        for (unsigned int i = 0; i < n; ++i) {
            TriggerVolume* sub = loc->GetTriggerVolume(i);
            if (sub && ContainsCaseInsensitive(sub->GetName(), Gui::g_TriggerNameFilter)) {
                return true;
            }
        }
    }
    return false;
}

static void DrawTriggerVolumeShape(TriggerVolume* vol, uint32_t color, bool depthTest) {
    if (!vol) return;
    if (vol->GetType() == TriggerVolume::SPHERE) {
        SphereTriggerVolume* sph = static_cast<SphereTriggerVolume*>(vol);
        Vec3 c = ToVec3(sph->GetPosition());
        float r = sph->GetSphereRadius();
        AddSphere(c, r, color, 18, depthTest);
    } else {
        RectTriggerVolume* rect = static_cast<RectTriggerVolume*>(vol);
        Vec3 c = ToVec3(rect->GetPosition());
        Vec3 ax = ToVec3(rect->GetAxisX());
        Vec3 ay = ToVec3(rect->GetAxisY());
        Vec3 az = ToVec3(rect->GetAxisZ());
        Vec3 ext{ rect->GetExtentX(), rect->GetExtentY(), rect->GetExtentZ() };
        AddOBB(c, ax, ay, az, ext, color, depthTest);
    }
}

void DrawTriggerVolumes() {
    TriggerVolumeTracker* tvt = TriggerVolumeTracker::GetInstance();
    if (!tvt || tvt->mTriggerCount == 0) return;

    rmt::Vector avatarPosRmt(0.0f, 0.0f, 0.0f);
    bool hasAvatar = GetPlayerAvatarPos(avatarPosRmt);
    Vec3 avatarPos = ToVec3(avatarPosRmt);
    const bool depthTest = Gui::g_DrawTriggerDepthTest;
    const float maxDistSq = (Gui::g_TriggerMaxDrawDist > 0.0f)
        ? (Gui::g_TriggerMaxDrawDist * Gui::g_TriggerMaxDrawDist)
        : 0.0f;

    struct SortedTriggerRef {
        int typeIdx;
        unsigned int rawIndex;
        TriggerVolume* vol;
        TriggerLocator* loc;
        bool isActive;
        bool isTracking;
    };
    std::vector<SortedTriggerRef> sorted;
    sorted.reserve(tvt->mTriggerCount);

    for (unsigned int i = 0; i < tvt->mTriggerCount; ++i) {
        TriggerVolume* vol = tvt->mTriggerVolumes[i];
        if (!vol) continue;
        TriggerLocator* loc = vol->GetLocator();
        int typeIdx = loc ? static_cast<int>(loc->GetDataType()) : 16;
        if (typeIdx < 0 || typeIdx > 16) typeIdx = 16;

        bool isActive = !loc || loc->GetFlag(Locator::ACTIVE);
        bool isTracking = vol->IsPlayerTracking(0);
        sorted.push_back({ typeIdx, i, vol, loc, isActive, isTracking });
    }

    std::sort(sorted.begin(), sorted.end(), [](const SortedTriggerRef& a, const SortedTriggerRef& b) {
        if (a.typeIdx != b.typeIdx) return a.typeIdx < b.typeIdx;
        return a.rawIndex < b.rawIndex;
    });

    for (const SortedTriggerRef& item : sorted) {
        if (!Gui::g_DrawLocatorTypes[item.typeIdx]) continue;
        if (Gui::g_Filter3DTriggersByName && !TriggerMatchesNameFilter(item.vol, item.loc)) continue;
        const bool isSelected = (static_cast<int>(item.rawIndex) == Gui::g_SelectedTriggerIndex);
        if (!isSelected && !item.isTracking) {
            if (item.isActive && !Gui::g_DrawActiveTriggers) continue;
            if (!item.isActive && !Gui::g_DrawInactiveTriggers) continue;
        }

        Vec3 pos = ToVec3(item.vol->GetPosition());
        if (!isSelected && !item.isTracking && item.typeIdx != LocatorType::OCCLUSION &&
            hasAvatar && maxDistSq > 0.0f) {
            rmt::Sphere bs;
            item.vol->GetBoundingSphere(&bs);
            Vec3 d = pos - avatarPos;
            float effDist = maxDistSq + bs.radius * bs.radius + 2.0f * bs.radius * Gui::g_TriggerMaxDrawDist;
            if (LengthSq(d) > effDist) continue;
        }

        tUID uidCopy = item.loc ? item.loc->GetUID() : item.vol->GetUID();
        uint64_t uidHash = static_cast<uint64_t>(static_cast<radInt64>(uidCopy));
        uint32_t col = GetTriggerDisplayColor(item.typeIdx, item.rawIndex, uidHash, item.isActive, item.isTracking, isSelected);
        DrawTriggerVolumeShape(item.vol, col, depthTest);

        if (item.isTracking && hasAvatar) {
            AddLine(avatarPos, pos, Color::Lime, false);
            AddCross(pos, 0.6f, Color::Lime, false);
        } else if (isSelected) {
            AddLine(pos, Vec3{ pos.x, pos.y + 35.0f, pos.z }, Color::White, false);
            AddCross(pos, 0.8f, Color::White, false);
            if (hasAvatar) {
                AddArrow(avatarPos, pos, 0.8f, Color::White, false);
            }
        }

        // For OcclusionLocators, draw child occluder (1..numOcc) & visibler (numOcc+1..N-1) volumes.
        if (item.typeIdx == LocatorType::OCCLUSION && item.loc && Gui::g_DrawOcclusionSubVolumes) {
            OcclusionLocator* occLoc = static_cast<OcclusionLocator*>(item.loc);
            int numOcc = static_cast<int>(occLoc->GetNumOccTriggers());
            int total = static_cast<int>(occLoc->GetNumTriggers());
            for (int sub = 1; sub < total; ++sub) {
                TriggerVolume* subVol = occLoc->GetTriggerVolume(sub);
                if (!subVol) continue;
                bool isOccluder = (sub <= numOcc);
                uint32_t subCol = isOccluder
                    ? (item.isTracking ? Color::Red : Color::Magenta)
                    : (item.isTracking ? Color::Cyan : RGBA(40, 180, 220, 180));

                DrawTriggerVolumeShape(subVol, subCol, depthTest);

                // Show exact axis-aligned XZ footprint used by RenderManager::HandleEvent -> MarkSubTrees.
                if (subVol->GetType() == TriggerVolume::SPHERE) {
                    rmt::Sphere bs;
                    subVol->GetBoundingSphere(&bs);
                    AddCircle(Vec3{ bs.centre.x, 0.0f, bs.centre.z }, bs.radius, subCol, 24, false);
                } else {
                    rmt::Box3D bb;
                    subVol->GetBoundingBox(&bb);
                    AddRectXZ(bb.low.x, bb.low.z, bb.high.x, bb.high.z, 0.0f, subCol, false);
                }

                Vec3 subPos = ToVec3(subVol->GetPosition());
                AddArrow(pos, subPos, 0.6f, isSelected ? Color::White : subCol, false);
            }
        }
    }
}

static void AddCheckCollectionOctagon(const Vec3& center, float yOffset, float mult, uint32_t color, bool depthTest) {
    float r = 2.25f * mult;
    float inner = (2.25f * (4.0f / 3.0f)) * mult;
    float c = inner - r; // octagon corner offset where |x| + |z| == inner
    float y = center.y + yOffset;
    Vec3 oct[8] = {
        { center.x + r, y, center.z + c },
        { center.x + c, y, center.z + r },
        { center.x - c, y, center.z + r },
        { center.x - r, y, center.z + c },
        { center.x - r, y, center.z - c },
        { center.x - c, y, center.z - r },
        { center.x + c, y, center.z - r },
        { center.x + r, y, center.z - c },
    };
    for (int k = 0; k < 8; ++k) {
        AddLine(oct[k], oct[(k + 1) & 7], color, depthTest);
    }
}

static void AddCheckCollectionVolume(const Vec3& center, float mult, uint32_t colorXZ, uint32_t colorY, bool depthTest) {
    const float yRange = 2.25f; // CheckCollection: |y - avatar.y| < RANGE (no multiplier on Y)
    AddCheckCollectionOctagon(center,  yRange, mult, colorY, depthTest);
    AddCheckCollectionOctagon(center,  0.0f,   mult, colorXZ, depthTest);
    AddCheckCollectionOctagon(center, -yRange, mult, colorY, depthTest);

    float r = 2.25f * mult;
    float c = ((2.25f * (4.0f / 3.0f)) * mult) - r;
    Vec3 corners[4] = {
        { center.x + r, 0.0f, center.z + c },
        { center.x - c, 0.0f, center.z + r },
        { center.x - r, 0.0f, center.z - c },
        { center.x + c, 0.0f, center.z - r },
    };
    for (int k = 0; k < 4; ++k) {
        AddLine(Vec3{ corners[k].x, center.y - yRange, corners[k].z },
                Vec3{ corners[k].x, center.y + yRange, corners[k].z }, colorY, depthTest);
    }
}

void DrawCoinSingularity() {
    tCamera* camera = GetActivePlayerCamera();
    if (!camera && p3d::context && p3d::context->GetView()) {
        camera = p3d::context->GetView()->GetCamera();
    }
    if (!camera) return;

    const rmt::Matrix& camTrans = camera->GetCameraToWorldMatrix();
    Vec3 camPos = ToVec3(camTrans.Row(3));
    Vec3 camRight = ToVec3(camTrans.Row(0));
    Vec3 camUp = ToVec3(camTrans.Row(1));
    Vec3 camFwd = ToVec3(camTrans.Row(2));
    float nearPlane = camera->GetNearPlane();

    // Camera coordinate axes and z_cam = 0 / z_cam = nearPlane planes.
    AddAxes(camPos, camRight, camUp, camFwd, 0.9f, false);

    Vec3 planeCenter = camPos;
    rmt::Vector avatarPosRmt(0.0f, 0.0f, 0.0f);
    bool hasAvatar = GetPlayerAvatarPos(avatarPosRmt);
    bool isInCar = false;
    float rangeMult = 1.0f;
    if (hasAvatar) {
        Avatar* av = GetAvatarManager()->GetAvatarForPlayer(0);
        isInCar = av && av->IsInCar();
        rangeMult = isInCar ? 2.25f : 1.0f;

        Vec3 avatarPos = ToVec3(avatarPosRmt);
        rmt::Vector avatarCam;
        camera->WorldToCamera(avatarPosRmt, &avatarCam);
        float depth = avatarCam.z;
        Vec3 projOnZeroPlane = avatarPos - camFwd * depth;
        planeCenter = camPos + (projOnZeroPlane - camPos) * 0.5f;

        uint32_t depthColor = DepthRegimeColor(depth, nearPlane);
        AddLine(avatarPos, projOnZeroPlane, depthColor, false);
        AddCross(projOnZeroPlane, 0.2f, Color::Yellow, false);
        AddCross(avatarPos, 0.3f, depthColor, false);

        // Expected coin landing point (~avatar.y + 0.6) right before CS_Collected -> WorldToView.
        Vec3 landingPos{ avatarPos.x, avatarPos.y + 0.6f, avatarPos.z };
        rmt::Vector landingCam;
        camera->WorldToCamera(rmt::Vector(landingPos.x, landingPos.y, landingPos.z), &landingCam);
        AddCross(landingPos, 0.18f, DepthRegimeColor(landingCam.z, nearPlane), false);
        AddLine(avatarPos, landingPos, Color::White, false);

        // CheckCollection L1/Linf octagon around the avatar + z_cam = 0 plane intersections.
        AddCheckCollectionOctagon(avatarPos, 0.0f, rangeMult, Color::Lime, false);
        float r = 2.25f * rangeMult;
        float c = ((2.25f * (4.0f / 3.0f)) * rangeMult) - r;
        Vec3 oct[8] = {
            { avatarPos.x + r, avatarPos.y, avatarPos.z + c },
            { avatarPos.x + c, avatarPos.y, avatarPos.z + r },
            { avatarPos.x - c, avatarPos.y, avatarPos.z + r },
            { avatarPos.x - r, avatarPos.y, avatarPos.z + c },
            { avatarPos.x - r, avatarPos.y, avatarPos.z - c },
            { avatarPos.x - c, avatarPos.y, avatarPos.z - r },
            { avatarPos.x + c, avatarPos.y, avatarPos.z - r },
            { avatarPos.x + r, avatarPos.y, avatarPos.z - c },
        };
        for (int k = 0; k < 8; ++k) {
            const Vec3& a = oct[k];
            const Vec3& b = oct[(k + 1) & 7];
            float da = Dot(a - camPos, camFwd);
            float db = Dot(b - camPos, camFwd);
            if ((da <= 0.0f && db >= 0.0f) || (da >= 0.0f && db <= 0.0f)) {
                float denom = da - db;
                if (std::fabs(denom) > 1e-6f) {
                    float t = da / denom;
                    AddCross(a + (b - a) * t, 0.25f, Color::Red, false);
                }
            }
        }
    }

    // z_cam = 0 singularity plane (Red) and z_cam = nearPlane plane (Orange).
    AddPlaneGrid(planeCenter, camRight, camUp, 3.0f, 2.25f, 6, Color::Red, RGBA(140, 30, 30, 180), false);
    AddPlaneGrid(planeCenter + camFwd * nearPlane, camRight, camUp, 3.0f, 2.25f, 4, Color::Orange, RGBA(140, 80, 0, 140), false);
    AddLine(planeCenter, planeCenter + camFwd * nearPlane, Color::Orange, false);

    // Visualize ONLY coins landing on the avatar / teleported CS_FlyingToHUD coins (no uncollected map clutter).
    // 1. Simulated last-10 slots (190..199): continuously feed pre-WorldToView -> teleported (view.x, view.y, cam.z).
    float lastValidCamZ = 0.0f;
    bool hasValidCamZ = false;
    for (int s = 0; s < Gui::NUM_SIM_COIN_SLOTS; ++s) {
        const Gui::SimCoinSlotSnapshot& snap = Gui::g_simCoinSlots[s];
        if (!snap.valid) continue;

        bool isFlying = (snap.state == CoinManager::CS_FlyingToHUD);
        Vec3 prePos = ToVec3(snap.preViewWorldPos);
        Vec3 postPos = ToVec3(snap.postViewPos);

        // Show landing spot on avatar (roughly avatar.y + 0.6).
        if (snap.state == CoinManager::CS_Collecting || snap.state == CoinManager::CS_Collected) {
            Vec3 curPos = ToVec3(snap.currentPos);
            AddCross(curPos, 0.12f, Color::Yellow, false);
        }

        if (isFlying || (snap.camSpacePos.z != 0.0f)) {
            lastValidCamZ = snap.postViewPos.z;
            hasValidCamZ = true;
        }

        if (isFlying) {
            uint32_t col = snap.inCollectRangeNow ? Color::Red
                         : (postPos.y > 0.0f ? Color::Yellow : Color::Cyan);

            // Exact teleported world coordinate (view.x, view.y, cam.z) during 0.25s CS_FlyingToHUD.
            AddCross(postPos, 0.35f, col, false);
            AddCross(prePos, 0.18f, Color::Magenta, false);

            // Drop line from teleported position down to y = 0 at x = view.x, z = cam.z.
            AddLine(Vec3{ postPos.x, 0.0f, postPos.z }, postPos, RGBA(255, 220, 80, 200), false);
            AddCross(Vec3{ postPos.x, 0.0f, postPos.z }, 0.18f, Color::DarkGrey, false);

            if (Gui::g_DrawSimCollectionBoxes) {
                uint32_t boxColY = snap.inCollectRangeNow ? Color::Red : RGBA(80, 220, 255, 160);
                AddCheckCollectionVolume(postPos, rangeMult, col, boxColY, false);
            }

            if (Gui::g_DrawSimTeleportLines) {
                AddArrow(prePos, postPos, 0.35f, col, false);
            }

            if (Gui::g_Draw2DOverlay) {
                float sx = 0.0f, sy = 0.0f;
                if (ViewToDeviceXY(postPos.x, postPos.y, sx, sy)) {
                    float w = p3d::display ? static_cast<float>(p3d::display->GetWidth()) : 640.0f;
                    float h = p3d::display ? static_cast<float>(p3d::display->GetHeight()) : 480.0f;
                    if (sx >= -100.0f && sx <= w + 100.0f && sy >= -100.0f && sy <= h + 100.0f) {
                        AddCircle2D(sx, sy, 7.0f, col, 12);
                    }
                }
            }
        }
    }

    // Draw reference line along x = 0 at z = cam.z showing the [-0.5, 0.5] view strip & map height range.
    if (hasValidCamZ) {
        AddLine(Vec3{ -0.5f, 0.0f, lastValidCamZ }, Vec3{ 0.5f, 0.0f, lastValidCamZ }, Color::White, false);
        if (hasAvatar) {
            AddLine(Vec3{ 0.0f, 0.0f, lastValidCamZ }, Vec3{ 0.0f, avatarPosRmt.y + 3.0f, lastValidCamZ }, RGBA(255, 255, 255, 120), false);
            AddCross(Vec3{ 0.0f, avatarPosRmt.y, lastValidCamZ }, 0.25f, Color::Lime, false);
        }
    }

    // 2. Also highlight any real gameplay coins (slots 0..189) currently in CS_FlyingToHUD / CS_FlyingFromHUD.
    CoinManager* cm = nullptr;
    if (GetAvatarManager() && GetAvatarManager()->GetAvatarForPlayer(0)) {
        cm = CoinManager::GetInstance();
    }
    if (cm && cm->mActiveCoins) {
        const int simStart = 200 - Gui::NUM_SIM_COIN_SLOTS;
        for (int i = 0; i < simStart; ++i) {
            const CoinManager::ActiveCoin& c = cm->mActiveCoins[i];
            if (c.State != CoinManager::CS_FlyingToHUD && c.State != CoinManager::CS_FlyingFromHUD) continue;

            Vec3 flyPos = ToVec3(c.Position);
            AddCross(flyPos, 0.45f, Color::Magenta, false);
            if (Gui::g_DrawSimCollectionBoxes) {
                AddCheckCollectionVolume(flyPos, rangeMult, Color::Magenta, RGBA(255, 80, 255, 180), false);
            }
            if (Gui::g_Draw2DOverlay) {
                float a = c.Age * 4.0f;
                float t = (c.State == CoinManager::CS_FlyingToHUD) ? (a * a) : a;
                rmt::Vector hudPos;
                hudPos.ScaleAdd(c.Position, t, c.Velocity);
                float sx = 0.0f, sy = 0.0f;
                if (ViewToDeviceXY(hudPos.x, hudPos.y, sx, sy)) {
                    AddCircle2D(sx, sy, 8.0f, Color::Magenta, 12);
                }
            }
        }
    }

    // 3. Visualize the latest CS_Collected WorldToView event (2D view bounds + 3D depth ray).
    if (Gui::g_lastCollectedCoin.valid) {
        const auto& snap = Gui::g_lastCollectedCoin;
        Vec3 wPos = ToVec3(snap.worldPos);
        Vec3 projZero = wPos - camFwd * snap.camPos.z;
        uint32_t scol = DepthRegimeColor(snap.camPos.z, snap.nearPlane);
        AddCross(wPos, 0.3f, scol, false);
        AddLine(camPos, wPos, scol, false);
        AddLine(wPos, projZero, Color::Magenta, false);

        if (Gui::g_Draw2DOverlay) {
            float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
            float cx = 0.0f, cy = 0.0f;
            float sx = 0.0f, sy = 0.0f;
            if (ViewToDeviceXY(-0.5f, 0.5f, x0, y0) && ViewToDeviceXY(0.5f, -0.5f, x1, y1)) {
                AddRect2D(x0, y0, x1 - x0, y1 - y0, Color::DarkGrey, false);
            }
            if (ViewToDeviceXY(0.45f, 0.45f, cx, cy)) {
                AddCross2D(cx, cy, 10.0f, Color::Yellow);
                AddCircle2D(cx, cy, 14.0f, Color::Yellow, 16);
            }
            if (ViewToDeviceXY(snap.viewPos.x, snap.viewPos.y, sx, sy)) {
                float w = p3d::display ? static_cast<float>(p3d::display->GetWidth()) : 640.0f;
                float h = p3d::display ? static_cast<float>(p3d::display->GetHeight()) : 480.0f;
                float clampedX = (sx < 0.0f) ? 4.0f : (sx > w ? w - 4.0f : sx);
                float clampedY = (sy < 0.0f) ? 4.0f : (sy > h ? h - 4.0f : sy);
                uint32_t col2d = (sx != clampedX || sy != clampedY || snap.camPos.z <= 0.0f) ? Color::Red : Color::Lime;
                AddCross2D(clampedX, clampedY, 9.0f, col2d);
                if (cx != 0.0f || cy != 0.0f) {
                    AddArrow2D(clampedX, clampedY, cx, cy, 10.0f, col2d);
                }
            }
        }
    }
}

void DrawHudMapSingularity() {
    CGuiScreenHud* hud = CGuiManagerInGame::s_currentHUD;
    if (!hud) return;
    CHudMap* hudMap = hud->GetHudMap(0);
    if (!hudMap || !hudMap->m_isVisible || !hudMap->m_hudMapCam) return;

    HudMapCam* hcam = hudMap->m_hudMapCam;
    tPointCamera* ptCam = hcam->m_camera;
    if (!ptCam) return;

    const rmt::Matrix& c2w = ptCam->GetCameraToWorldMatrix();
    Vec3 camPos = ToVec3(ptCam->GetPosition());
    Vec3 camTarg = ToVec3(ptCam->GetTarget());
    Vec3 camVup = ToVec3(ptCam->GetUpVector());
    Vec3 camRight = ToVec3(c2w.Row(0));
    Vec3 camUp = ToVec3(c2w.Row(1));
    Vec3 camFwd = ToVec3(c2w.Row(2));

    // Draw camera center above sea level, actual target (avatar.y), and sea-level projection.
    AddCross(camPos, 1.5f, Color::Cyan, false);
    AddArrow(camPos, camTarg, 0.8f, Color::Yellow, false);
    AddLine(camPos, Vec3{ camTarg.x, 0.0f, camTarg.z }, Color::DarkGrey, false);
    AddArrow(camPos, camPos + camVup * 6.0f, 0.6f, Color::Magenta, false);
    AddArrow(camPos, camPos + camFwd * 8.0f, 0.8f, Color::Blue, false);

    // Draw HudMapCam's z_cam = 0 plane at camera height; when avatar.y -> mMagnitude, it tilts vertical!
    AddPlaneGrid(camPos, camRight, camUp, 12.0f, 12.0f, 4, Color::Cyan, RGBA(0, 90, 120, 140), false);

    // Highlight icons at y=0 tested by m_p3dMap->GetCamera()->WorldToView().
    tCamera* mapCam = hudMap->m_p3dMap ? hudMap->m_p3dMap->GetCamera() : ptCam;
    for (unsigned int i = 0; i < MAX_NUM_REGISTERED_ICONS; ++i) {
        const HudMapIcon& icon = CHudMap::s_registeredIcons[i];
        if (!icon.m_iconImage) continue;

        rmt::Vector iconCam;
        mapCam->WorldToCamera(icon.m_location, &iconCam);
        Vec3 iconPos = ToVec3(icon.m_location);
        bool behind = (iconCam.z <= 0.0f);
        bool nearZero = (std::fabs(iconCam.z) < 5.0f);
        uint32_t col = behind ? Color::Red : (nearZero ? Color::Orange : Color::Green);
        if (static_cast<int>(i) == CHudMap::s_fpIconID && !behind) {
            col = Color::Yellow;
        }
        AddCross(iconPos, 1.2f, col, false);
        if (behind || nearZero || static_cast<int>(i) == CHudMap::s_fpIconID) {
            AddLine(camPos, iconPos, col, false);
        }
    }
}

void DrawCameraAlignmentSingularities() {
    if (!GetSuperCamManager()) return;
    SuperCamCentral* scc = GetSuperCamManager()->GetSCC(0);
    if (!scc) return;
    SuperCam* sc = scc->GetActiveSuperCam();
    if (!sc) return;

    rmt::Vector scPosRmt(0, 0, 0), scTargRmt(0, 0, 0), scVupRmt(0, 1, 0);
    sc->GetPosition(&scPosRmt);
    sc->GetTarget(&scTargRmt);
    sc->GetCameraUp(&scVupRmt);

    Vec3 scPos = ToVec3(scPosRmt);
    Vec3 scTarg = ToVec3(scTargRmt);
    Vec3 scVup = ToVec3(scVupRmt);

    // 1. SuperCam::CorrectDist 1.0m sphere around camera + pos==targ degeneracy check.
    Vec3 heading = scTarg - scPos;
    float dist = std::sqrt(LengthSq(heading));
    uint32_t distColor = (dist <= 1e-3f) ? Color::Red : ((dist < 1.0f) ? Color::Orange : Color::Cyan);
    AddSphere(scPos, 1.0f, distColor, 16, false);
    AddArrow(scPos, scTarg, 0.2f, distColor, false);

    // 2. SuperCam::UpdateVUP gimbal-lock vertical column (|dx| < 0.01, |dz| < 0.01).
    float xzDist = std::sqrt(heading.x * heading.x + heading.z * heading.z);
    uint32_t poleColor = (xzDist < 0.05f) ? Color::Red : Color::Purple;
    AddCylinderXZ(scTarg, 0.05f, 4.0f, poleColor, 12, false);
    AddCylinderXZ(scTarg, 0.5f, 4.0f, RGBA(120, 40, 160, 140), 16, false);
    AddArrow(scPos, scPos + Normalize(scVup) * 1.2f, 0.15f, Color::Magenta, false);

    // 3. FollowCam::CalculateRod upside-down VUP reflection singularity (targetVUP.y = fabs(targetVUP.y)).
    if (GetAvatarManager()) {
        Avatar* av = GetAvatarManager()->GetAvatarForPlayer(0);
        if (av && av->IsInCar() && av->GetVehicle()) {
            Vehicle* veh = av->GetVehicle();
            rmt::Vector vPosRmt, vHeadRmt, vUpRmt;
            veh->GetPosition(&vPosRmt);
            veh->GetHeading(&vHeadRmt);
            veh->GetVUP(&vUpRmt);

            Vec3 vPos = ToVec3(vPosRmt);
            Vec3 vHead = Normalize(ToVec3(vHeadRmt));
            Vec3 vUp = Normalize(ToVec3(vUpRmt));
            Vec3 fudgeUp{ vUp.x, std::fabs(vUp.y), vUp.z };
            Vec3 crossVec = Cross(fudgeUp, vHead);
            float crossMag = std::sqrt(LengthSq(crossVec));

            uint32_t fcol = (crossMag < 0.15f) ? Color::Red : Color::Green;
            AddArrow(vPos, vPos + vHead * 2.5f, 0.25f, Color::Blue, false);
            AddArrow(vPos, vPos + vUp * 2.5f, 0.25f, Color::Green, false);
            if (vUp.y < 0.0f) {
                AddArrow(vPos, vPos + fudgeUp * 2.5f, 0.25f, fcol, false);
            }
            AddArrow(vPos, vPos + crossVec * 2.5f, 0.2f, fcol, false);
        }
    }
}

void DrawOtherWorldToViewAndHeadingBugs() {
    tCamera* camera = GetActivePlayerCamera();
    if (!camera) return;

    const rmt::Matrix& c2w = camera->GetCameraToWorldMatrix();
    Vec3 camPos = ToVec3(c2w.Row(3));
    Vec3 camFwd = ToVec3(c2w.Row(2));
    float nearPlane = camera->GetNearPlane();

    // Visualize active vehicles vs camera z_cam = 0 (mirrors VehicleAIRender WorldToDevice & GeometryVehicle checks).
    if (GetVehicleCentral()) {
        int numVeh = GetVehicleCentral()->GetNumVehicles();
        for (int i = 0; i < numVeh; ++i) {
            Vehicle* v = GetVehicleCentral()->GetVehicle(i);
            if (!v) continue;

            rmt::Vector p = v->GetPosition();
            p.y += 3.0f; // matches VehicleAIRender::Display offset pos2.y += 3
            rmt::Vector pCam;
            camera->WorldToCamera(p, &pCam);
            uint32_t col = DepthRegimeColor(pCam.z, nearPlane);

            AddCross(ToVec3(p), 0.35f, col, false);
            if (pCam.z <= nearPlane) {
                AddLine(ToVec3(p), ToVec3(p) - camFwd * pCam.z, Color::Red, false);
            }

            if (Gui::g_Draw2DOverlay && p3d::context) {
                rmt::Vector viewPt;
                bool ok = camera->WorldToView(p, &viewPt);
                float sx = 0.0f, sy = 0.0f;
                if (ok && ViewToDeviceXY(viewPt.x, viewPt.y, sx, sy)) {
                    float w = p3d::display ? static_cast<float>(p3d::display->GetWidth()) : 640.0f;
                    float h = p3d::display ? static_cast<float>(p3d::display->GetHeight()) : 480.0f;
                    if (sx >= 0.0f && sx <= w && sy >= 0.0f && sy <= h) {
                        AddCircle2D(sx, sy, 6.0f, col, 12);
                    }
                }
            }
        }
    }
}

}
