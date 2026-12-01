// The bridge's own point lights in True Light's style (user, 2026-12-01, after adding True Light and Light Placer:
// "what about ... the light sources you made"). Included by plugin.cpp early, inside its anonymous namespace.
//
// True Light's lights (Light Placer JSONs, flags "InverseSquare|Linear") fall off with the inverse square of the distance,
// as real light does - bright close to the source, a long soft tail - where Skyrim's own falloff is a flat dome that cuts
// off at the radius. The renderer (Open Shaders 2.25 / Community Shaders' Light Limit Fix, Shaders\LightLimitFix\
// Attenuation.hlsli) takes a light as inverse-square when its flags say so. Those flags live in the NiLight's runtime data:
// Community Shaders' ISLCommon::RuntimeLightDataExt overlays it (flags, cutoffOverride, lighFormId, diffuse, radius, pad,
// size, fade), and Light Placer (po3, LightData::GenLight) writes them exactly there: ambient.red = the flag bits,
// ambient.green = the cutoff, ambient.blue = the LIGH form ID (none here), radius.z = the source's size.
// Flags: Initialised 1<<8, InverseSquare 1<<10 (LightLimitFix.h; Common\PointLightFlags.hlsli).
//
// Finish() is called right after a light's colour, radius and fade are set for the old falloff (bombs, Deku Nut, hit
// flashes, heart drops, Navi, enemy eyes / lanterns / flares / flames, the Master Sword, the lit Deku Stick). It keeps the
// look of each light's reach: the fade is rescaled so the brightness at half the radius matches what it was
// (legacy falloff there ~0.56; inverse square 0.8 x 70^2 / d^2), and the cutoff is set where the light reaches its radius.
// Without Open Shaders / Community Shaders the extra fields are ignored. INI [OtherMods] InverseSquareLights=1 (0: as before).
namespace bridgelight {

bool g_loaded = false, g_isl = true;

bool InverseSquare() {
    if (g_loaded) return g_isl;
    g_loaded = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("InverseSquareLights", 0) != 0) continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        try {
            g_isl = std::stoi(line.substr(eq + 1)) != 0;
        } catch (...) {
        }
    }
    spdlog::info("lights: the bridge's lights {}", g_isl ? "fall off by the inverse square (True Light's style)"
                                                          : "keep Skyrim's own falloff (InverseSquareLights=0)");
    return g_isl;
}

constexpr std::uint32_t kInitialised = 1u << 8, kInverseSquare = 1u << 10;
constexpr float kUnitsSq = 0.8f * 70.0f * 70.0f;  // Attenuation.hlsli: SCALE x METRES_TO_UNITS^2

void Finish(RE::NiPointLight* l) {
    if (!l) return;
    auto& ld = l->GetLightRuntimeData();
    if (!InverseSquare()) {
        ld.ambient = {0.0f, 0.0f, 0.0f};
        return;
    }
    const float r = std::max(ld.radius.x, 1.0f);
    ld.fade *= 0.5625f * r * r / (4.0f * kUnitsSq);
    ld.ambient.red = std::bit_cast<float>(kInitialised | kInverseSquare);
    ld.ambient.green = std::clamp(ld.fade * kUnitsSq / (r * r), 0.01f, 1.0f);  // the cutoff: where it reaches r
    ld.ambient.blue = std::bit_cast<float>(0u);
    ld.radius.y = r;
    ld.radius.z = 1.414f;  // the source's size (Light Placer's default for a LIGH with a wide FOV)
}

}  // namespace bridgelight
