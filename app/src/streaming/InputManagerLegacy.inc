
#ifdef __SWITCH__
#include <switch.h>
#endif

#include "InputManager.hpp"
#include "Limelight.h"
#include "Settings.hpp"
#include <borealis.hpp>
#include <streaming_view.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

using namespace brls;

namespace {
constexpr float STICK_SCROLL_DEADZONE = 0.2f;
constexpr float MOONLIGHT_WHEEL_DELTA = 120.0f;
constexpr auto DESKTOP_SCROLL_GESTURE_TIMEOUT =
    std::chrono::milliseconds(600);

float applyStickScrollDeadzone(float axis, float configuredDeadzone) {
    float deadzone = std::fmax(STICK_SCROLL_DEADZONE, configuredDeadzone);
    return std::fabs(axis) < deadzone ? 0.f : axis;
}
}

float fsqrt_(float f) {
    int i = *(int *)&f;
    i = (i >> 1) + 0x1fbb67ae;
    float f1 = *(float *)&i;
    return 0.5F * (f1 + f / f1);

}

MoonlightInputManager::MoonlightInputManager() {
    auto inputManager = brls::Application::getPlatform()->getInputManager();

    inputManager
        ->getMouseCusorOffsetChanged()
        ->subscribe([this](brls::Point offset) {
            if (!inputEnabled) return;

            if (offset.x != 0 || offset.y != 0) {
                float multiplier = Settings::instance().mouse_speed_scale();

                if (!this->inputDropped) {
                    sendRelativeMouseMove(
                        brls::Point(offset.x * multiplier,
                                    offset.y * multiplier));
                }
            }
        });

    inputManager
        ->getMouseScrollOffsetChanged()
        ->subscribe([this](brls::Point scroll) {
            if (!inputEnabled) return;
            handleDesktopMouseScroll(scroll);
        });

    inputManager
        ->getKeyboardKeyStateChanged()
        ->subscribe([this](brls::KeyState state) {
            if (!inputEnabled) return;

            int vkKey = MoonlightInputManager::glfwKeyToVKKey(state.key);
            char modifiers = state.mods;
            LiSendKeyboardEvent(vkKey,
                                state.pressed ? KEY_ACTION_DOWN : KEY_ACTION_UP,
                                modifiers);
        });

    inputManager
        ->getControllerSensorStateChanged()
        ->subscribe([this](brls::SensorEvent event) {
            if (!inputEnabled) return;
#if defined(__SWITCH__) && defined(BOREALIS_USE_DEKO3D)
            // When fastPollLoop() is active, it owns 100 Hz box-averaged 200 Hz
            // SixAxis polling so Borealis's 60 Hz callback does not double-send.
            if (handheld::fastInput &&
                m_fastPollActive.load(std::memory_order_acquire))
                return;
#endif
            
            switch (event.type) {
                case brls::SensorEventType::ACCEL:
                    LiSendControllerMotionEvent((uint8_t)event.controllerIndex, LI_MOTION_TYPE_ACCEL, event.data[0], event.data[1], event.data[2]);
                    break;
                case brls::SensorEventType::GYRO:
                    // Convert rad/s to deg/s
                    LiSendControllerMotionEvent((uint8_t)event.controllerIndex, LI_MOTION_TYPE_GYRO, 
                        event.data[0] * 57.2957795f, 
                        event.data[1] * 57.2957795f, 
                        event.data[2] * 57.2957795f);
                    break;
            }
        });
}

void MoonlightInputManager::handleDesktopMouseScroll(brls::Point scroll) {
    const auto now = std::chrono::steady_clock::now();
    if (lastDesktopScrollEvent.time_since_epoch().count() == 0 ||
        now - lastDesktopScrollEvent > DESKTOP_SCROLL_GESTURE_TIMEOUT) {
        desktopScrollAxis = DesktopScrollAxis::None;
        pendingHorizontalScroll = 0;
        pendingHorizontalScrollEvents = 0;
    }
    lastDesktopScrollEvent = now;

    // Trackpads frequently emit a small perpendicular component. Some virtual
    // mouse drivers quantize that component into a full wheel tick, so lock a
    // gesture to one axis instead of forwarding diagonal jitter to the host.
    if (scroll.y != 0 &&
        (scroll.x == 0 || std::fabs(scroll.y) >= std::fabs(scroll.x))) {
        desktopScrollAxis = DesktopScrollAxis::Vertical;
        pendingHorizontalScroll = 0;
        pendingHorizontalScrollEvents = 0;
        sendDesktopMouseScroll({0, scroll.y});
        return;
    }

    if (scroll.x == 0 || desktopScrollAxis == DesktopScrollAxis::Vertical)
        return;

    if (desktopScrollAxis == DesktopScrollAxis::None) {
        pendingHorizontalScroll += scroll.x;
        pendingHorizontalScrollEvents++;

        // A single isolated horizontal tick is normally diagonal jitter.
        // Buffer it until a second tick confirms an intentional gesture.
        if (pendingHorizontalScrollEvents < 2)
            return;

        desktopScrollAxis = DesktopScrollAxis::Horizontal;
        scroll.x = pendingHorizontalScroll;
        pendingHorizontalScroll = 0;
        pendingHorizontalScrollEvents = 0;
    }

    sendDesktopMouseScroll({scroll.x, 0});
}

void MoonlightInputManager::sendDesktopMouseScroll(brls::Point scroll) {
    desktopScrollRemainder.x += scroll.x * MOONLIGHT_WHEEL_DELTA;
    desktopScrollRemainder.y += scroll.y * MOONLIGHT_WHEEL_DELTA;

    const int horizontal = std::clamp(
        static_cast<int>(std::trunc(desktopScrollRemainder.x)),
        static_cast<int>(std::numeric_limits<short>::min()),
        static_cast<int>(std::numeric_limits<short>::max()));
    const int vertical = std::clamp(
        static_cast<int>(std::trunc(desktopScrollRemainder.y)),
        static_cast<int>(std::numeric_limits<short>::min()),
        static_cast<int>(std::numeric_limits<short>::max()));

    if (horizontal != 0) {
        desktopScrollRemainder.x -= horizontal;
        const int result =
            LiSendHighResHScrollEvent(static_cast<short>(horizontal));
        if (result < 0)
            brls::Logger::warning(
                "Failed to queue horizontal mouse scroll: {}", result);
    }

    if (vertical != 0) {
        desktopScrollRemainder.y -= vertical;
        const int result =
            LiSendHighResScrollEvent(static_cast<short>(vertical));
        if (result < 0)
            brls::Logger::warning(
                "Failed to queue vertical mouse scroll: {}", result);
    }
}

void MoonlightInputManager::sendRelativeMouseMove(brls::Point offset) {
    const auto rotation =
        artemis::video::DisplayTransformStore::instance().get().rotation;
    const auto transformed = artemis::video::localVectorToStream(
        {offset.x, offset.y}, rotation);
    desktopMouseRemainder.x += transformed.x;
    desktopMouseRemainder.y += transformed.y;

    short deltaX = static_cast<short>(std::trunc(desktopMouseRemainder.x));
    short deltaY = static_cast<short>(std::trunc(desktopMouseRemainder.y));

    if (deltaX == 0 && deltaY == 0) {
        return;
    }

    desktopMouseRemainder.x -= deltaX;
    desktopMouseRemainder.y -= deltaY;

    LiSendMouseMoveEvent(deltaX, deltaY);
}

