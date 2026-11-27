// Offline checks for follow-mode mapping (no Skyrim needed). Build target: mapping_test.
#include "../src/mapping.h"

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace ootmap;

static int g_fail = 0;
static void Check(bool ok, const char* what, double a, double b) {
    if (!ok) {
        std::printf("FAIL %s: %.6f vs %.6f\n", what, a, b);
        ++g_fail;
    }
}
static float AngDiff(float a, float b) {
    float d = WrapAngle(a - b);
    return d > kPi ? 2 * kPi - d : d;
}

int main() {
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> ang(-kPi, kPi), pos(-500, 500), step(0.1f, 5.0f);
    for (int mirror = 0; mirror < 2; ++mirror) {
        for (int i = 0; i < 2000; ++i) {
            FollowMap m;
            m.mirror = mirror != 0;
            const float hx = pos(rng) * 100, hy = pos(rng) * 100, h0 = WrapAngle(ang(rng));
            const float gx = pos(rng), gz = pos(rng), f0 = ang(rng);
            m.Engage(hx, hy, h0, gx, gz, f0);

            // engaging changes nothing: same spot, same heading
            Vec2 t = m.Target(gx, gz);
            Check(std::fabs(t.x - hx) < 1e-2f && std::fabs(t.y - hy) < 1e-2f, "engage keeps position", t.x, hx);
            Check(AngDiff(m.Heading(f0), h0) < 1e-4f, "engage keeps heading", m.Heading(f0), h0);

            // Link walks along any facing f: the player moves along the heading it is given for f, scale x distance
            const float f = ang(rng), d = step(rng);
            const float nx = gx + d * std::sin(f), nz = gz + d * std::cos(f);
            t = m.Target(nx, nz);
            const float h = m.Heading(f);
            const float ex = hx + 70.0f * d * std::sin(h), ey = hy + 70.0f * d * std::cos(h);
            Check(std::fabs(t.x - ex) < 0.05f && std::fabs(t.y - ey) < 0.05f, "walk follows heading", t.x, ex);

            // a step-by-step walk adds up to the anchored target
            const Vec2 step1 = m.Delta(nx - gx, nz - gz);
            Check(std::fabs(hx + step1.x - t.x) < 0.05f && std::fabs(hy + step1.y - t.y) < 0.05f, "delta == target",
                  hx + step1.x, t.x);

            // turning left in the guest turns the same way in Skyrim (both measured clockwise-from-forward here
            // only when mirror=true; the right-handed default flips the sense, as the axis swap requires)
            const float turn = 0.3f;
            const float dh = WrapAngle(m.Heading(f0 + turn) - m.Heading(f0));
            const float want = m.mirror ? turn : WrapAngle(-turn);
            Check(AngDiff(dh, want) < 1e-4f, "turn sense", dh, want);

            // lock-on (plugin UpdateLockOn): turning the offset so Link's frozen facing maps onto the bearing to a
            // target makes Link face it, a strafe (OoT step at facing +-90 deg) cross the line to the target at a right
            // angle, and stick forward close in on it
            const float bearing = WrapAngle(ang(rng));
            m.yawOffset = WrapAngle(bearing - m.BaseHeading(f0));
            Check(AngDiff(m.Heading(f0), bearing) < 1e-4f, "lock faces target", m.Heading(f0), bearing);
            const float bx = std::sin(bearing), by = std::cos(bearing);
            for (const float side : {1.5707963f, -1.5707963f}) {
                const Vec2 s = m.Delta(std::sin(f0 + side), std::cos(f0 + side));
                Check(std::fabs((s.x * bx + s.y * by) / 70.0f) < 1e-3f, "lock strafe is sideways", s.x * bx + s.y * by, 0.0);
            }
            const Vec2 fw = m.Delta(std::sin(f0), std::cos(f0));
            Check(std::fabs((fw.x * bx + fw.y * by) / 70.0f - 1.0f) < 1e-3f, "lock forward closes in", fw.x * bx + fw.y * by, 70.0);
        }
    }
    // the measured walk: (dx, dz) = (-31, +9) with facing -69 deg; facing should be close to atan2(dx, dz)
    const float measured = std::atan2(-31.0f, 9.0f) * 180.0f / kPi;
    Check(std::fabs(measured - (-69.0f)) < 6.0f, "measured facing convention", measured, -69.0);

    std::printf(g_fail ? "%d failures\n" : "mapping_test ok (4000 random engages, both axis choices)\n", g_fail);
    return g_fail ? 1 : 0;
}
