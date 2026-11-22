#pragma once

#include <cstdint>
#include <d3dx8.h>

class WorldScene;
class SpatialTreeIter;
class SpatialTree;
class SpatialNode;
class FenceEntityDSG;
class TriggerVolumeTracker;
class TriggerVolume;

namespace Draw {

//------------------------------------------------------------------------------
// Vertex formats & per-frame batches
//------------------------------------------------------------------------------
// Using two separate 3D line batches (depth-tested vs. X-ray overlay) keeps the
// GPU draw cost down to at most 2 DrawPrimitiveUP calls for all 3D wireframes.
struct Vertex3D {
    D3DXVECTOR3 xyz;
    DWORD color;
};

// Packs 8-bit channels into D3DCOLOR (0xAARRGGBB).
constexpr D3DCOLOR RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (D3DCOLOR(a) << 24) | (D3DCOLOR(r) << 16) | (D3DCOLOR(g) << 8) | D3DCOLOR(b);
}

namespace Color {
    constexpr D3DCOLOR Red       = RGBA(255,   0,   0);
    constexpr D3DCOLOR Green     = RGBA(  0, 255,   0);
    constexpr D3DCOLOR Blue      = RGBA(  0,   0, 255);
    constexpr D3DCOLOR Yellow    = RGBA(255, 255,   0);
    constexpr D3DCOLOR Cyan      = RGBA(  0, 255, 255);
    constexpr D3DCOLOR Magenta   = RGBA(255,   0, 255);
    constexpr D3DCOLOR White     = RGBA(255, 255, 255);
    constexpr D3DCOLOR LightGrey = RGBA(170, 170, 170);
    constexpr D3DCOLOR Grey      = RGBA(128, 128, 128);
    constexpr D3DCOLOR DarkGrey  = RGBA( 55,  55,  55);
    constexpr D3DCOLOR Black     = RGBA(  0,   0,   0);
    constexpr D3DCOLOR Orange    = RGBA(255, 128,   0);
    constexpr D3DCOLOR Purple    = RGBA(180,  60, 255);
    constexpr D3DCOLOR Lime      = RGBA(140, 255,  60);
}

void Init(IDirect3DDevice8* device);

// 3D world-space primitives (batched until Flush()).
void AddLine(const D3DXVECTOR3& a, const D3DXVECTOR3& b, D3DCOLOR color = Color::White, bool depthTest = true);
void AddRay(const D3DXVECTOR3& origin, const D3DXVECTOR3& dir, float length, D3DCOLOR color = Color::Yellow, bool depthTest = true);
void AddArrow(const D3DXVECTOR3& a, const D3DXVECTOR3& b, float headSize = 0.25f, D3DCOLOR color = Color::Yellow, bool depthTest = true);
void AddPlus(const D3DXVECTOR3& center, float y, float size, D3DCOLOR color, bool depthTest = false);
void AddCross(const D3DXVECTOR3& center, float size = 0.25f, D3DCOLOR color = Color::White, bool depthTest = true);
void AddAxes(const D3DXVECTOR3& origin, const D3DXVECTOR3& right, const D3DXVECTOR3& up, const D3DXVECTOR3& forward, float scale = 1.0f, bool depthTest = true);
void AddCircle(const D3DXVECTOR3& center, const D3DXVECTOR3& normal, float radius, D3DCOLOR color = Color::Green, int segments = 24, bool depthTest = true);
void AddCircle(const D3DXVECTOR3& center, float radius, D3DCOLOR color = Color::Green, int segments = 24, bool depthTest = true);
void AddSphere(const D3DXVECTOR3& center, float radius, D3DCOLOR color = Color::Cyan, int segments = 24, bool depthTest = true);
void AddAABB(const D3DXVECTOR3& min, const D3DXVECTOR3& max, D3DCOLOR color = Color::Red, bool depthTest = true);
void AddBox(const D3DXVECTOR3& center, const D3DXVECTOR3& halfExtents, D3DCOLOR color = Color::Red, bool depthTest = true);
void AddRectXZ(float minX, float minZ, float maxX, float maxZ, float y, D3DCOLOR color, bool depthTest = false);

// Draws all queued 3D and 2D primitives and clears the frame batches.
void Flush();

void DrawTriggerVolume(TriggerVolume* volume, D3DCOLOR colorActive, D3DCOLOR colorInactive, bool game);
void DrawOcclusionTriggers(TriggerVolumeTracker* tracker);

}
