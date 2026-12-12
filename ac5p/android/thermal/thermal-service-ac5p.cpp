/* AC5P Thermal HAL 2.0, backed by the Linux thermal framework. */
#include <android/hardware/thermal/2.0/IThermal.h>
#include <hidl/HidlTransportSupport.h>
#include <android/log.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <dirent.h>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

namespace V1 = android::hardware::thermal::V1_0;
namespace V2 = android::hardware::thermal::V2_0;
using android::sp;
using android::hardware::Return;
using android::hardware::hidl_vec;
using V2::CoolingType;
using V2::TemperatureType;
using V2::ThrottlingSeverity;

constexpr char kThermalPath[] = "/sys/class/thermal/";
constexpr float kUnavailable = std::numeric_limits<float>::quiet_NaN();
constexpr auto kShutdown = static_cast<size_t>(ThrottlingSeverity::SHUTDOWN);
const V1::ThermalStatus kSuccess{V1::ThermalStatusCode::SUCCESS, {}};

TemperatureType mapZoneType(const std::string& name) {
    if (name.rfind("cpu", 0) == 0) return TemperatureType::CPU;
    if (name.rfind("gpu", 0) == 0) return TemperatureType::GPU;
    if (name.rfind("bat", 0) == 0 || name == "qcom-battmgr-bat") return TemperatureType::BATTERY;
    if (name.rfind("skin", 0) == 0) return TemperatureType::SKIN;
    if (name.rfind("usb", 0) == 0) return TemperatureType::USB_PORT;
    return TemperatureType::UNKNOWN;
}

CoolingType mapCoolingType(const std::string& name) {
    if (name.rfind("cpu", 0) == 0) return CoolingType::CPU;
    if (name.rfind("gpu", 0) == 0) return CoolingType::GPU;
    if (name.rfind("bat", 0) == 0) return CoolingType::BATTERY;
    if (name.rfind("modem", 0) == 0) return CoolingType::MODEM;
    if (name.rfind("npu", 0) == 0) return CoolingType::NPU;
    if (name.rfind("fan", 0) == 0) return CoolingType::FAN;
    return CoolingType::COMPONENT;
}

std::string readName(const std::string& path) {
    std::ifstream file(path);
    std::string name;
    std::getline(file, name);
    return name;
}

float readTempC(const std::string& path) {
    std::ifstream file(path);
    int millicelsius;
    return file >> millicelsius ? millicelsius / 1000.0f : kUnavailable;
}

std::vector<std::string> listThermalEntries(const char* prefix) {
    std::vector<std::string> entries;
    DIR* dir = opendir(kThermalPath);
    if (!dir) return entries;
    while (const auto* entry = readdir(dir)) {
        std::string name = entry->d_name;
        if (name.rfind(prefix, 0) == 0) entries.push_back(name);
    }
    closedir(dir);
    std::sort(entries.begin(), entries.end());
    return entries;
}

struct Zone {
    std::string path;
    std::string name;
    TemperatureType type;
    float shutdown;
};

std::vector<Zone> readZones() {
    std::vector<Zone> zones;
    for (const auto& entry : listThermalEntries("thermal_zone")) {
        const std::string path = kThermalPath + entry;
        const std::string name = readName(path + "/type");
        if (name.empty()) continue;
        float shutdown = kUnavailable;
        for (unsigned int i = 0; ; ++i) {
            const auto trip = path + "/trip_point_" + std::to_string(i);
            const auto type = readName(trip + "_type");
            if (type.empty()) break;
            if (type == "critical") shutdown = std::fmin(shutdown, readTempC(trip + "_temp"));
        }
        zones.push_back({path, name, mapZoneType(name), shutdown});
    }
    return zones;
}

struct Cooler {
    std::string path;
    std::string name;
    CoolingType type;
};

std::vector<Cooler> readCoolers() {
    std::vector<Cooler> coolers;
    for (const auto& entry : listThermalEntries("cooling_device")) {
        const std::string path = kThermalPath + entry;
        const std::string name = readName(path + "/type");
        if (!name.empty()) coolers.push_back({path, name, mapCoolingType(name)});
    }
    return coolers;
}