void MoonlightInputManager::reloadButtonMappingLayout() {
    std::lock_guard<std::mutex> lock(m_controllerMutex);
    KeyMappingLayout layout = (*Settings::instance().get_mapping_laouts())
        [Settings::instance().get_current_mapping_layout()];
    for (int i = 0; i < _BUTTON_MAX; i++) {
        if (layout.mapping.count(i) == 1) {
            mappingButtons[i] = (brls::ControllerButton)layout.mapping.at(i);
        } else {
            mappingButtons[i] = (brls::ControllerButton)i;
        }
    }
}

void MoonlightInputManager::updateTouchScreenPanDelta(
    brls::PanGestureStatus panStatus) {
    this->panStatus = panStatus;
}

void MoonlightInputManager::handleRumble(unsigned short controller,
                                         unsigned short lowFreqMotor,
                                         unsigned short highFreqMotor) {
    brls::Logger::debug("Rumble {} {}", lowFreqMotor, highFreqMotor);

    if (controller >= GAMEPADS_MAX) {
        brls::Logger::warning("Ignoring rumble for out-of-range controller {}", controller);
        return;
    }

    artemis::input::ControllerDiagnostics::instance().recordRumble(
        controller, lowFreqMotor, highFreqMotor, steadyNowMs());

#if defined(__SWITCH__) && defined(BOREALIS_USE_DEKO3D)
    if (controller == 0) {
        const uint64_t hdLast = m_hdRumbleLastMs.load(std::memory_order_acquire);
        if (hdLast != 0 && (steadyNowMs() - hdLast) < 250) {
            return;
        }
    }
#endif

    const float rumbleMultiplier =
        std::clamp(Settings::instance().get_rumble_force(), 0.0f, 1.0f);
    const auto scaledLow = static_cast<unsigned short>(std::clamp<long>(
        std::lround(static_cast<double>(lowFreqMotor) * rumbleMultiplier), 0L,
        65535L));
    const auto scaledHigh = static_cast<unsigned short>(std::clamp<long>(
        std::lround(static_cast<double>(highFreqMotor) * rumbleMultiplier), 0L,
        65535L));

    {
        std::lock_guard<std::mutex> lock(m_rumbleMutex);
        if (rumbleCacheValid[controller] &&
            rumbleCache[controller].lowFreqMotor == scaledLow &&
            rumbleCache[controller].highFreqMotor == scaledHigh) {
            return;
        }
        rumbleCache[controller].lowFreqMotor = scaledLow;
        rumbleCache[controller].highFreqMotor = scaledHigh;
        rumbleCacheValid[controller] = true;
    }

    brls::Application::getPlatform()->getInputManager()->sendRumble(
        controller, scaledLow, scaledHigh);
}

void MoonlightInputManager::handleRumbleTriggers(uint16_t controllerNumber,
                                                  uint16_t leftTriggerMotor,
                                                  uint16_t rightTriggerMotor) {
    brls::Logger::debug("Rumble Trigger {} {}", leftTriggerMotor, rightTriggerMotor);

    if (controllerNumber >= GAMEPADS_MAX) {
        brls::Logger::warning("Ignoring trigger rumble for out-of-range controller {}", controllerNumber);
        return;
    }

    const float rumbleMultiplier =
        std::clamp(Settings::instance().get_rumble_force(), 0.0f, 1.0f);
    const auto scaledLeft = static_cast<uint16_t>(std::clamp<long>(
        std::lround(static_cast<double>(leftTriggerMotor) * rumbleMultiplier),
        0L, 65535L));
    const auto scaledRight = static_cast<uint16_t>(std::clamp<long>(
        std::lround(static_cast<double>(rightTriggerMotor) * rumbleMultiplier),
        0L, 65535L));

    unsigned short low = 0;
    unsigned short high = 0;
    {
        std::lock_guard<std::mutex> lock(m_rumbleMutex);
        rumbleCache[controllerNumber].leftTriggerMotor = scaledLeft;
        rumbleCache[controllerNumber].rightTriggerMotor = scaledRight;
        low = rumbleCache[controllerNumber].lowFreqMotor;
        high = rumbleCache[controllerNumber].highFreqMotor;
    }

    brls::Application::getPlatform()->getInputManager()->sendRumble(
        controllerNumber, low, high, scaledLeft, scaledRight);
}

void MoonlightInputManager::sampleDiagnostics() {
    const auto reportedControllers = brls::Application::getPlatform()
                                         ->getInputManager()
                                         ->getControllersConnectedCount();
    const int controllersCount =
        artemis::input::clampControllerCount(reportedControllers);

    for (int i = 0; i < controllersCount; i++) {
        GamepadState gamepadState = getControllerState(i, false);
        const bool handheld =
#ifdef __SWITCH__
            i == 0 && appletGetOperationMode() == AppletOperationMode_Handheld;
#else
            false;
#endif
        artemis::input::ControllerDiagnostics::instance().recordController(
            i, true, handheld ? "Handheld" : "Controller",
            static_cast<uint16_t>(gamepadState.buttonFlags),
            gamepadState.leftTrigger, gamepadState.rightTrigger,
            gamepadState.leftStickX, gamepadState.leftStickY,
            gamepadState.rightStickX, gamepadState.rightStickY);
    }

    artemis::input::ControllerDiagnostics::instance().disconnectFrom(
        controllersCount);
}

void MoonlightInputManager::stopAllRumble() {
    m_hdRumbleLastMs.store(0, std::memory_order_release);
    const int reportedControllers = brls::Application::getPlatform()
                                        ->getInputManager()
                                        ->getControllersConnectedCount();
    const int controllersCount =
        artemis::input::clampControllerCount(reportedControllers);
    for (int i = 0; i < controllersCount; i++) {
        brls::Application::getPlatform()->getInputManager()->sendRumble(i, 0, 0);
    }
    std::lock_guard<std::mutex> lock(m_rumbleMutex);
    for (int i = 0; i < GAMEPADS_MAX; i++) {
        rumbleCache[i] = {};
        rumbleCacheValid[i] = false;
    }
}

void MoonlightInputManager::resetForNewSession() {
    m_fastPollActive.store(false, std::memory_order_release);
    m_fastPollControllers.store(0, std::memory_order_release);
    m_hdRumbleLastMs.store(0, std::memory_order_release);
    std::lock_guard<std::mutex> lock(m_controllerMutex);
    // The manager outlives every stream, so anything remembered here is state
    // the new host has never been told about.
    lastControllerCount = artemis::input::announcedCountForNewSession();
    for (auto& state : lastGamepadStates) {
        state = {};
    }
    for (auto& reading : lastBatteryReadings) {
        reading = {};
    }
    for (auto& sentAt : lastBatterySendMs) {
        sentAt = 0;
    }
    lastMouseState = {};
    touchPointer.reset();
    touchPointer.lastPointerMode = -1;
    lastScrollSentAt = std::chrono::high_resolution_clock::now();
    desktopMouseRemainder = {0, 0};
    desktopScrollRemainder = {0, 0};
    pendingHorizontalScroll = 0;
    pendingHorizontalScrollEvents = 0;
    desktopScrollAxis = DesktopScrollAxis::None;
    lastDesktopScrollEvent = {};
    motionFallbackGate.reset();
    // Only forget the cached amplitudes here. Whether the motors are actually
    // pulsed at stream start stays governed by
    // ARTEMIS_CLEAR_RUMBLE_ON_STREAM_START in StreamingView.
    {
        std::lock_guard<std::mutex> rlock(m_rumbleMutex);
        for (int i = 0; i < GAMEPADS_MAX; i++) {
            rumbleCache[i] = {};
            rumbleCacheValid[i] = false;
        }
    }
}

