//
//  InputManager.hpp
//  Moonlight
//
//  Created by Даниил Виноградов on 27.05.2021.
//

#pragma once

#include "Singleton.hpp"
#include "keyboard_view.hpp"
#include "../features/input/ControllerBattery.hpp"
#include "../features/input/StickDeadzone.hpp"
#include "../features/input/ControllerSessionReset.hpp"
#include <atomic>
#include <borealis.hpp>
#include <chrono>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

// Moonlight ready gamepad
struct GamepadState {
    short buttonFlags = 0;
    unsigned char leftTrigger = 0;
    unsigned char rightTrigger = 0;
    short leftStickX = 0;
    short leftStickY = 0;
    short rightStickX = 0;
    short rightStickY = 0;

    bool is_equal(GamepadState other) {
        return buttonFlags == other.buttonFlags &&
               leftTrigger == other.leftTrigger &&
               rightTrigger == other.rightTrigger &&
               leftStickX == other.leftStickX &&
               leftStickY == other.leftStickY &&
               rightStickX == other.rightStickX &&
               rightStickY == other.rightStickY;
    }
};

struct MouseStateS {
    float scroll_y = 0;
    bool l_pressed = 0;
    bool m_pressed = 0;
    bool r_pressed = 0;
};

struct RumbleValues {
    unsigned short lowFreqMotor;
    unsigned short highFreqMotor;
    uint16_t leftTriggerMotor;
    uint16_t rightTriggerMotor;
};

class MoonlightInputManager : public Singleton<MoonlightInputManager> {
  public:
    MoonlightInputManager();
    ~MoonlightInputManager();
    void dropInput();
    // Forgets everything the previous stream told the host, so a new session
    // re-announces its pads instead of assuming the host still knows them.
    void resetForNewSession();
    // Stops every motor. Safe to call when no stream is running.
    void stopAllRumble();
    void handleInput(bool ignoreTouch = false);
    // Sample pads into ControllerDiagnostics without requiring stream focus.
    void sampleDiagnostics();
    void handleRumble(unsigned short controller, unsigned short lowFreqMotor, unsigned short highFreqMotor);
    void handleRumbleTriggers(unsigned short controller, unsigned short lowFreqMotor, unsigned short highFreqMotor);
    void updateTouchScreenPanDelta(brls::PanGestureStatus panStatus);
    void reloadButtonMappingLayout();
    void setInputEnabled(bool enabled) {
        inputEnabled = enabled;
        if (!enabled) {
            m_fastPollActive.store(false, std::memory_order_release);
        }
    }
    static void leftMouseClick();
    static void rightMouseClick();
    static bool sendKeyboardShortcut(const std::vector<short>& keys);
    static bool moveActiveWindowToDisplay(bool moveRight);

  private:
    enum class DesktopScrollAxis {
        None,
        Horizontal,
        Vertical,
    };

    struct TouchPointerState {
        std::map<uint32_t, brls::Point> starts;
        std::map<uint32_t, brls::Point> active;
        uint32_t primaryFingerId = 0;
        bool hasPrimary = false;
        brls::Point lastPrimaryPos = {0, 0};
        brls::Point lastMidpoint = {0, 0};
        bool hasMidpoint = false;
        size_t maxFingersInGesture = 0;
        bool movedBeyondTap = false;
        bool movedBeyondJitter = false;
        bool scrolling = false;
        bool dragActive = false;
        bool absButtonDown = false;
        bool absButtonRight = false;
        uint64_t gestureStartMs = 0;
        uint64_t lastSingleTapReleaseMs = 0;
        brls::Point lastSingleTapPos = {0, 0};
        brls::Point scrollRemainder = {0, 0};
        brls::Point scrollAccumAbs = {0, 0};
        DesktopScrollAxis scrollAxis = DesktopScrollAxis::None;
        int lastPointerMode = -1;

        void reset() {
            starts.clear();
            active.clear();
            primaryFingerId = 0;
            hasPrimary = false;
            lastPrimaryPos = {0, 0};
            lastMidpoint = {0, 0};
            hasMidpoint = false;
            maxFingersInGesture = 0;
            movedBeyondTap = false;
            movedBeyondJitter = false;
            scrolling = false;
            dragActive = false;
            absButtonDown = false;
            absButtonRight = false;
            gestureStartMs = 0;
            lastSingleTapReleaseMs = 0;
            lastSingleTapPos = {0, 0};
            scrollRemainder = {0, 0};
            scrollAccumAbs = {0, 0};
            scrollAxis = DesktopScrollAxis::None;
        }
    };

    TouchPointerState touchPointer;

    std::mutex m_rumbleMutex;
    RumbleValues rumbleCache[GAMEPADS_MAX];
    bool rumbleCacheValid[GAMEPADS_MAX] = {};
    GamepadState lastGamepadStates[GAMEPADS_MAX];
    artemis::input::BatteryReading lastBatteryReadings[GAMEPADS_MAX];
    uint64_t lastBatterySendMs[GAMEPADS_MAX] = {};
    brls::ControllerButton mappingButtons[brls::_BUTTON_MAX];
    std::optional<brls::PanGestureStatus> panStatus;
    std::map<uint32_t, bool> activeTouchIDs;
    brls::Point desktopMouseRemainder = {0, 0};
    brls::Point desktopScrollRemainder = {0, 0};
    float pendingHorizontalScroll = 0;
    unsigned pendingHorizontalScrollEvents = 0;
    DesktopScrollAxis desktopScrollAxis = DesktopScrollAxis::None;
    std::chrono::steady_clock::time_point lastDesktopScrollEvent;
    bool inputDropped = false;
    bool inputEnabled = true;
    int lastControllerCount = 0;
    // Mouse and scroll pacing state. These were function-level statics, which
    // meant they outlived the stream that produced them and leaked into the
    // next session.
    MouseStateS lastMouseState = {};
    std::chrono::high_resolution_clock::time_point lastScrollSentAt =
        std::chrono::high_resolution_clock::now();

    brls::ControllerState mapController(brls::ControllerState controller);
    static short glfwKeyToVKKey(brls::BrlsKeyboardScancode key);
    void sendRelativeMouseMove(brls::Point offset);
    void handleControllerBattery(int slot, uint64_t nowMs);
    void handleDesktopMouseScroll(brls::Point scroll);
    void sendDesktopMouseScroll(brls::Point scroll);

    GamepadState getControllerState(int controllerNum, bool specialKey);
    void handleControllers(bool specialKey);

    std::mutex m_controllerMutex;
    std::atomic<bool> m_fastPollActive{false};
    std::atomic<bool> m_fastPollStop{false};
    std::atomic<int> m_fastPollControllers{0};
    std::atomic<uint64_t> m_hdRumbleLastMs{0};
    std::thread m_fastPollThread;
    void startFastPollThread();
    void fastPollLoop();

  public:
    void stopFastPollThread();
};
