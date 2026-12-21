// LiteStream NX: client for the PC data server (LiteStream NX.exe --api, port 47970).
#pragma once
#include <borealis/extern/nlohmann/json.hpp>
#include <string>

namespace lsnx {

struct Reply {
    int status = 0;        // HTTP status, 0 = no connection
    nlohmann::json body;   // parsed JSON (null when not JSON)
    std::string error;     // human readable error in pt-BR
    std::string raw;       // raw response body (covers are JPEG)
    bool ok() const { return status == 200 && body.is_object() && body.value("ok", true); }
};

std::string host();                 // PC address, from the first paired host
std::string pin();                  // saved PIN ("" if not set)
void set_pin(const std::string& p);

Reply get(const std::string& path);
Reply post(const std::string& path);

std::string bytes(double b);        // "24,3 GB"
std::string speed(double bps);      // "12,4 MB/s"
std::string eta(long long sec);     // "8 min", "1 h 05 min"
std::string percent(double p01);    // "45%"

// Diagnostic log on the SD card (sdmc:/switch/LiteStream-NX/lsnx_log.txt), read by the PC over FTP.
void log(const std::string& msg);

}
