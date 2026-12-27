#pragma once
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
std::string saveReportToFile(); // returns saved path, or empty string on error

} // namespace bmi::bench
