// Minimal AIDL client to exercise the lights HAL directly.
#include <aidl/android/hardware/light/ILights.h>
#include <android/binder_manager.h>
#include <cstdio>
#include <cstdlib>

using aidl::android::hardware::light::HwLight;
using aidl::android::hardware::light::HwLightState;
using aidl::android::hardware::light::ILights;

static const char* lightTypeName(int t) {
    switch (t) {
        case 0: return "BACKLIGHT";
        case 1: return "KEYBOARD";
        case 2: return "BUTTONS";
        case 3: return "BATTERY";
        case 4: return "NOTIFICATIONS";
        default: return "OTHER";
    }
}

int main(int argc, char** argv) {
    const char* instance = "android.hardware.light.ILights/default";
    AIBinder* b = AServiceManager_getService(instance);
    if (b == nullptr) { fprintf(stderr, "no service %s\n", instance); return 2; }
    auto svc = ILights::fromBinder(ndk::SpAIBinder(b));
    if (svc == nullptr) { fprintf(stderr, "fromBinder failed\n"); return 3; }

    std::vector<HwLight> lights;
    auto st = svc->getLights(&lights);
    if (!st.isOk()) { fprintf(stderr, "getLights failed: %s\n", st.getDescription().c_str()); return 4; }
    printf("getLights count=%zu\n", lights.size());
    for (const auto& l : lights) {
        printf("  id=%d ordinal=%d type=%d (%s)\n", l.id, l.ordinal, (int)l.type, lightTypeName((int)l.type));
    }
    if (lights.empty()) return 5;

    int level = argc > 1 ? atoi(argv[1]) : 128;
    if (level < 0) level = 0;
    if (level > 255) level = 255;
    HwLightState ls;
    ls.color = (int32_t)(0xff000000u | ((uint32_t)level << 16) | ((uint32_t)level << 8) | (uint32_t)level);
    ls.flashMode = ::aidl::android::hardware::light::FlashMode::NONE;
    ls.flashOnMs = 0;
    ls.flashOffMs = 0;
    ls.brightnessMode = ::aidl::android::hardware::light::BrightnessMode::USER;
    auto rs = svc->setLightState(lights[0].id, ls);
    printf("setLightState id=%d level=%d -> %s\n", lights[0].id, level,
           rs.isOk() ? "OK" : rs.getDescription().c_str());
    return rs.isOk() ? 0 : 6;
}
