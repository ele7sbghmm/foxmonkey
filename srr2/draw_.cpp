#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d8.h>
#pragma comment(lib, "../../libs/pure3d/sdks/dx8/lib/d3dx8.lib")

#include <cmath>
#include <cstdint>
#include <vector>

#include <p3d/utility.hpp>
#include <p3d/context.hpp>
#include <pddi/dx8/display.hpp>
#include <worldsim/avatarmanager.h>
#include <worldsim/avatar.h>
#include <render/Culling/WorldScene.h>
#include <render/Culling/SpatialTreeIter.h>
#include <render/Culling/SpatialTree.h>
#include <render/Culling/SpatialNode.h>
#include <meta/triggervolumetracker.h>
#include <meta/RectTriggerVolume.h>
#include <meta/SphereTriggerVolume.h>
#include <meta/TriggerVolume.h>
#include <meta/TriggerLocator.h>
#include <meta/locatortypes.h>

#include "draw.h"
#include "server.h"

namespace Draw {

constexpr DWORD FVF_3D = D3DFVF_XYZ | D3DFVF_DIFFUSE;

static IDirect3DDevice8* s_device = nullptr;
static IDirect3DDevice8* s_stateBlockDevice = nullptr;
static DWORD             s_stateBlock = 0;

static std::vector<Vertex3D> s_linesGame;
static std::vector<Vertex3D> s_lines;

static constexpr float kPi = 3.14159265358979323846f;

void Init(IDirect3DDevice8* device) {
    s_device = device;
}

static int ClampSegments(int segments) {
    if (segments < 3) return 3;
    if (segments > 4096) return 4096;
    return segments;
}

static void OrthonormalBasis(D3DXVECTOR3& n, D3DXVECTOR3& u, D3DXVECTOR3& v) {
    D3DXVECTOR3 ref = fabs(n.y) < .99f ? D3DXVECTOR3{ 0.f, 1.f, 0.f } : D3DXVECTOR3{ 1.f, 0.f, 0.f };
    D3DXVec3Cross(&u, &n, &ref);
    D3DXVec3Normalize(&u, &u);
    D3DXVec3Cross(&v, &n, &u);
}

//------------------------------------------------------------------------------
// 3D Primitives (all decompose into AddLine)
//------------------------------------------------------------------------------
void AddLine(const D3DXVECTOR3& a, const D3DXVECTOR3& b, D3DCOLOR color, bool game) {
    auto& batch = game ? s_linesGame : s_lines;
    s_lines.push_back({ { a.x, a.y, a.z }, color });
    s_lines.push_back({ { b.x, b.y, b.z }, color });
    if (game) {
        s_linesGame.push_back({ { a.x, a.y, a.z }, color });
        s_linesGame.push_back({ { b.x, b.y, b.z }, color });
    }
}

void AddRay(const D3DXVECTOR3& origin, const D3DXVECTOR3& dir, float length, D3DCOLOR color, bool game) {
    D3DXVECTOR3 n;
    D3DXVec3Normalize(&n, &dir);
    if (D3DXVec3LengthSq(&n) <= 1e-12f) {
        return;
    }
    AddLine(origin, origin + n * length, color, game);
}

void AddArrow(const D3DXVECTOR3& a, const D3DXVECTOR3& b, float headSize, D3DCOLOR color, bool game) {
    AddLine(a, b, color, game);

    D3DXVECTOR3 delta = b - a;
    float lenSq = D3DXVec3LengthSq(&delta);
    if (lenSq <= 1e-10f) {
        return;
    }
    float len = std::sqrt(lenSq);
    D3DXVECTOR3 dir = delta * (1.0f / len);

    // Clamp arrowhead so very short arrows don't invert past the tail.
    float hs = (headSize > len * 0.5f) ? (len * 0.5f) : headSize;
    if (hs <= 0.0f) {
        return;
    }

    D3DXVECTOR3 u, v;
    // OrthonormalBasis(dir, u, v);

    D3DXVECTOR3 base = b - dir * hs;
    float w = hs * 0.4f;
    AddLine(b, base + u * w, color, game);
    AddLine(b, base - u * w, color, game);
    AddLine(b, base + v * w, color, game);
    AddLine(b, base - v * w, color, game);
}

void AddPlus(const D3DXVECTOR3& center, float y, float size, D3DCOLOR color, bool game) {
    AddLine(D3DXVECTOR3{ center.x - size, y, center.z }, D3DXVECTOR3{ center.x + size, y, center.z }, color, game);
    AddLine(D3DXVECTOR3{ center.x, y, center.z - size }, D3DXVECTOR3{ center.x, y, center.z + size }, color, game);
}

void AddCross(const D3DXVECTOR3& center, float size, D3DCOLOR color, bool game) {
    AddLine(center - D3DXVECTOR3{ size, 0.0f, 0.0f }, center + D3DXVECTOR3{ size, 0.0f, 0.0f }, color, game);
    AddLine(center - D3DXVECTOR3{ 0.0f, size, 0.0f }, center + D3DXVECTOR3{ 0.0f, size, 0.0f }, color, game);
    AddLine(center - D3DXVECTOR3{ 0.0f, 0.0f, size }, center + D3DXVECTOR3{ 0.0f, 0.0f, size }, color, game);
}

void AddAxes(const D3DXVECTOR3& origin, const D3DXVECTOR3& right, const D3DXVECTOR3& up, const D3DXVECTOR3& forward, float scale, bool game) {
    AddLine(origin, origin + right   * scale, Color::Red,   game);
    AddLine(origin, origin + up      * scale, Color::Green, game);
    AddLine(origin, origin + forward * scale, Color::Blue,  game);
}

void AddCircle(const D3DXVECTOR3& center, const D3DXVECTOR3& normal, float radius, D3DCOLOR color, int segments, bool game) {
    if (radius <= 0.0f) {
        return;
    }
    segments = ClampSegments(segments);

    D3DXVECTOR3 n;
    D3DXVec3Normalize(&n, &normal);
    if (D3DXVec3LengthSq(&n) <= 1e-12f) {
        n = { 0.0f, 1.0f, 0.0f };
    }

    D3DXVECTOR3 u, v;
    OrthonormalBasis(n, u, v);

    const float step = (2.0f * kPi) / static_cast<float>(segments);
    D3DXVECTOR3 prev = center + u * radius;
    for (int i = 1; i <= segments; ++i) {
        float angle = (i == segments) ? 0.0f : (step * static_cast<float>(i));
        D3DXVECTOR3 curr = center + (u * std::cos(angle) + v * std::sin(angle)) * radius;
        AddLine(prev, curr, color, game);
        prev = curr;
    }
}

void AddCircle(const D3DXVECTOR3& center, float radius, D3DCOLOR color, int segments, bool game) {
    AddCircle(center, D3DXVECTOR3{ 0.0f, 1.0f, 0.0f }, radius, color, segments, game);
}

void AddSphere(const D3DXVECTOR3& center, float radius, D3DCOLOR color, int segments, bool game) {
    AddCircle(center, D3DXVECTOR3{ 1.0f, 0.0f, 0.0f }, radius, color, segments, game);
    AddCircle(center, D3DXVECTOR3{ 0.0f, 1.0f, 0.0f }, radius, color, segments, game);
    AddCircle(center, D3DXVECTOR3{ 0.0f, 0.0f, 1.0f }, radius, color, segments, game);
}

void AddAABB(const D3DXVECTOR3& min, const D3DXVECTOR3& max, D3DCOLOR color, bool game) {
    D3DXVECTOR3 c[8] = {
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
        AddLine(c[i],     c[next],     color, game); // Bottom face
        AddLine(c[i + 4], c[next + 4], color, game); // Top face
        AddLine(c[i],     c[i + 4],    color, game); // Vertical edges
    }
}

void AddBox(const D3DXVECTOR3& center, const D3DXVECTOR3& halfExtents, D3DCOLOR color, bool game) {
    AddAABB(center - halfExtents, center + halfExtents, color, game);
}

void AddRectXZ(float minX, float minZ, float maxX, float maxZ, float y, D3DCOLOR color, bool game) {
    D3DXVECTOR3 p0{ minX, y, minZ };
    D3DXVECTOR3 p1{ maxX, y, minZ };
    D3DXVECTOR3 p2{ maxX, y, maxZ };
    D3DXVECTOR3 p3{ minX, y, maxZ };
    AddLine(p0, p1, color, game);
    AddLine(p1, p2, color, game);
    AddLine(p2, p3, color, game);
    AddLine(p3, p0, color, game);
}

//------------------------------------------------------------------------------
// Flush: save Pure3D's D3D8 state, render batches via DrawPrimitiveUP, restore
//------------------------------------------------------------------------------
static void ClearBatches() {
    s_linesGame.clear();
    s_lines.clear();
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
    DrawOcclusionTriggers(GetTriggerVolumeTracker());

    if (!s_lines.empty())
        SendVertices(s_lines);

    if (!s_linesGame.empty()) {
        IDirect3DDevice8* dev = ResolveDevice();
        if (!dev || !p3d::context || !ValidateStateBlock(dev)) {
            ClearBatches();
            return;
        }

        SetupDebugRenderState(dev);

        if (s_linesGame.size() >= 2) {
            dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
            dev->DrawPrimitiveUP(D3DPT_LINELIST,
                static_cast<UINT>(s_linesGame.size() / 2),
                s_linesGame.data(), sizeof(Vertex3D));
        }

        dev->ApplyStateBlock(s_stateBlock);
    }
    ClearBatches();
}

// -----------------
// Draw Triggers
// --------------
void DrawTriggerVolume(TriggerVolume* volume, D3DCOLOR colorActive, D3DCOLOR colorInactive, bool game) {
    if (!volume) return;
    D3DCOLOR color = volume->IsPlayerTracking(0) ? colorActive : colorInactive;
    switch (volume->GetType()) {
        case TriggerVolume::Type::RECTANGLE: {
            const RectTriggerVolume* rect = reinterpret_cast<const RectTriggerVolume*>(volume);
            const D3DXVECTOR3& pos = reinterpret_cast<const D3DXVECTOR3&>(rect->GetPosition());
            
            D3DXVECTOR3 a = pos + D3DXVECTOR3{ rect->GetExtentX(), 0.f, rect->GetExtentX() };
            D3DXVECTOR3 b = pos + D3DXVECTOR3{ rect->GetExtentX(), 0.f, -rect->GetExtentX() };
            AddLine(a, b, color, game);
            break;
        }
        case TriggerVolume::Type::SPHERE: {
            const SphereTriggerVolume* sphere = reinterpret_cast<const SphereTriggerVolume*>(volume);
            break;
        }
    }
}
void DrawOcclusionTriggers(TriggerVolumeTracker* tracker) {
    if (!tracker) return;
    for (int i = 0; i < (int)tracker->GetNumTriggers(); ++i) {
        TriggerVolume* trigger = tracker->GetTrigger(i);
        if (trigger->GetLocator()->GetDataType() == LocatorType::OCCLUSION)
            DrawTriggerVolume(trigger, Color::Cyan, Color::Blue, true);
    }
}

}