void MoonlightInputManager::dropInput() {
    m_fastPollActive.store(false, std::memory_order_release);
    if (inputDropped)
        return;

    // A rumble packet can land in the same frame as a suspend or a disconnect.
    // Stopping the motors here covers the teardown paths that never reach
    // StreamingView::terminate().
    stopAllRumble();

    std::lock_guard<std::mutex> lock(m_controllerMutex);
    desktopMouseRemainder = {0, 0};
    desktopScrollRemainder = {0, 0};
    pendingHorizontalScroll = 0;
    pendingHorizontalScrollEvents = 0;
    desktopScrollAxis = DesktopScrollAxis::None;
    lastDesktopScrollEvent = {};
    motionFallbackGate.reset();

    bool res = true;
    // Drop gamepad state
    GamepadState gamepadState;
    const auto reportedControllers = brls::Application::getPlatform()
                                         ->getInputManager()
                                         ->getControllersConnectedCount();
    const int controllersCount = std::max(
        artemis::input::clampControllerCount(reportedControllers),
        lastControllerCount);
    const short activeMask = static_cast<short>(
        artemis::input::connectedControllerMask(reportedControllers));

    for (short i = 0; i < controllersCount; i++) {
        res &= LiSendMultiControllerEvent(
                   i, activeMask, gamepadState.buttonFlags,
                   gamepadState.leftTrigger, gamepadState.rightTrigger,
                   gamepadState.leftStickX, gamepadState.leftStickY,
                   gamepadState.rightStickX, gamepadState.rightStickY) == 0;
        // The host now has a neutral state. Mirror that locally so any button
        // still held when input resumes is sent again on the next frame.
        lastGamepadStates[i] = {};
    }

    // Drop touchscreen mouse state
    touchPointer.reset();
    lastMouseState = {};
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_MOUSE_LEFT);
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_MOUSE_RIGHT);
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_MOUSE_MIDDLE);

    // Drop touchscreen state
    for (auto id: activeTouchIDs) {
        LiSendTouchEvent(LI_TOUCH_EVENT_CANCEL, id.first, 0, 0, 0, 0, 0, LI_ROT_UNKNOWN);
    }
    activeTouchIDs.clear();

    // Drop keyboard state
    for (int i = BRLS_KBD_KEY_SPACE; i < BrlsKeyboardScancode::BRLS_KBD_KEY_LAST; i++)  {
        short vkKey = MoonlightInputManager::glfwKeyToVKKey((BrlsKeyboardScancode)i);
        LiSendKeyboardEvent(vkKey, KEY_ACTION_UP, 0);
    }

    inputDropped = res;
}

GamepadState MoonlightInputManager::getControllerState(int controllerNum,
                                                       bool specialKey) {
    brls::ControllerState rawController{};
    brls::ControllerState controller{};

    brls::Application::setSwapHalfJoyconStickToDpad(Settings::instance().swap_joycon_stick_to_dpad());
    brls::Application::getPlatform()->getInputManager()->updateControllerState(
        &rawController, controllerNum);
    controller = mapController(rawController);

    // Use axis or button if axis is not available (equals 0)
    float lzAxis = controller.axes[LEFT_Z] > 0 ? controller.axes[LEFT_Z] : (controller.buttons[brls::BUTTON_LT] ? 1.f : 0.f);
    float rzAxis = controller.axes[RIGHT_Z] > 0 ? controller.axes[RIGHT_Z] : (controller.buttons[brls::BUTTON_RT] ? 1.f : 0.f);

    // Apply inner deadzone + radial anti-deadzone
    float leftStickDeadzone = Settings::instance().get_deadzone_stick_left();
    float rightStickDeadzone = Settings::instance().get_deadzone_stick_right();
    float leftStickAntiDeadzone = Settings::instance().get_anti_deadzone_stick_left();
    float rightStickAntiDeadzone = Settings::instance().get_anti_deadzone_stick_right();

    const auto leftScaled = artemis::input::applyStickResponse(
        controller.axes[brls::LEFT_X], controller.axes[brls::LEFT_Y],
        leftStickDeadzone, leftStickAntiDeadzone);
    const auto rightScaled = artemis::input::applyStickResponse(
        controller.axes[brls::RIGHT_X], controller.axes[brls::RIGHT_Y],
        rightStickDeadzone, rightStickAntiDeadzone);

    float leftXAxis = leftScaled.x;
    float leftYAxis = leftScaled.y;
    float rightXAxis = rightScaled.x;
    float rightYAxis = rightScaled.y;

    GamepadState gamepadState{
        .buttonFlags = 0,
        .leftTrigger = static_cast<unsigned char>(
            0xFF * (!specialKey ? lzAxis : 0)),
        .rightTrigger = static_cast<unsigned char>(
            0xFF * (!specialKey ? rzAxis : 0)),
        .leftStickX = static_cast<short>(
            0x7FFF * (!specialKey ? leftXAxis : 0)),
        .leftStickY = static_cast<short>(
            -0x7FFF * (!specialKey ? leftYAxis : 0)),
        .rightStickX = static_cast<short>(
            0x7FFF * (!specialKey ? rightXAxis : 0)),
        .rightStickY = static_cast<short>(
            -0x7FFF * (!specialKey ? rightYAxis : 0)),
    };

    brls::ControllerButton a = brls::BUTTON_A;
    brls::ControllerButton b = brls::BUTTON_B;
    brls::ControllerButton x = brls::BUTTON_X;
    brls::ControllerButton y = brls::BUTTON_Y;

#define SET_GAME_PAD_STATE(LIMELIGHT_KEY, GAMEPAD_BUTTON)                      \
    controller.buttons[GAMEPAD_BUTTON]                                         \
        ? (gamepadState.buttonFlags |= LIMELIGHT_KEY)                          \
        : (gamepadState.buttonFlags &= ~LIMELIGHT_KEY);

    SET_GAME_PAD_STATE(UP_FLAG, brls::BUTTON_UP);
    SET_GAME_PAD_STATE(DOWN_FLAG, brls::BUTTON_DOWN);
    SET_GAME_PAD_STATE(LEFT_FLAG, brls::BUTTON_LEFT);
    SET_GAME_PAD_STATE(RIGHT_FLAG, brls::BUTTON_RIGHT);

#ifdef __SWITCH__
    SET_GAME_PAD_STATE(A_FLAG, b);
    SET_GAME_PAD_STATE(B_FLAG, a);
    SET_GAME_PAD_STATE(X_FLAG, y);
    SET_GAME_PAD_STATE(Y_FLAG, x);
#else
    SET_GAME_PAD_STATE(A_FLAG, a);
    SET_GAME_PAD_STATE(B_FLAG, b);
    SET_GAME_PAD_STATE(X_FLAG, x);
    SET_GAME_PAD_STATE(Y_FLAG, y);
#endif

    SET_GAME_PAD_STATE(BACK_FLAG, brls::BUTTON_BACK);
    SET_GAME_PAD_STATE(PLAY_FLAG, brls::BUTTON_START);

    SET_GAME_PAD_STATE(LB_FLAG, brls::BUTTON_LB);
    SET_GAME_PAD_STATE(RB_FLAG, brls::BUTTON_RB);

    SET_GAME_PAD_STATE(LS_CLK_FLAG, brls::BUTTON_LSB);
    SET_GAME_PAD_STATE(RS_CLK_FLAG, brls::BUTTON_RSB);

    auto guideKeys = Settings::instance().guide_key_options().buttons;
    bool guideCombo = !guideKeys.empty();
    for (auto key : guideKeys)
        guideCombo &= controller.buttons[key];

    if (guideCombo ||
        lastGamepadStates[controllerNum].buttonFlags & SPECIAL_FLAG)
        gamepadState.buttonFlags = 0;

    bool guidePressed = guideCombo || controller.buttons[brls::BUTTON_GUIDE];
    guidePressed ? (gamepadState.buttonFlags |= SPECIAL_FLAG)
               : (gamepadState.buttonFlags &= ~SPECIAL_FLAG);

    return gamepadState;
}

