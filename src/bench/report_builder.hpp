#pragma once
#include <functional>
#include <string>

namespace bmi::bench {

struct DeviceInfo {
    std::string manufacturer;
    std::string model;
    std::string androidRelease;
    std::string socPlatform;
    int         apiLevel = 0;
};

DeviceInfo  collectDeviceInfo();
std::string buildFullReportText();
bool        copyReportToClipboard();
std::string saveReportToFile(); // direct save fallback to Geode config/reports/
bool        shareReport();      // opens Android system Share Sheet

// Opens system Save As dialog (Android SAF) and invokes callback on main thread:
//   ok=true, cancelled=false  -> saved to `pathOrErr`
//   ok=false, cancelled=true  -> user cancelled dialog
//   ok=false, cancelled=false -> failed
void saveReportWithPicker(std::function<void(bool ok, bool cancelled, std::string pathOrErr)> onDone);

} // namespace bmi::bench