V2::Temperature readTemperature(const Zone& zone) {
    const float value = readTempC(zone.path + "/temp");
    // The kernel's critical trip initiates shutdown. Passive and hot trips
    // provide no mapping to Android's intermediate severity levels.
    const auto severity = value >= zone.shutdown ? ThrottlingSeverity::SHUTDOWN
                                                 : ThrottlingSeverity::NONE;
    return {zone.type, zone.name, value, severity};
}

class ThermalService final : public V2::IThermal {
public:
    ThermalService() : mPoller([this] { pollLoop(); }) {}

    ~ThermalService() override {
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mStop = true;
        }
        mWake.notify_one();
        mPoller.join();
    }

    Return<void> getTemperatures(getTemperatures_cb callback) override {
        std::vector<V1::Temperature> temperatures;
        for (const auto& zone : mZones) {
            const auto type = zone.type <= TemperatureType::SKIN
                    ? static_cast<V1::TemperatureType>(zone.type) : V1::TemperatureType::UNKNOWN;
            temperatures.push_back({type, zone.name, readTempC(zone.path + "/temp"),
                                    kUnavailable, zone.shutdown, kUnavailable});
        }
        callback(zoneStatus(), hidl_vec<V1::Temperature>(temperatures));
        return {};
    }

    Return<void> getCpuUsages(getCpuUsages_cb callback) override {
        std::ifstream file("/proc/stat");
        const long ticksPerSecond = sysconf(_SC_CLK_TCK);
        if (!file || ticksPerSecond <= 0) {
            callback({V1::ThermalStatusCode::FAILURE, "CPU usage unavailable"}, {});
            return {};
        }
        std::vector<V1::CpuUsage> usages;
        std::string line;
        while (std::getline(file, line)) {
            std::istringstream fields(line);
            std::string name;
            fields >> name;
            if (name.rfind("cpu", 0) != 0) break;
            if (name == "cpu") continue;
            uint64_t user, nice, system, idle, iowait, irq, softirq, steal;
            if (!(fields >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal)) {
                continue;
            }
            const uint64_t active = user + nice + system + irq + softirq + steal;
            const uint64_t total = active + idle + iowait;
            usages.push_back({name, active * 1000 / ticksPerSecond,
                              total * 1000 / ticksPerSecond, true});
        }
        callback(kSuccess, hidl_vec<V1::CpuUsage>(usages));
        return {};
    }

    Return<void> getCoolingDevices(getCoolingDevices_cb callback) override {
        // HIDL 1.0 only supports fan RPM. Linux cooling states have no RPM unit.
        callback(kSuccess, {});
        return {};
    }

    Return<void> getCurrentTemperatures(bool filter, TemperatureType type,
                                        getCurrentTemperatures_cb callback) override {
        std::vector<V2::Temperature> temperatures;
        for (const auto& zone : mZones) {
            if (!filter || zone.type == type) temperatures.push_back(readTemperature(zone));
        }
        callback(zoneStatus(), hidl_vec<V2::Temperature>(temperatures));
        return {};
    }

    Return<void> getTemperatureThresholds(bool filter, TemperatureType type,
                                          getTemperatureThresholds_cb callback) override {
        std::vector<V2::TemperatureThreshold> thresholds;
        for (const auto& zone : mZones) {
            if (filter && zone.type != type) continue;
            V2::TemperatureThreshold threshold{};
            threshold.type = zone.type;
            threshold.name = zone.name;
            for (size_t i = 0; i <= kShutdown; ++i) {
                threshold.hotThrottlingThresholds[i] = kUnavailable;
                threshold.coldThrottlingThresholds[i] = kUnavailable;
            }
            threshold.hotThrottlingThresholds[kShutdown] = zone.shutdown;
            threshold.vrThrottlingThreshold = kUnavailable;
            thresholds.push_back(threshold);
        }
        callback(zoneStatus(), hidl_vec<V2::TemperatureThreshold>(thresholds));
        return {};
    }

    Return<void> registerThermalChangedCallback(const sp<V2::IThermalChangedCallback>& listener,
                                                bool filter, TemperatureType type,
                                                registerThermalChangedCallback_cb callback) override {
        if (!listener) {
            callback({V1::ThermalStatusCode::FAILURE, "Missing thermal callback"});
            return {};
        }
        bool duplicate;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            duplicate = std::any_of(mCallbacks.begin(), mCallbacks.end(), [&](const auto& entry) {
                return android::hardware::interfacesEqual(entry.listener, listener);
            });
            if (!duplicate) mCallbacks.push_back({listener, filter, type});
        }
        callback(duplicate ? V1::ThermalStatus{V1::ThermalStatusCode::FAILURE,
                                               "Thermal callback already registered"} : kSuccess);
        return {};
    }

    Return<void> unregisterThermalChangedCallback(const sp<V2::IThermalChangedCallback>& listener,
                                                  unregisterThermalChangedCallback_cb callback) override {
        bool removed;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            const auto it = std::remove_if(mCallbacks.begin(), mCallbacks.end(), [&](const auto& entry) {
                return android::hardware::interfacesEqual(entry.listener, listener);
            });
            removed = it != mCallbacks.end();
            mCallbacks.erase(it, mCallbacks.end());
        }
        callback(removed ? kSuccess : V1::ThermalStatus{V1::ThermalStatusCode::FAILURE,
                                                        "Thermal callback not registered"});
        return {};
    }

    Return<void> getCurrentCoolingDevices(bool filter, CoolingType type,
                                          getCurrentCoolingDevices_cb callback) override {
        std::vector<V2::CoolingDevice> coolers;
        for (const auto& cooler : mCoolers) {
            if (filter && cooler.type != type) continue;
            std::ifstream file(cooler.path + "/cur_state");
            uint64_t state;
            if (!(file >> state)) {
                callback({V1::ThermalStatusCode::FAILURE, "Cooling state unavailable"}, {});
                return {};
            }
            coolers.push_back({cooler.type, cooler.name, state});
        }
        callback(kSuccess, hidl_vec<V2::CoolingDevice>(coolers));
        return {};
    }