void MoonlightInputManager::handleControllerBattery(int slot, uint64_t nowMs) {
    if (slot < 0 || slot >= GAMEPADS_MAX)
        return;

    artemis::input::BatteryReading reading;
#ifdef __SWITCH__
    // Slot 0 is the handheld/primary pad; the rest map onto Player 2..N.
    const HidNpadIdType npadId = slot == 0
        ? (appletGetOperationMode() == AppletOperationMode_Handheld
               ? HidNpadIdType_Handheld
               : HidNpadIdType_No1)
        : static_cast<HidNpadIdType>(HidNpadIdType_No1 + slot);

    HidPowerInfo info = {};
    hidGetNpadPowerInfoSingle(npadId, &info);

    // A Joy-Con pair carries two batteries. Report the lower one so the host
    // shows the half that will run out first.
    if ((hidGetNpadStyleSet(npadId) & HidNpadStyleTag_NpadJoyDual) != 0) {
        HidPowerInfo left = {};
        HidPowerInfo right = {};
        hidGetNpadPowerInfoSplit(npadId, &left, &right);
        info = left.battery_level <= right.battery_level ? left : right;
    }

    // The caller only reaches connected slots, so treat the pad as present.
    reading = artemis::input::fromNpad(info.battery_level, info.is_powered,
                                       info.is_charging, true);
#endif

    if (!artemis::input::shouldResend(lastBatteryReadings[slot], reading,
                                      lastBatterySendMs[slot], nowMs))
        return;

    lastBatteryReadings[slot] = reading;
    lastBatterySendMs[slot] = nowMs;
    LiSendControllerBatteryEvent(static_cast<uint8_t>(slot), reading.state,
                                 reading.percentage);
    artemis::input::ControllerDiagnostics::instance().recordBattery(
        slot, reading.state, reading.percentage);
}

void MoonlightInputManager::handleControllers(bool specialKey) {
    std::lock_guard<std::mutex> lock(m_controllerMutex);
    const int reportedControllers = brls::Application::getPlatform()
                                        ->getInputManager()
                                        ->getControllersConnectedCount();
    const int controllersCount =
        artemis::input::clampControllerCount(reportedControllers);
    if (controllersCount != reportedControllers) {
        brls::Logger::warning(
            "Clamping controller count from {} to {} while handling input",
            reportedControllers, controllersCount);
    }

    const short mappedControllersCount = static_cast<short>(
        artemis::input::connectedControllerMask(controllersCount));
    const auto topology = artemis::input::controllerTopologyDelta(
        lastControllerCount, controllersCount);
    const bool topologyChanged = topology.changed;

    if (topologyChanged) {
        GamepadState releasedState;
        for (int i = topology.releaseFirst; i < topology.releaseEnd; ++i) {
            LiSendMultiControllerEvent(
                i, mappedControllersCount, releasedState.buttonFlags,
                releasedState.leftTrigger, releasedState.rightTrigger,
                releasedState.leftStickX, releasedState.leftStickY,
                releasedState.rightStickX, releasedState.rightStickY);
            lastGamepadStates[i] = {};
            lastBatteryReadings[i] = {};
            lastBatterySendMs[i] = 0;
        }

        for (int i = topology.arriveFirst; i < topology.arriveEnd; ++i) {
            Logger::debug(
                "StreamingView: controller #{} connected (mask 0x{:X})", i,
                mappedControllersCount);
            LiSendControllerArrivalEvent(
                i, mappedControllersCount, LI_CTYPE_UNKNOWN, 0,
                LI_CCAP_RUMBLE | LI_CCAP_ACCEL | LI_CCAP_GYRO |
                    LI_CCAP_BATTERY_STATE);
            lastBatteryReadings[i] = {};
            lastBatterySendMs[i] = 0;
        }
    }

    for (int i = 0; i < controllersCount; i++) {
        // Touch/mouse assist belongs to the primary player only. Other local
        // controllers must continue sending independent input.
        GamepadState gamepadState = getControllerState(i, specialKey && i == 0);
        const bool handheld =
#ifdef __SWITCH__
            i == 0 && appletGetOperationMode() == AppletOperationMode_Handheld;
#else
            false;
#endif
        artemis::input::ControllerDiagnostics::instance().recordController(
            i, true, handheld ? "Handheld" : "Controller",
            static_cast<uint16_t>(gamepadState.buttonFlags),
            gamepadState.leftTrigger, gamepadState.rightTrigger,
            gamepadState.leftStickX, gamepadState.leftStickY,
            gamepadState.rightStickX, gamepadState.rightStickY);

        if (topologyChanged || !gamepadState.is_equal(lastGamepadStates[i])) {
            lastGamepadStates[i] = gamepadState;

            if (LiSendMultiControllerEvent(
                    i, mappedControllersCount, gamepadState.buttonFlags,
                    gamepadState.leftTrigger, gamepadState.rightTrigger,
                    gamepadState.leftStickX, gamepadState.leftStickY,
                    gamepadState.rightStickX, gamepadState.rightStickY) != 0)
                brls::Logger::info("StreamingView: error sending input data");
        }

        handleControllerBattery(i, steadyNowMs());
    }

    artemis::input::ControllerDiagnostics::instance().disconnectFrom(
        controllersCount);

    lastControllerCount = controllersCount;
    m_fastPollControllers.store(controllersCount, std::memory_order_release);
}

