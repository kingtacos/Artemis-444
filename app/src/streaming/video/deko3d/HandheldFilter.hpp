#pragma once
#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deko3d.h>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
extern "C" {
#include <switch/services/applet.h>
#include <switch/services/mm.h>
#include <switch/services/nifm.h>
}

// UI and presentation run on the Borealis draw thread. Settings::load/save
// syncs these switches with settings.json so changes persist across launches.
namespace handheld {
inline bool enabled = true;
inline bool linearLight = true;
inline bool tiled444 = true;
inline bool deband = false;
inline bool chromaGuide = true;
inline bool deblock = false;
inline bool hevc10Bit = true;
inline bool zeroWait = true;
inline bool lateLatch = true;
inline bool nvdecMaxClock = true;
inline bool disableVsync = false;
inline bool fastInput = true;
inline bool hud = false;
inline bool netDebug = false;
inline bool strictSync = false;
inline bool active = false;
inline bool is1440p = false;
inline bool is10Bit = false;
inline bool isPQ = false;
inline uint32_t nvdecClockMHz = 0;
inline int streamPacketSize = 0;
inline std::atomic<float> netReasmMs{0.0f};
inline std::atomic<float> netReasmMaxMs{0.0f};
inline std::atomic<float> decQueueMs{0.0f};
inline std::atomic<uint32_t> maxFrameKB{0};
inline std::atomic<uint32_t> decodeErrors{0};

inline void atomicMaxFloat(std::atomic<float>& dst, float val) {
    float cur = dst.load(std::memory_order_relaxed);
    while (val > cur && !dst.compare_exchange_weak(cur, val, std::memory_order_relaxed)) {}
}

inline void atomicMaxU32(std::atomic<uint32_t>& dst, uint32_t val) {
    uint32_t cur = dst.load(std::memory_order_relaxed);
    while (val > cur && !dst.compare_exchange_weak(cur, val, std::memory_order_relaxed)) {}
}

struct TelemetryLogger {
    static constexpr uint16_t kUdpPort = 48099;
    std::mutex mtx;
    FILE* fp = nullptr;
    int udpSock = -1;
    sockaddr_in udpAddr{};
    bool udpReady = false;
    uint64_t startMs = 0;
    uint64_t lastEvtSec = 0;
    unsigned evtCountThisSec = 0;
    unsigned rowsSinceFlush = 0;

    void start(const std::string& hostIp, uint64_t nowMs) {
        std::lock_guard<std::mutex> lock(mtx);
        stopLocked();
        startMs = nowMs;
        lastEvtSec = 0;
        evtCountThisSec = 0;
        rowsSinceFlush = 0;

        ::remove("sdmc:/switch/Artemis-444/telemetry.prev.csv");
        ::rename("sdmc:/switch/Artemis-444/telemetry.csv",
                 "sdmc:/switch/Artemis-444/telemetry.prev.csv");
        fp = ::fopen("sdmc:/switch/Artemis-444/telemetry.csv", "w");

        udpSock = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (udpSock >= 0) {
            std::memset(&udpAddr, 0, sizeof(udpAddr));
            udpAddr.sin_family = AF_INET;
            udpAddr.sin_port = htons(kUdpPort);
            udpReady = (::inet_pton(AF_INET, hostIp.c_str(), &udpAddr.sin_addr) == 1);
            if (!udpReady) {
                ::close(udpSock);
                udpSock = -1;
            }
        }

        static constexpr const char* kHeader =
            "type,t_s,poor,poor_trips,target_mbps,actual_mbps,rtt_ms,rtt_var_ms,wifi_bars,"
            "host_fps,rx_fps,dec_fps,ren_fps,drops_total,drops_sec,drop_pct,"
            "net_ms,net_max_ms,decq_ms,pend_q,max_frame_kb,decode_ms,nvdec_mhz,dec_err,"
            "gpu_avg_ms,gpu_p95_ms,queue_ms,client_ms,q_size,ovfl,undr,skip,rcvbuf_kb,pkt_b,mode\n";
        emitLocked(kHeader, std::strlen(kHeader), true);
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mtx);
        stopLocked();
    }

    void logRow(const std::string& csvLine) {
        std::lock_guard<std::mutex> lock(mtx);
        emitLocked(csvLine.c_str(), csvLine.size(), (++rowsSinceFlush % 2) == 0);
    }