private:
    struct Callback {
        sp<V2::IThermalChangedCallback> listener;
        bool filter;
        TemperatureType type;
    };

    V1::ThermalStatus zoneStatus() const {
        return mZones.empty() ? V1::ThermalStatus{V1::ThermalStatusCode::FAILURE,
                                                  "No readable thermal zones"} : kSuccess;
    }

    void pollLoop() {
        std::vector<ThrottlingSeverity> previous(mZones.size(), ThrottlingSeverity::NONE);
        std::unique_lock<std::mutex> lock(mMutex);
        while (!mWake.wait_for(lock, std::chrono::seconds(2), [&] { return mStop; })) {
            const auto callbacks = mCallbacks;
            lock.unlock();
            for (size_t i = 0; i < mZones.size(); ++i) {
                if (std::isnan(mZones[i].shutdown)) continue;
                const auto temperature = readTemperature(mZones[i]);
                if (std::isnan(temperature.value) || temperature.throttlingStatus == previous[i]) continue;
                previous[i] = temperature.throttlingStatus;
                for (const auto& entry : callbacks) {
                    if (entry.filter && entry.type != temperature.type) continue;
                    const auto result = entry.listener->notifyThrottling(temperature);
                    if (!result.isOk()) {
                        __android_log_write(ANDROID_LOG_WARN, "ThermalAC5P", "Thermal callback failed");
                    }
                }
            }
            lock.lock();
        }
    }

    const std::vector<Zone> mZones = readZones();
    const std::vector<Cooler> mCoolers = readCoolers();
    std::mutex mMutex;
    std::condition_variable mWake;
    std::vector<Callback> mCallbacks;
    bool mStop = false;
    std::thread mPoller;
};

}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(2, true);
    const sp<ThermalService> service = new ThermalService();
    if (service->registerAsService("default") != android::OK) {
        __android_log_write(ANDROID_LOG_ERROR, "ThermalAC5P", "Could not register thermal HAL");
        return 1;
    }
    android::hardware::joinRpcThreadpool();
    return 1;
}