void MoonlightInputManager::handleInput(bool ignoreTouch) {
    inputDropped = false;
    startFastPollThread();
    static brls::ControllerState rawController;
    static brls::ControllerState controller;
    static brls::RawMouseState mouse;

    brls::Application::getPlatform()
            ->getInputManager()
            ->updateUnifiedControllerState(&rawController);
    brls::Application::getPlatform()->getInputManager()->updateMouseStates(
            &mouse);
    controller = mapController(rawController);

    std::vector<brls::RawTouchState> states;
    brls::Application::getPlatform()->getInputManager()->updateTouchStates(&states);

    const auto pointer = artemis::input::InputSettingsStore::instance().pointer();
    const bool trackpadMode = artemis::input::isTrackpadMode(pointer.mode);
    const bool absoluteMode = artemis::input::isAbsoluteMode(pointer.mode);
    const uint64_t nowMs = steadyNowMs();

    auto isStreamTouch = [](const brls::TouchState& t) {
        if (!t.view)
            return true;
        if (dynamic_cast<StreamingView*>(t.view) != nullptr)
            return true;
        return t.view->hasParent() &&
               dynamic_cast<StreamingView*>(t.view->getParent()) != nullptr;
    };

    auto sendTouchScroll = [&](float mdx, float mdy) {
        const float dir =
            (pointer.naturalScrolling ? 1.0f : -1.0f) *
            (Settings::instance().swap_mouse_scroll() ? -1.0f : 1.0f);
        constexpr float kUnitsPerPx = 6.5f; // ~18.5 px per 120-unit wheel notch
        const float scale = kUnitsPerPx * pointer.scrollSensitivity;

        touchPointer.scrollAccumAbs.x += std::fabs(mdx);
        touchPointer.scrollAccumAbs.y += std::fabs(mdy);
        if (touchPointer.scrollAxis == DesktopScrollAxis::None &&
            (touchPointer.scrollAccumAbs.x >= 6.0f ||
             touchPointer.scrollAccumAbs.y >= 6.0f)) {
            touchPointer.scrollAxis =
                (touchPointer.scrollAccumAbs.y >= touchPointer.scrollAccumAbs.x)
                    ? DesktopScrollAxis::Vertical
                    : DesktopScrollAxis::Horizontal;
        }

        if (touchPointer.scrollAxis == DesktopScrollAxis::Vertical ||
            touchPointer.scrollAxis == DesktopScrollAxis::None) {
            touchPointer.scrollRemainder.y += mdy * dir * scale;
            const int v = std::clamp(
                static_cast<int>(std::trunc(touchPointer.scrollRemainder.y)),
                static_cast<int>(std::numeric_limits<short>::min()),
                static_cast<int>(std::numeric_limits<short>::max()));
            if (v != 0) {
                touchPointer.scrollRemainder.y -= static_cast<float>(v);
                LiSendHighResScrollEvent(static_cast<short>(v));
            }
        } else {
            touchPointer.scrollRemainder.x += (-mdx) * dir * scale;
            const int h = std::clamp(
                static_cast<int>(std::trunc(touchPointer.scrollRemainder.x)),
                static_cast<int>(std::numeric_limits<short>::min()),
                static_cast<int>(std::numeric_limits<short>::max()));
            if (h != 0) {
                touchPointer.scrollRemainder.x -= static_cast<float>(h);
                LiSendHighResHScrollEvent(static_cast<short>(h));
            }
        }
    };

    const int curModeInt = static_cast<int>(pointer.mode);
    if (ignoreTouch || touchPointer.lastPointerMode != curModeInt) {
        if (touchPointer.lastPointerMode ==
                static_cast<int>(artemis::input::PointerMode::MultiTouch) &&
            !activeTouchIDs.empty()) {
            for (const auto& id : activeTouchIDs) {
                LiSendTouchEvent(LI_TOUCH_EVENT_CANCEL, id.first, 0, 0, 0, 0, 0,
                                 LI_ROT_UNKNOWN);
            }
            activeTouchIDs.clear();
        }
        touchPointer.reset();
        touchPointer.lastPointerMode = curModeInt;
    }

    // Controller mouse assist belongs to the touchpad modes. A physical mouse
    // remains independent and is handled below for every pointer mode.
    bool specialKey = !ignoreTouch && trackpadMode && states.size() == 1;

    handleControllers(specialKey);
    m_fastPollActive.store(inputEnabled && !inputDropped && !specialKey,
                           std::memory_order_release);

    // Process touch pointer modes BEFORE committing mouse button edges so
    // absolute cursor placement precedes button press and drag state merges
    // cleanly with physical mouse & controller assist buttons.
    if (!ignoreTouch && trackpadMode) {
        std::vector<brls::TouchState> live;
        const auto& touches = brls::Application::currentTouchState;
        live.reserve(touches.size());
        for (const auto& t : touches) {
            if (!isStreamTouch(t))
                continue;
            if (t.phase == TouchPhase::START || t.phase == TouchPhase::STAY) {
                live.push_back(t);
            }
        }

        const float tapThresh = std::clamp(pointer.dragThreshold, 4.0f, 24.0f);
        const bool wasEmpty = touchPointer.active.empty();

        if (!live.empty()) {
            if (wasEmpty) {
                touchPointer.starts.clear();
                touchPointer.gestureStartMs = nowMs;
                touchPointer.maxFingersInGesture = live.size();
                touchPointer.movedBeyondTap = false;
                touchPointer.movedBeyondJitter = false;
                touchPointer.scrolling = false;
                touchPointer.hasMidpoint = false;
                touchPointer.scrollRemainder = {0, 0};
                touchPointer.scrollAccumAbs = {0, 0};
                touchPointer.scrollAxis = DesktopScrollAxis::None;
                if (live.size() == 1) {
                    touchPointer.primaryFingerId = live[0].fingerId;
                    touchPointer.lastPrimaryPos = live[0].position;
                    touchPointer.hasPrimary = true;

                    // Double-tap-and-hold initiates native left-button drag
                    // (and lifting without moving completes a native double-click).
                    const float dtapDist = std::hypot(
                        live[0].position.x - touchPointer.lastSingleTapPos.x,
                        live[0].position.y - touchPointer.lastSingleTapPos.y);
                    if (pointer.tapToClick &&
                        touchPointer.lastSingleTapReleaseMs != 0 &&
                        (nowMs - touchPointer.lastSingleTapReleaseMs) <= 280 &&
                        dtapDist <= std::max(36.0f, tapThresh * 3.0f)) {
                        touchPointer.dragActive = true;
                        touchPointer.lastSingleTapReleaseMs = 0;
                    }
                }
            }

            touchPointer.active.clear();
            for (const auto& t : live) {
                touchPointer.active[t.fingerId] = t.position;
                if (touchPointer.starts.find(t.fingerId) == touchPointer.starts.end()) {
                    touchPointer.starts[t.fingerId] = t.position;
                }
            }

            if (live.size() > touchPointer.maxFingersInGesture) {
                touchPointer.maxFingersInGesture = live.size();
                if (live.size() >= 2) {
                    touchPointer.dragActive = false;
                    touchPointer.hasPrimary = false;
                    touchPointer.hasMidpoint = false;
                }
                if (live.size() >= 3) {
                    touchPointer.scrolling = false;
                }
            }

            if (live.size() == 1 && touchPointer.maxFingersInGesture == 1) {
                const auto& t = live[0];
                if (!touchPointer.hasPrimary ||
                    touchPointer.primaryFingerId != t.fingerId) {
                    touchPointer.primaryFingerId = t.fingerId;
                    touchPointer.lastPrimaryPos = t.position;
                    touchPointer.hasPrimary = true;
                } else {
                    const float dx = t.position.x - touchPointer.lastPrimaryPos.x;
                    const float dy = t.position.y - touchPointer.lastPrimaryPos.y;
                    touchPointer.lastPrimaryPos = t.position;

                    const auto startIt = touchPointer.starts.find(t.fingerId);
                    const float distFromStart = (startIt != touchPointer.starts.end())
                        ? std::hypot(t.position.x - startIt->second.x,
                                     t.position.y - startIt->second.y)
                        : 0.0f;
                    if (distFromStart > tapThresh)
                        touchPointer.movedBeyondTap = true;
                    if (distFromStart > 2.5f)
                        touchPointer.movedBeyondJitter = true;

                    if (touchPointer.movedBeyondJitter && (dx != 0.0f || dy != 0.0f)) {
                        const float speed = std::hypot(dx, dy);
                        const float baseScale =
                            Settings::instance().mouse_speed_scale() * 1.35f;
                        float accelGain = 1.0f;
                        if (pointer.mode ==
                            artemis::input::PointerMode::TrackpadNatural) {
                            accelGain = (speed <= 2.5f)
                                ? 0.85f
                                : std::clamp(0.85f + 0.16f * (speed - 2.5f),
                                             0.85f, 3.2f);
                        }
                        sendRelativeMouseMove({
                            dx * baseScale * accelGain * pointer.sensitivityX,
                            dy * baseScale * accelGain * pointer.sensitivityY});
                    }
                }
            } else if (live.size() == 2 && touchPointer.maxFingersInGesture == 2) {
                const brls::Point mid{
                    0.5f * (live[0].position.x + live[1].position.x),
                    0.5f * (live[0].position.y + live[1].position.y)};
                if (!touchPointer.hasMidpoint) {
                    touchPointer.lastMidpoint = mid;
                    touchPointer.hasMidpoint = true;
                } else {
                    const float mdx = mid.x - touchPointer.lastMidpoint.x;
                    const float mdy = mid.y - touchPointer.lastMidpoint.y;
                    touchPointer.lastMidpoint = mid;

                    float maxDisp = 0.0f;
                    for (const auto& t : live) {
                        const auto it = touchPointer.starts.find(t.fingerId);
                        if (it != touchPointer.starts.end()) {
                            maxDisp = std::max(
                                maxDisp,
                                std::hypot(t.position.x - it->second.x,
                                           t.position.y - it->second.y));
                        }
                    }
                    if (maxDisp > tapThresh) {
                        touchPointer.movedBeyondTap = true;
                        touchPointer.scrolling = true;
                    }
                    if (touchPointer.scrolling && (mdx != 0.0f || mdy != 0.0f)) {
                        sendTouchScroll(mdx, mdy);
                    }
                }
            }
        } else if (!wasEmpty) {
            const uint64_t durMs = nowMs - touchPointer.gestureStartMs;
            const bool usedControllerAssist =
                controller.buttons[brls::BUTTON_RT] ||
                controller.buttons[brls::BUTTON_LT];
            if (touchPointer.dragActive) {
                touchPointer.dragActive = false;
            } else if (!touchPointer.movedBeyondTap && !touchPointer.scrolling &&
                       !usedControllerAssist) {
                if (touchPointer.maxFingersInGesture == 1 && durMs <= 280 &&
                    pointer.tapToClick) {
                    if (Settings::instance().swap_mouse_keys())
                        MoonlightInputManager::rightMouseClick();
                    else
                        MoonlightInputManager::leftMouseClick();
                    touchPointer.lastSingleTapReleaseMs = nowMs;
                    touchPointer.lastSingleTapPos = touchPointer.lastPrimaryPos;
                } else if (touchPointer.maxFingersInGesture == 2 &&
                           durMs <= 340 && pointer.twoFingerRightClick) {
                    if (Settings::instance().swap_mouse_keys())
                        MoonlightInputManager::leftMouseClick();
                    else
                        MoonlightInputManager::rightMouseClick();
                    touchPointer.lastSingleTapReleaseMs = 0;
                }
            }
            touchPointer.active.clear();
            touchPointer.starts.clear();
            touchPointer.hasPrimary = false;
            touchPointer.hasMidpoint = false;
            touchPointer.maxFingersInGesture = 0;
            touchPointer.movedBeyondTap = false;
            touchPointer.movedBeyondJitter = false;
            touchPointer.scrolling = false;
            touchPointer.scrollRemainder = {0, 0};
            touchPointer.scrollAccumAbs = {0, 0};
            touchPointer.scrollAxis = DesktopScrollAxis::None;
        }
        panStatus.reset();
    } else if (!ignoreTouch &&
               pointer.mode == artemis::input::PointerMode::MultiTouch) {
        const auto& touches = brls::Application::currentTouchState;
        for (size_t i = 0; i < touches.size(); ++i) {
            const auto& touch = touches[i];
            if (!isStreamTouch(touch))
                continue;

            uint8_t eventType = LI_TOUCH_EVENT_CANCEL;
            float pressure = 0.0f;
            float area = 0.0f;
            switch (touch.phase) {
                case TouchPhase::START:
                    eventType = LI_TOUCH_EVENT_DOWN;
                    pressure = 1.0f;
                    area = 0.02f;
                    activeTouchIDs[touch.fingerId] = true;
                    break;
                case TouchPhase::STAY:
                    eventType = LI_TOUCH_EVENT_MOVE;
                    pressure = 1.0f;
                    area = 0.02f;
                    activeTouchIDs[touch.fingerId] = true;
                    break;
                case TouchPhase::END:
                    eventType = LI_TOUCH_EVENT_UP;
                    activeTouchIDs.erase(touch.fingerId);
                    break;
                case TouchPhase::NONE:
                    eventType = LI_TOUCH_EVENT_CANCEL;
                    activeTouchIDs.erase(touch.fingerId);
                    break;
            }

            const float cw = std::max(1.0f, static_cast<float>(Application::contentWidth));
            const float ch = std::max(1.0f, static_cast<float>(Application::contentHeight));
            const auto mapped =
                artemis::video::DisplayCoordinateMapper::instance().localToStream(
                    {touch.position.x / cw, touch.position.y / ch});
            if (!mapped)
                continue;
            if (LiSendTouchEvent(eventType, touch.fingerId, mapped->x, mapped->y,
                                 pressure, area, area, LI_ROT_UNKNOWN) ==
                LI_ERR_UNSUPPORTED && i == 0) {
                if (touch.phase != TouchPhase::NONE) {
                    LiSendMousePositionEvent(
                        static_cast<short>(std::lround(mapped->x * 32767.0f)),
                        static_cast<short>(std::lround(mapped->y * 32767.0f)),
                        32767, 32767);
                }
                if (touch.phase == TouchPhase::START) {
                    touchPointer.absButtonDown = true;
                    touchPointer.absButtonRight = false;
                } else if (touch.phase == TouchPhase::END ||
                           touch.phase == TouchPhase::NONE) {
                    touchPointer.absButtonDown = false;
                }
            }
        }
    } else if (!ignoreTouch && absoluteMode) {
        const float cw = std::max(1.0f, static_cast<float>(Application::contentWidth));
        const float ch = std::max(1.0f, static_cast<float>(Application::contentHeight));
        const float tapThresh = std::clamp(pointer.dragThreshold, 4.0f, 24.0f);
        const bool swapped =
            pointer.mode == artemis::input::PointerMode::AbsoluteSwapped;

        std::vector<brls::TouchState> live;
        const auto& touches = brls::Application::currentTouchState;
        live.reserve(touches.size());
        for (const auto& t : touches) {
            if (!isStreamTouch(t))
                continue;
            const float nx = t.position.x / cw;
            const float ny = t.position.y / ch;
            if (nx < pointer.region.left || nx > pointer.region.right ||
                ny < pointer.region.top || ny > pointer.region.bottom)
                continue;
            if (t.phase == TouchPhase::START || t.phase == TouchPhase::STAY) {
                live.push_back(t);
            }
        }

        const bool wasEmpty = touchPointer.active.empty();
        if (!live.empty()) {
            if (wasEmpty) {
                touchPointer.starts.clear();
                touchPointer.gestureStartMs = nowMs;
                touchPointer.maxFingersInGesture = live.size();
                touchPointer.movedBeyondTap = false;
                touchPointer.scrolling = false;
                touchPointer.hasMidpoint = false;
                touchPointer.scrollRemainder = {0, 0};
                touchPointer.scrollAccumAbs = {0, 0};
                touchPointer.scrollAxis = DesktopScrollAxis::None;
                if (live.size() == 1) {
                    touchPointer.primaryFingerId = live[0].fingerId;
                    touchPointer.hasPrimary = true;
                }
            }

            touchPointer.active.clear();
            for (const auto& t : live) {
                touchPointer.active[t.fingerId] = t.position;
                if (touchPointer.starts.find(t.fingerId) == touchPointer.starts.end()) {
                    touchPointer.starts[t.fingerId] = t.position;
                }
            }

            if (live.size() > touchPointer.maxFingersInGesture) {
                touchPointer.maxFingersInGesture = live.size();
                if (live.size() >= 2) {
                    // Cancel single-finger hold cleanly when transitioning to
                    // a 2-finger right-click or 2-finger scroll gesture.
                    touchPointer.absButtonDown = false;
                    touchPointer.hasPrimary = false;
                    touchPointer.hasMidpoint = false;
                }
            }

            if (live.size() == 1 && touchPointer.maxFingersInGesture == 1) {
                const auto& t = live[0];
                const auto mapped =
                    artemis::video::DisplayCoordinateMapper::instance().localToStream(
                        {t.position.x / cw, t.position.y / ch});
                if (mapped) {
                    LiSendMousePositionEvent(
                        static_cast<short>(std::lround(mapped->x * 32767.0f)),
                        static_cast<short>(std::lround(mapped->y * 32767.0f)),
                        32767, 32767);
                    if (pointer.tapToClick) {
                        touchPointer.absButtonDown = true;
                        touchPointer.absButtonRight = swapped;
                    }
                }
            } else if (live.size() == 2 && touchPointer.maxFingersInGesture == 2) {
                const brls::Point mid{
                    0.5f * (live[0].position.x + live[1].position.x),
                    0.5f * (live[0].position.y + live[1].position.y)};
                if (!touchPointer.hasMidpoint) {
                    touchPointer.lastMidpoint = mid;
                    touchPointer.hasMidpoint = true;
                    const auto mapped =
                        artemis::video::DisplayCoordinateMapper::instance().localToStream(
                            {mid.x / cw, mid.y / ch});
                    if (mapped) {
                        LiSendMousePositionEvent(
                            static_cast<short>(std::lround(mapped->x * 32767.0f)),
                            static_cast<short>(std::lround(mapped->y * 32767.0f)),
                            32767, 32767);
                    }
                } else {
                    const float mdx = mid.x - touchPointer.lastMidpoint.x;
                    const float mdy = mid.y - touchPointer.lastMidpoint.y;
                    touchPointer.lastMidpoint = mid;

                    float maxDisp = 0.0f;
                    for (const auto& t : live) {
                        const auto it = touchPointer.starts.find(t.fingerId);
                        if (it != touchPointer.starts.end()) {
                            maxDisp = std::max(
                                maxDisp,
                                std::hypot(t.position.x - it->second.x,
                                           t.position.y - it->second.y));
                        }
                    }
                    if (maxDisp > tapThresh) {
                        touchPointer.movedBeyondTap = true;
                        touchPointer.scrolling = true;
                    }
                    if (touchPointer.scrolling && (mdx != 0.0f || mdy != 0.0f)) {
                        sendTouchScroll(mdx, mdy);
                    }
                }
            }
        } else if (!wasEmpty) {
            const uint64_t durMs = nowMs - touchPointer.gestureStartMs;
            touchPointer.absButtonDown = false;
            if (!touchPointer.movedBeyondTap && !touchPointer.scrolling &&
                touchPointer.maxFingersInGesture == 2 && durMs <= 340 &&
                pointer.twoFingerRightClick) {
                if (swapped)
                    MoonlightInputManager::leftMouseClick();
                else
                    MoonlightInputManager::rightMouseClick();
            }
            touchPointer.active.clear();
            touchPointer.starts.clear();
            touchPointer.hasPrimary = false;
            touchPointer.hasMidpoint = false;
            touchPointer.maxFingersInGesture = 0;
            touchPointer.movedBeyondTap = false;
            touchPointer.scrolling = false;
            touchPointer.scrollRemainder = {0, 0};
            touchPointer.scrollAccumAbs = {0, 0};
            touchPointer.scrollAxis = DesktopScrollAxis::None;
        }
    }

    float stickScrolling = 0;
    if (specialKey) {
        if (Settings::instance().swap_mouse_sticks()) {
            stickScrolling = applyStickScrollDeadzone(
                controller.axes[brls::LEFT_Y],
                Settings::instance().get_deadzone_stick_left());
        } else {
            stickScrolling =
                applyStickScrollDeadzone(controller.axes[brls::LEFT_Y],
                                         Settings::instance().get_deadzone_stick_left()) +
                applyStickScrollDeadzone(controller.axes[brls::RIGHT_Y],
                                         Settings::instance().get_deadzone_stick_right());
        }
    }

    const bool touchLeftHeld =
        touchPointer.dragActive ||
        (touchPointer.absButtonDown && !touchPointer.absButtonRight);
    const bool touchRightHeld =
        touchPointer.absButtonDown && touchPointer.absButtonRight;

    MouseStateS mouseState;
    if (trackpadMode) {
        mouseState = {
                .scroll_y = stickScrolling,
                .l_pressed = (specialKey && controller.buttons[brls::BUTTON_RT]) ||
                             touchLeftHeld || mouse.leftButton,
                .m_pressed = mouse.middleButton,
                .r_pressed = (specialKey && controller.buttons[brls::BUTTON_LT]) ||
                             touchRightHeld || mouse.rightButton
        };
    } else {
        mouseState = {
                .scroll_y = 0,
                .l_pressed = touchLeftHeld || mouse.leftButton,
                .m_pressed = mouse.middleButton,
                .r_pressed = touchRightHeld || mouse.rightButton
        };
    }

    if (Settings::instance().swap_mouse_scroll())
        mouseState.scroll_y *= -1;

    if (mouseState.l_pressed != lastMouseState.l_pressed) {
        lastMouseState.l_pressed = mouseState.l_pressed;
        auto lb = Settings::instance().swap_mouse_keys() ? BUTTON_MOUSE_RIGHT
                                                         : BUTTON_MOUSE_LEFT;
        LiSendMouseButtonEvent(mouseState.l_pressed ? BUTTON_ACTION_PRESS
                                                    : BUTTON_ACTION_RELEASE,
                               lb);
        if (!mouseState.l_pressed)
            Logger::debug("Release key lmb");
    }

    if (mouseState.m_pressed != lastMouseState.m_pressed) {
        lastMouseState.m_pressed = mouseState.m_pressed;
        LiSendMouseButtonEvent(mouseState.m_pressed ? BUTTON_ACTION_PRESS
                                                    : BUTTON_ACTION_RELEASE,
                               BUTTON_MOUSE_MIDDLE);
    }

    if (mouseState.r_pressed != lastMouseState.r_pressed) {
        lastMouseState.r_pressed = mouseState.r_pressed;
        auto rb = Settings::instance().swap_mouse_keys() ? BUTTON_MOUSE_LEFT
                                                         : BUTTON_MOUSE_RIGHT;
        LiSendMouseButtonEvent(mouseState.r_pressed ? BUTTON_ACTION_PRESS
                                                    : BUTTON_ACTION_RELEASE,
                               rb);
    }

    std::chrono::high_resolution_clock::time_point timeNow =
            std::chrono::high_resolution_clock::now();

    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
            timeNow - lastScrollSentAt)
            .count();
    if (mouseState.scroll_y != 0 &&
        (float) duration > 550 - std::fabs(mouseState.scroll_y) * 500) {
        lastScrollSentAt = timeNow;
        brls::Logger::info("Scroll sended: {}", mouseState.scroll_y);
        lastMouseState.scroll_y = mouseState.scroll_y;
        LiSendScrollEvent(mouseState.scroll_y > 0 ? 1 : -1);
    }
}