    void logEvent(uint64_t nowMs, const char* msg) {
        if (!netDebug || !msg || !msg[0]) return;
        // Filter to actionable network/FEC/IDR/decoder events.
        if (!std::strstr(msg, "Unrecoverable") &&
            !std::strstr(msg, "drop") &&
            !std::strstr(msg, "Drop") &&
            !std::strstr(msg, "overflow") &&
            !std::strstr(msg, "IDR") &&
            !std::strstr(msg, "FEC") &&
            !std::strstr(msg, "rcv buffer") &&
            !std::strstr(msg, "Terminat") &&
            !std::strstr(msg, "RFI") &&
            !std::strstr(msg, "lost")) {
            return;
        }
        std::lock_guard<std::mutex> lock(mtx);
        if (!fp && !udpReady) return;
        const uint64_t sec = (startMs && nowMs >= startMs) ? ((nowMs - startMs) / 1000) : 0;
        if (sec != lastEvtSec) {
            lastEvtSec = sec;
            evtCountThisSec = 0;
        }
        if (evtCountThisSec >= 8) return;
        evtCountThisSec++;

        char clean[192];
        size_t j = 0;
        for (size_t i = 0; msg[i] && j + 1 < sizeof(clean); ++i) {
            char c = msg[i];
            if (c == '\r' || c == '\n') c = ' ';
            else if (c == ',') c = ';';
            clean[j++] = c;
        }
        while (j > 0 && clean[j - 1] == ' ') --j;
        clean[j] = '\0';

        char line[256];
        const double tSec = (startMs && nowMs >= startMs) ? ((nowMs - startMs) / 1000.0) : 0.0;
        const int n = std::snprintf(line, sizeof(line), "EVT,%.2f,%s\n", tSec, clean);
        if (n > 0) {
            emitLocked(line, static_cast<size_t>(std::min<int>(n, sizeof(line) - 1)), false);
        }
    }

  private:
    void emitLocked(const char* buf, size_t len, bool flushFile) {
        if (fp) {
            std::fwrite(buf, 1, len, fp);
            if (flushFile) std::fflush(fp);
        }
        if (udpReady && udpSock >= 0) {
            ::sendto(udpSock, buf, len, MSG_DONTWAIT,
                     reinterpret_cast<const sockaddr*>(&udpAddr), sizeof(udpAddr));
        }
    }

    void stopLocked() {
        if (fp) {
            std::fflush(fp);
            ::fclose(fp);
            fp = nullptr;
        }
        if (udpSock >= 0) {
            ::close(udpSock);
            udpSock = -1;
        }
        udpReady = false;
    }
};
inline TelemetryLogger telemetry;

inline void readNetEnv(int& rcvBufKB, bool& isAppMode) {
    const AppletType at = appletGetAppletType();
    isAppMode = (at == AppletType_Application || at == AppletType_SystemApplication);
    rcvBufKB = 0;
    const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;
    int req = 512 * 1024;
    while (req >= 32 * 1024) {
        if (::setsockopt(s, SOL_SOCKET, SO_RCVBUF, &req, sizeof(req)) == 0)
            break;
        req -= 16 * 1024;
    }
    int actual = 0;
    socklen_t optlen = sizeof(actual);
    if (::getsockopt(s, SOL_SOCKET, SO_RCVBUF, &actual, &optlen) == 0 && actual > 0) {
        rcvBufKB = actual / 1024;
    }
    ::close(s);
}

inline bool readLinkInfo(bool& isWifi, uint32_t& bars) {
    static bool nifmReady = false;
    if (!nifmReady) {
        if (R_FAILED(nifmInitialize(NifmServiceType_User)))
            return false;
        nifmReady = true;
    }
    NifmInternetConnectionType type{};
    u32 strength = 0;
    NifmInternetConnectionStatus status{};
    if (R_FAILED(nifmGetInternetConnectionStatus(&type, &strength, &status)))
        return false;
    isWifi = (type == NifmInternetConnectionType_WiFi);
    bars = strength;
    return true;
}

struct NvdecDfs {
    static constexpr std::array<u32, 8> kOppsHz = {
        268800000u, 384000000u, 460800000u, 537600000u,
        652800000u, 716800000u, 844800000u, 979200000u
    };
    static constexpr size_t kStartIdx = 3;   // 537.6 MHz efficiency knee
    static constexpr size_t kMaxCoolIdx = 5; // 716.8 MHz cool cap (avoids 979 MHz VDD_CORE heat cliff)
    static constexpr size_t kMaxEmergIdx = 6;// 844.8 MHz emergency ceiling only if > 10.5 ms decode
    bool initialized = false;
    bool activeReq = false;
    MmuRequest req{};
    size_t idx = kStartIdx;
    unsigned upStreak = 0;
    unsigned downStreak = 0;
    uint64_t lastTickMs = 0;

