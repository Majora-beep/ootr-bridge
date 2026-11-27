// Guest (Longshot OoT) -> Skyrim mapping for follow mode. Header-only and free of Skyrim headers so
// tests/mapping_test.cpp can check it without the game.
//
// Guest: metres, Y up. Facing f (radians): 0 = +Z, positive toward +X, i.e. motion (dx, dz) = (sin f, cos f)
//   (measured 2026-11-22: Link moved (dx, dz) = (-31, +9) while reporting facing -69 deg).
// Skyrim: ~70 units per metre, Z up, X east, Y north. Heading h (radians): 0 = +Y, positive toward +X,
//   i.e. motion (dX, dY) = (sin h, cos h).
// Axes: guest assumed right-handed (Nintendo's engines are), so (x, y, z) -> (x, -z, y) and h = pi - f.
//   mirror = true uses (x, z) -> (X, Y) and h = f instead, for a left-handed guest.
// On engage, the guest frame is rotated about the anchors so Link's facing then equals the player's heading.
#pragma once

#include <cmath>

namespace ootmap {

inline constexpr float kPi = 3.14159265358979323846f;

inline float WrapAngle(float a) {
    a = std::fmod(a, 2.0f * kPi);
    if (a < 0.0f) {
        a += 2.0f * kPi;
    }
    return a;
}

struct Vec2 {
    float x, y;
};

struct FollowMap {
    float scale = 70.0f;  // Skyrim units per guest unit
    bool mirror = false;

    // set by Engage
    float hostAnchorX = 0, hostAnchorY = 0;
    float guestAnchorX = 0, guestAnchorZ = 0;
    float yawOffset = 0;  // radians added to every mapped heading / rotation of mapped deltas

    float BaseHeading(float guestFacing) const { return mirror ? guestFacing : kPi - guestFacing; }

    Vec2 BaseDelta(float dx, float dz) const { return mirror ? Vec2{dx, dz} : Vec2{dx, -dz}; }

    void Engage(float hostX, float hostY, float hostHeading, float guestX, float guestZ, float guestFacing) {
        hostAnchorX = hostX;
        hostAnchorY = hostY;
        guestAnchorX = guestX;
        guestAnchorZ = guestZ;
        yawOffset = WrapAngle(hostHeading - BaseHeading(guestFacing));
    }

    // Re-anchor at the current spots without changing the rotation (after a guest map change or a big jump).
    void Reanchor(float hostX, float hostY, float guestX, float guestZ) {
        hostAnchorX = hostX;
        hostAnchorY = hostY;
        guestAnchorX = guestX;
        guestAnchorZ = guestZ;
    }

    // Rotating a heading by +o maps (sin h, cos h) to (sin(h+o), cos(h+o)).
    Vec2 Rotate(Vec2 v) const {
        const float c = std::cos(yawOffset), s = std::sin(yawOffset);
        return {v.x * c + v.y * s, -v.x * s + v.y * c};
    }

    Vec2 Target(float guestX, float guestZ) const {
        Vec2 d = BaseDelta(guestX - guestAnchorX, guestZ - guestAnchorZ);
        d = Rotate({d.x * scale, d.y * scale});
        return {hostAnchorX + d.x, hostAnchorY + d.y};
    }

    // One guest step (dx, dz) in Skyrim units, rotated like everything else. Target() is anchor + Delta(total).
    Vec2 Delta(float dx, float dz) const {
        Vec2 d = BaseDelta(dx, dz);
        return Rotate({d.x * scale, d.y * scale});
    }

    float Heading(float guestFacing) const { return WrapAngle(BaseHeading(guestFacing) + yawOffset); }
};

}  // namespace ootmap