brls::ControllerState
MoonlightInputManager::mapController(brls::ControllerState controller) {
    brls::ControllerState result{};

    std::fill(result.buttons, result.buttons + sizeof(result.buttons), false);

    for (int i = 0; i < _AXES_MAX; i++)
        result.axes[i] = controller.axes[i];

    for (int i = 0; i < _BUTTON_MAX; i++) {
        result.buttons[mappingButtons[i]] |= controller.buttons[i];
    }

    return result;
}

void MoonlightInputManager::leftMouseClick() {
    LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_MOUSE_LEFT);
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_MOUSE_LEFT);
}

void MoonlightInputManager::rightMouseClick() {
    LiSendMouseButtonEvent(BUTTON_ACTION_PRESS, BUTTON_MOUSE_RIGHT);
    LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE, BUTTON_MOUSE_RIGHT);
}

bool MoonlightInputManager::moveActiveWindowToDisplay(bool moveRight) {
    const auto direction = moveRight
        ? artemis::input::DisplayDirection::Right
        : artemis::input::DisplayDirection::Left;
    const auto events = artemis::input::moveActiveWindowShortcut(
        direction, Settings::instance().host_device_os());
    std::vector<short> keys;
    keys.reserve(3);
    for (const auto& event : events) {
        if (event.pressed)
            keys.push_back(event.virtualKey);
    }
    return sendKeyboardShortcut(keys);
}