    void setBin(size_t targetIdx) {
        idx = std::min(targetIdx, kMaxEmergIdx);
        const u32 reqHz = kOppsHz[idx];
        mmuRequestSetAndWait(&req, reqHz, -1);
        u32 hz = 0;
        if (R_SUCCEEDED(mmuRequestGet(&req, &hz))) {
            nvdecClockMHz = hz / 1000000u;
            // Clamp idx to achieved board OPP so Erista (max ~716 MHz) never stalls stepping down.
            for (size_t i = 0; i <= kMaxEmergIdx; ++i) {
                if (hz <= kOppsHz[i] + 5000000u) {
                    idx = std::min(idx, i);
                    break;
                }
            }
        }
    }

    void enable(bool on) {
        upStreak = 0;
        downStreak = 0;
        lastTickMs = 0;
        if (on) {
            if (!initialized) {
                if (R_FAILED(mmuInitialize())) return;
                initialized = true;
            }
            if (!activeReq) {
                if (R_FAILED(mmuRequestInitialize(&req, MmuModuleId_Nvdec, 8, false)))
                    return;
                activeReq = true;
            }
            setBin(kStartIdx);
        } else if (activeReq) {
            mmuRequestFinalize(&req);
            activeReq = false;
            nvdecClockMHz = 0;
        }
    }

    void shutdown() {
        enable(false);
        if (initialized) {
            mmuExit();
            initialized = false;
        }
    }

    void tick(float decodeMs, uint64_t nowMs) {
        if (!activeReq || decodeMs <= 0.05f) return;
        if (lastTickMs != 0 && nowMs - lastTickMs < 250) return;
        lastTickMs = nowMs;

        const float upThreshMs = (idx >= kMaxCoolIdx) ? 10.5f : 8.0f;
        const float downThreshMs = (idx > kMaxCoolIdx) ? 8.5f : 6.0f;
        if (decodeMs > upThreshMs) {
            upStreak++;
            downStreak = 0;
            const size_t maxAllowed = (decodeMs > 10.5f) ? kMaxEmergIdx : kMaxCoolIdx;
            if (upStreak >= 2 && idx < maxAllowed) {
                upStreak = 0;
                setBin(idx + 1);
            }
        } else if (decodeMs < downThreshMs) {
            downStreak++;
            upStreak = 0;
            if (downStreak >= 6 && idx > 1) { // floor at 384 MHz so sudden bursts never stutter
                downStreak = 0;
                setBin(idx - 1);
            }
        } else {
            upStreak = 0;
            downStreak = 0;
        }
    }
};
inline NvdecDfs nvdecDfs;

inline void applyNvdecBoost(bool enable) {
    nvdecDfs.enable(enable);
}

inline void updateNvdecDfs(float decodeMs, uint64_t nowMs) {
    nvdecDfs.tick(decodeMs, nowMs);
}

inline void shutdown() {
    telemetry.stop();
    nvdecDfs.shutdown();
}

inline bool eligible(int sw, int sh, int dw, int dh, int rotation, float zoom) {
    const bool supportedSrc = (sw == 1920 && sh == 1080) ||
                              (sw == 2560 && sh == 1440);
    return supportedSrc && dw == 1280 && dh == 720 &&
           rotation == 0 && zoom == 1.0f;
}

struct Timing {
    std::array<float,120> samples{};
    unsigned count = 0, cursor = 0;
    uint64_t lastEnd = 0;
    float mean = 0, p95 = 0;

    // Deko writes a 16-byte report: payload followed by GPU timestamp.
    // Read the previous completed pair without introducing a CPU/GPU wait.
    void poll(const volatile uint64_t* words) {
        const uint64_t end = words[3];
        const uint64_t begin = words[1];
        if (!begin || end <= begin || end == lastEnd || end != words[3]) return;
        lastEnd = end;
        const float ms = float(dkTimestampToNs(end - begin)) / 1000000.f;
        samples[cursor] = ms;
        cursor = (cursor + 1) % samples.size();
        if (count < samples.size()) ++count;
        if (count > 1 && cursor % 15 != 0) return;
        auto sorted = samples;
        std::sort(sorted.begin(), sorted.begin() + count);
        float sum = 0;
        for (unsigned i = 0; i < count; ++i) sum += sorted[i];
        mean = sum / count;
        p95 = sorted[(count * 95 - 1) / 100];
    }
};
inline Timing timing;
} // namespace handheld
