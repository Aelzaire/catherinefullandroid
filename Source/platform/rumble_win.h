#pragma once
#include "rumble.h"
#include <condition_variable>
#include <thread>
#include <string>
#include <windows.h>
#include <roapi.h>
#include <xinput.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace rumble {
struct Target {
    std::string id;
    unsigned slot = ~0u;
    bool bluetooth = false;
    bool operator==(const Target&) const = default;
};

// DualSense compatible vibration only. Do not change lights, triggers or audio.
inline DWORD dualsense_packet(uint8_t (&packet)[78], Motors value, bool bluetooth, unsigned sequence) {
    std::memset(packet, 0, sizeof packet);
    packet[0] = bluetooth ? 0x31 : 0x02;
    auto* payload = packet + (bluetooth ? 3 : 1);
    payload[0] = 3;
    payload[2] = uint8_t(value.high >> 8);
    payload[3] = uint8_t(value.low >> 8);
    if (!bluetooth) return 48;
    packet[1] = uint8_t(sequence << 4);
    packet[2] = 0x10;
    uint32_t crc = ~0u;
    for (int i = -1; i < 74; ++i) {
        crc ^= i < 0 ? 0xa2 : packet[i];
        for (int j = 0; j < 8; ++j) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    crc = ~crc;
    std::memcpy(packet + 74, &crc, 4);
    return 78;
}

struct Output {
    Target target;
    Motors sent;
    HANDLE hid = INVALID_HANDLE_VALUE;
    unsigned sequence = 0;
    bool write(Motors value) {
        if (target.slot < XUSER_MAX_COUNT) {
            XINPUT_VIBRATION v{value.low, value.high};
            return XInputSetState(target.slot, &v) == ERROR_SUCCESS;
        }
        if (target.id.starts_with("hid:")) {
            if (hid == INVALID_HANDLE_VALUE)
                hid = CreateFileA(target.id.c_str()+4, GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, 0, nullptr);
            if (hid == INVALID_HANDLE_VALUE) return false;
            uint8_t packet[78];
            const DWORD size = dualsense_packet(packet, value, target.bluetooth, sequence++);
            DWORD written = 0;
            return WriteFile(hid, packet, size, &written, nullptr) && written == size;
        }
        if (target.id.starts_with("wgi:")) {
            using namespace winrt::Windows::Gaming::Input;
            try {
                for (const auto& raw : RawGameController::RawGameControllers()) {
                    if ("wgi:"+winrt::to_string(raw.NonRoamableId()) != target.id) continue;
                    if (const auto pad = Gamepad::FromGameController(raw)) {
                        pad.Vibration(GamepadVibration{value.low/65535., value.high/65535., 0, 0});
                        return true;
                    }
                }
            } catch (const winrt::hresult_error&) {}
        }
        return false;
    }
    void stop() {
        if (sent) write({});
        if (hid != INVALID_HANDLE_VALUE) CloseHandle(hid);
        hid = INVALID_HANDLE_VALUE;
        sent = {};
        target = {};
    }
};

// Keep HID writes and WinRT calls off the game's polling thread. Only retain
// the latest motor state. A stalled input thread must also stop the motors.
class Dispatcher {
    std::mutex mutex;
    std::condition_variable cv;
    std::thread worker;
    struct Request { Target target; Motors motors; };
    Request pending[2];
    bool changed = false, quit = false;
    Clock::time_point expiry;
    void run() {
        const HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        Output outputs[2];
        std::unique_lock lock(mutex);
        while (!quit) {
            if (!changed) {
                if (outputs[0].sent || outputs[1].sent) {
                    if (cv.wait_until(lock, expiry) != std::cv_status::timeout || Clock::now() < expiry) continue;
                    pending[0] = pending[1] = {};
                } else { cv.wait(lock); continue; }
            }
            Request next[]{pending[0], pending[1]};
            changed = false;
            lock.unlock();
            // Stop old assignments first, including when P1 and P2 swap.
            for (int i=0; i<2; ++i)
                if (outputs[i].target != next[i].target || !next[i].motors) outputs[i].stop();
            for (int i=0; i<2; ++i) {
                auto& out = outputs[i];
                if (out.sent == next[i].motors) continue;
                out.target = next[i].target;
                const bool ok = out.write(next[i].motors);
                if (trace()) std::fprintf(stderr, "rumble: P%d output=%d\n", i+1, int(ok));
                if (ok) out.sent = next[i].motors;
                else out.stop();
            }
            lock.lock();
        }
        lock.unlock();
        for (auto& out : outputs) out.stop();
        if (SUCCEEDED(hr)) RoUninitialize();
    }
public:
    void update(const Target (&targets)[2], const Motors (&values)[2]) {
        std::lock_guard lock(mutex);
        if (quit) return;
        expiry = Clock::now() + std::chrono::milliseconds(500);
        for (int i=0; i<2; ++i) {
            const auto value = targets[i].id.empty() ? Motors{} : values[i];
            if (pending[i].motors == value && (!value || pending[i].target == targets[i])) continue;
            pending[i] = {targets[i], value};
            changed = true;
        }
        if (!changed) return;
        if (!worker.joinable()) worker = std::thread([this]{ run(); });
        cv.notify_one();
    }
    void shutdown() {
        { std::lock_guard lock(mutex); if (quit) return; quit = true; }
        cv.notify_one();
        if (worker.joinable()) worker.join();
    }
    ~Dispatcher() { shutdown(); }
};
inline Dispatcher dispatcher;
}