bool MoonlightInputManager::sendKeyboardShortcut(const std::vector<short>& keys) {
    const auto events = artemis::input::shortcutEvents(keys);
    if (events.empty()) return false;

    std::vector<short> pressed;
    pressed.reserve(keys.size());
    for (const short key : keys) {
        if (LiSendKeyboardEvent(key, KEY_ACTION_DOWN, 0) != 0) {
            for (auto it = pressed.rbegin(); it != pressed.rend(); ++it)
                LiSendKeyboardEvent(*it, KEY_ACTION_UP, 0);
            return false;
        }
        pressed.push_back(key);
    }

    // Keep the chord down long enough for the host to observe it, then always
    // release in reverse order. dropInput() provides the disconnect/failure
    // safety net if the delayed callback cannot run.
    brls::delay(50, [pressed] {
        for (auto it = pressed.rbegin(); it != pressed.rend(); ++it)
            LiSendKeyboardEvent(*it, KEY_ACTION_UP, 0);
    });
    return true;
}

short MoonlightInputManager::glfwKeyToVKKey(BrlsKeyboardScancode key) {
    if (BRLS_KBD_KEY_F1 <= key && key <= BRLS_KBD_KEY_F12)
        return key - BRLS_KBD_KEY_F1 + 0x70;

    if (BRLS_KBD_KEY_KP_0 <= key && key <= BRLS_KBD_KEY_KP_9)
        return key - BRLS_KBD_KEY_KP_0 + 0x60;

    switch (key) {
    case BRLS_KBD_KEY_BACKSPACE:
        return 0x08;
    case BRLS_KBD_KEY_SEMICOLON:
        return 0xBA;
    case BRLS_KBD_KEY_EQUAL:
        return 0xBB;
    case BRLS_KBD_KEY_COMMA:
        return 0xBC;
    case BRLS_KBD_KEY_MINUS:
        return 0xBD;
    case BRLS_KBD_KEY_PERIOD:
        return 0xBE;
    case BRLS_KBD_KEY_WORLD_1: // OEM_102 (> <)
        return 0xE2;
    case BRLS_KBD_KEY_SLASH:
        return 0xBF;
    case BRLS_KBD_KEY_GRAVE_ACCENT:
        return 0xC0;
    case BRLS_KBD_KEY_LEFT_BRACKET:
        return 0xDB;
    case BRLS_KBD_KEY_BACKSLASH:
        return 0xDC;
    case BRLS_KBD_KEY_RIGHT_BRACKET:
        return 0xDD;
    case BRLS_KBD_KEY_APOSTROPHE:
        return 0xDE;
    // case FIND_PROPER_NAME: // OEM_8 (§ !)
    //     return 0xDF;
    case BRLS_KBD_KEY_TAB:
        return 0x09;
    case BRLS_KBD_KEY_CAPS_LOCK:
        return 0x14;
    case BRLS_KBD_KEY_LEFT_SHIFT:
        return 0xA0;
    case BRLS_KBD_KEY_RIGHT_SHIFT:
        return 0xA1;
    case BRLS_KBD_KEY_LEFT_CONTROL:
        return 0xA2;
    case BRLS_KBD_KEY_RIGHT_CONTROL:
        return 0xA3;
    case BRLS_KBD_KEY_LEFT_ALT:
        return 0xA4;
    case BRLS_KBD_KEY_RIGHT_ALT:
        return 0xA5;
    case BRLS_KBD_KEY_ENTER:
        return 0x0D;
    case BRLS_KBD_KEY_LEFT_SUPER:
        return 0x5B;
    case BRLS_KBD_KEY_RIGHT_SUPER:
        return 0x5C;
    case BRLS_KBD_KEY_ESCAPE:
        return 0x1B;
    case BRLS_KBD_KEY_KP_ADD:
        return 0x6B;
    case BRLS_KBD_KEY_KP_DECIMAL:
        return 0x6E;
    case BRLS_KBD_KEY_KP_DIVIDE:
        return 0x6F;
    case BRLS_KBD_KEY_KP_MULTIPLY:
        return 0x6A;
    case BRLS_KBD_KEY_KP_ENTER:
        return 0x0D;
    case BRLS_KBD_KEY_NUM_LOCK:
        return 0x90;
    case BRLS_KBD_KEY_SCROLL_LOCK:
        return 0x91;
    case BRLS_KBD_KEY_PAGE_UP:
        return 0x21;
    case BRLS_KBD_KEY_PAGE_DOWN:
        return 0x22;
    case BRLS_KBD_KEY_END:
        return 0x23;
    case BRLS_KBD_KEY_HOME:
        return 0x24;
    case BRLS_KBD_KEY_LEFT:
        return 0x25;
    case BRLS_KBD_KEY_UP:
        return 0x26;
    case BRLS_KBD_KEY_RIGHT:
        return 0x27;
    case BRLS_KBD_KEY_DOWN:
        return 0x28;
    case BRLS_KBD_KEY_PRINT_SCREEN:
        return 0x2C;
    case BRLS_KBD_KEY_INSERT:
        return 0x2D;
    case BRLS_KBD_KEY_DELETE:
        return 0x2E;

    default:
        return key;
    }
}
