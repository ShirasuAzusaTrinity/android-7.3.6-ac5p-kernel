// SPDX-License-Identifier: Apache-2.0
#include <aidl/android/hardware/light/BnLights.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

using namespace aidl::android::hardware::light;

class Ac5pLights final : public BnLights {
    ndk::ScopedAStatus setLightState(int32_t id, const HwLightState& state) override {
        if (id != 0) return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);

        const uint32_t color = static_cast<uint32_t>(state.color);
        const unsigned brightness = (77 * ((color >> 16) & 255) +
                                     150 * ((color >> 8) & 255) + 29 * (color & 255)) >> 8;
        char value[5];
        const int length = snprintf(value, sizeof(value), "%u\n", brightness);
        constexpr char path[] = "/sys/class/backlight/ae94000.dsi.0/brightness";
        int fd;
        do { fd = open(path, O_WRONLY | O_CLOEXEC); } while (fd < 0 && errno == EINTR);
        if (fd < 0) return ndk::ScopedAStatus::fromServiceSpecificError(errno);
        ssize_t written;
        do { written = write(fd, value, length); } while (written < 0 && errno == EINTR);
        const int error = written < 0 ? errno : (written != length ? EIO : 0);
        close(fd);
        return error ? ndk::ScopedAStatus::fromServiceSpecificError(error) : ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus getLights(std::vector<HwLight>* lights) override {
        HwLight backlight;
        backlight.id = 0;
        backlight.ordinal = 0;
        backlight.type = LightType::BACKLIGHT;
        *lights = {backlight};
        return ndk::ScopedAStatus::ok();
    }
};

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    auto lights = ndk::SharedRefBase::make<Ac5pLights>();
    constexpr char instance[] = "android.hardware.light.ILights/default";
    if (AServiceManager_addService(lights->asBinder().get(), instance) != STATUS_OK) return 1;
    ABinderProcess_joinThreadPool();
    return 1;
}
