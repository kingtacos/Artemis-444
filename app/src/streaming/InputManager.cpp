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

#if defined(__SWITCH__) && defined(BOREALIS_USE_DEKO3D)
#include "video/deko3d/HandheldFilter.hpp"
#endif

#include "../features/input/SwitchMotionPolicy.hpp"
#include "../features/input/SwitchMotionPolicyStore.hpp"
#include "../features/input/ControllerTopology.hpp"
#include "../features/input/HostKeyboardShortcuts.hpp"
#include "../features/input/InputSettingsStore.hpp"
#include "../features/input/ControllerDiagnostics.hpp"
#include "../features/video/DisplayTransform.hpp"
#include "../features/video/DisplayTransformStore.hpp"
#include "../features/video/DisplayCoordinateMapper.hpp"

namespace {
artemis::input::MotionFallbackGate motionFallbackGate;

uint64_t steadyNowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
}

// Keep Moonlight-Switch's existing input implementation and intercept only the
// controller motion send boundary. This means mouse, keyboard, touch, rumble,
// button mapping, and controller state handling remain upstream-compatible.
static int ArtemisSendControllerMotionEvent(uint8_t controllerNumber,
                                            uint8_t motionType,
                                            float x, float y, float z) {
    const auto& options =
        artemis::input::SwitchMotionPolicyStore::instance().get();

    // Handheld NpadHandheld SixAxis is real Joy-Con motion (tagged -1 /
    // UINT8_MAX by Borealis), not an unsupported console fallback. Forward it
    // whenever gamepad motion sensors are enabled, matching Pro/detached pads.
    const bool handheldSource = controllerNumber == UINT8_MAX;
    const uint64_t nowMs = steadyNowMs();
    const bool gyro = motionType == LI_MOTION_TYPE_GYRO;
    const int motionSlot = handheldSource ? 0 : static_cast<int>(controllerNumber);
    artemis::input::ControllerDiagnostics::instance().recordMotion(
        motionSlot, gyro, x, y, z, false, nowMs);

    if (!options.allowGamepadMotionSensors) {
        return 0;
    }

    return LiSendControllerMotionEvent(
        static_cast<uint8_t>(motionSlot), motionType, x, y, z);
}

// All includes used by InputManagerLegacy.inc are already loaded above, so this
// macro only rewrites the actual motion-send calls in the original source body.
#define LiSendControllerMotionEvent ArtemisSendControllerMotionEvent
#include "InputManagerLegacy.inc"
#undef LiSendControllerMotionEvent

MoonlightInputManager::~MoonlightInputManager() {
    stopFastPollThread();
}

void MoonlightInputManager::startFastPollThread() {
#if defined(__SWITCH__) && defined(BOREALIS_USE_DEKO3D)
    if (m_fastPollThread.joinable())
        return;
    m_fastPollStop.store(false, std::memory_order_release);
    m_fastPollThread = std::thread(&MoonlightInputManager::fastPollLoop, this);
#endif
}

void MoonlightInputManager::stopFastPollThread() {
    m_fastPollActive.store(false, std::memory_order_release);
    m_fastPollStop.store(true, std::memory_order_release);
    if (m_fastPollThread.joinable())
        m_fastPollThread.join();
}

void MoonlightInputManager::fastPollLoop() {
#if defined(__SWITCH__) && defined(BOREALIS_USE_DEKO3D)
    // Elevate input poller above default 0x3B idle priority on Core 1 so
    // controller packets are never delayed behind decode or UI work.
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x26);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1u << 1);

    PadState handheldPad{};
    padInitialize(&handheldPad, HidNpadIdType_Handheld);
    padUpdate(&handheldPad);

    PadState pads[GAMEPADS_MAX]{};
    for (int i = 0; i < GAMEPADS_MAX; ++i) {
        padInitialize(&pads[i], static_cast<HidNpadIdType>(i));
        padUpdate(&pads[i]);
    }

    HidSixAxisSensorHandle motionHandles[4]{};
    hidGetSixAxisSensorHandles(&motionHandles[0], 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    hidGetSixAxisSensorHandles(&motionHandles[1], 1, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey);
    hidGetSixAxisSensorHandles(&motionHandles[2], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);
    for (auto& h : motionHandles)
        hidStartSixAxisSensor(h);
    uint64_t lastMotionSample = 0;
    uint32_t lastMotionHandleVal = 0;
    unsigned motionTickDivider = 0;

    while (!m_fastPollStop.load(std::memory_order_acquire)) {
        if (!handheld::fastInput ||
            !m_fastPollActive.load(std::memory_order_acquire)) {
            lastMotionSample = 0;
            motionTickDivider = 0;
            svcSleepThread(16'000'000ULL);
            continue;
        }

        svcSleepThread(2'000'000ULL); // 500 Hz

        if (!handheld::fastInput ||
            !m_fastPollActive.load(std::memory_order_acquire)) {
            lastMotionSample = 0;
            motionTickDivider = 0;
            continue;
        }

        const int count = std::min(
            m_fastPollControllers.load(std::memory_order_acquire),
            static_cast<int>(GAMEPADS_MAX));
        if (count <= 0)
            continue;

        padUpdate(&handheldPad);
        const bool hasHandheld = handheldPad.active_handheld;

        for (int slot = 0; slot < count; ++slot) {
            PadState* pad = nullptr;
            if (slot == 0 && hasHandheld) {
                pad = &handheldPad;
            } else {
                const int localIdx = hasHandheld ? (slot - 1) : slot;
                if (localIdx < 0 || localIdx >= GAMEPADS_MAX)
                    continue;
                pad = &pads[localIdx];
                padUpdate(pad);
            }

            if (!(pad->style_set & HidNpadStyleSet_NpadFullCtrl))
                continue;

            const uint64_t keys = padGetButtons(pad);
            // Let the main thread handle overlay combos cleanly.
            if ((keys & HidNpadButton_Minus) && (keys & HidNpadButton_Plus))
                continue;

            brls::ControllerState raw{};
            raw.buttons[brls::BUTTON_LT]    = (keys & HidNpadButton_ZL) != 0;
            raw.buttons[brls::BUTTON_LB]    = (keys & HidNpadButton_L) != 0;
            raw.buttons[brls::BUTTON_LSB]   = (keys & HidNpadButton_StickL) != 0;
            raw.buttons[brls::BUTTON_UP]    = (keys & HidNpadButton_Up) != 0;
            raw.buttons[brls::BUTTON_RIGHT] = (keys & HidNpadButton_Right) != 0;
            raw.buttons[brls::BUTTON_DOWN]  = (keys & HidNpadButton_Down) != 0;
            raw.buttons[brls::BUTTON_LEFT]  = (keys & HidNpadButton_Left) != 0;
            raw.buttons[brls::BUTTON_BACK]  = (keys & HidNpadButton_Minus) != 0;
            raw.buttons[brls::BUTTON_START] = (keys & HidNpadButton_Plus) != 0;
            raw.buttons[brls::BUTTON_RSB]   = (keys & HidNpadButton_StickR) != 0;
            raw.buttons[brls::BUTTON_Y]     = (keys & HidNpadButton_Y) != 0;
            raw.buttons[brls::BUTTON_B]     = (keys & HidNpadButton_B) != 0;
            raw.buttons[brls::BUTTON_A]     = (keys & HidNpadButton_A) != 0;
            raw.buttons[brls::BUTTON_X]     = (keys & HidNpadButton_X) != 0;
            raw.buttons[brls::BUTTON_RB]    = (keys & HidNpadButton_R) != 0;
            raw.buttons[brls::BUTTON_RT]    = (keys & HidNpadButton_ZR) != 0;

            const HidAnalogStickState stickL = padGetStickPos(pad, 0);
            const HidAnalogStickState stickR = padGetStickPos(pad, 1);
            raw.axes[brls::LEFT_X]  = static_cast<float>(stickL.x) / static_cast<float>(0x7FFF);
            raw.axes[brls::LEFT_Y]  = static_cast<float>(stickL.y) / static_cast<float>(0x7FFF) * -1.0f;
            raw.axes[brls::RIGHT_X] = static_cast<float>(stickR.x) / static_cast<float>(0x7FFF);
            raw.axes[brls::RIGHT_Y] = static_cast<float>(stickR.y) / static_cast<float>(0x7FFF) * -1.0f;

            std::lock_guard<std::mutex> lock(m_controllerMutex);
            if (!m_fastPollActive.load(std::memory_order_acquire) ||
                !inputEnabled || inputDropped || slot >= lastControllerCount) {
                break;
            }

            brls::ControllerState controller = mapController(raw);

            auto guideKeys = Settings::instance().guide_key_options().buttons;
            bool guideCombo = !guideKeys.empty();
            for (auto key : guideKeys)
                guideCombo &= controller.buttons[key];
            if (guideCombo || (lastGamepadStates[slot].buttonFlags & SPECIAL_FLAG))
                continue;

            const auto leftScaled = artemis::input::applyStickResponse(
                controller.axes[brls::LEFT_X], controller.axes[brls::LEFT_Y],
                Settings::instance().get_deadzone_stick_left(),
                Settings::instance().get_anti_deadzone_stick_left());
            const auto rightScaled = artemis::input::applyStickResponse(
                controller.axes[brls::RIGHT_X], controller.axes[brls::RIGHT_Y],
                Settings::instance().get_deadzone_stick_right(),
                Settings::instance().get_anti_deadzone_stick_right());
            const float leftXAxis = leftScaled.x;
            const float leftYAxis = leftScaled.y;
            const float rightXAxis = rightScaled.x;
            const float rightYAxis = rightScaled.y;

            GamepadState state{
                .buttonFlags = 0,
                .leftTrigger = static_cast<unsigned char>(
                    controller.buttons[brls::BUTTON_LT] ? 0xFF : 0),
                .rightTrigger = static_cast<unsigned char>(
                    controller.buttons[brls::BUTTON_RT] ? 0xFF : 0),
                .leftStickX = static_cast<short>(0x7FFF * leftXAxis),
                .leftStickY = static_cast<short>(-0x7FFF * leftYAxis),
                .rightStickX = static_cast<short>(0x7FFF * rightXAxis),
                .rightStickY = static_cast<short>(-0x7FFF * rightYAxis),
            };

            if (controller.buttons[brls::BUTTON_UP])    state.buttonFlags |= UP_FLAG;
            if (controller.buttons[brls::BUTTON_DOWN])  state.buttonFlags |= DOWN_FLAG;
            if (controller.buttons[brls::BUTTON_LEFT])  state.buttonFlags |= LEFT_FLAG;
            if (controller.buttons[brls::BUTTON_RIGHT]) state.buttonFlags |= RIGHT_FLAG;
            // Switch layout matches InputManagerLegacy.inc (#ifdef __SWITCH__).
            if (controller.buttons[brls::BUTTON_B])     state.buttonFlags |= A_FLAG;
            if (controller.buttons[brls::BUTTON_A])     state.buttonFlags |= B_FLAG;
            if (controller.buttons[brls::BUTTON_Y])     state.buttonFlags |= X_FLAG;
            if (controller.buttons[brls::BUTTON_X])     state.buttonFlags |= Y_FLAG;
            if (controller.buttons[brls::BUTTON_BACK])  state.buttonFlags |= BACK_FLAG;
            if (controller.buttons[brls::BUTTON_START]) state.buttonFlags |= PLAY_FLAG;
            if (controller.buttons[brls::BUTTON_LB])    state.buttonFlags |= LB_FLAG;
            if (controller.buttons[brls::BUTTON_RB])    state.buttonFlags |= RB_FLAG;
            if (controller.buttons[brls::BUTTON_LSB])   state.buttonFlags |= LS_CLK_FLAG;
            if (controller.buttons[brls::BUTTON_RSB])   state.buttonFlags |= RS_CLK_FLAG;

            if (!state.is_equal(lastGamepadStates[slot])) {
                lastGamepadStates[slot] = state;
                const short activeMask = static_cast<short>(
                    artemis::input::connectedControllerMask(lastControllerCount));
                LiSendMultiControllerEvent(
                    static_cast<short>(slot), activeMask, state.buttonFlags,
                    state.leftTrigger, state.rightTrigger,
                    state.leftStickX, state.leftStickY,
                    state.rightStickX, state.rightStickY);
            }
        }

        // Poll SixAxis at 100 Hz (every 5x 2ms ticks), box-averaging all fresh
        // 200 Hz IMU samples since the previous send to eliminate aliasing and
        // match Sunshine's requested 100 Hz rate with proper m/s^2 gravity.
        if (++motionTickDivider >= 5) {
            motionTickDivider = 0;
            if (artemis::input::SwitchMotionPolicyStore::instance()
                    .get()
                    .allowGamepadMotionSensors) {
                HidSixAxisSensorHandle activeHandle{};
                bool hasHandle = false;
                if (hasHandheld) {
                    activeHandle = motionHandles[0];
                    hasHandle = true;
                } else {
                    const uint64_t style = pads[0].style_set;
                    if (style & HidNpadStyleTag_NpadFullKey) {
                        activeHandle = motionHandles[1];
                        hasHandle = true;
                    } else if (style & HidNpadStyleTag_NpadJoyDual) {
                        const u64 attrib = padGetAttributes(&pads[0]);
                        if (attrib & HidNpadAttribute_IsRightConnected) {
                            activeHandle = motionHandles[3];
                            hasHandle = true;
                        } else if (attrib & HidNpadAttribute_IsLeftConnected) {
                            activeHandle = motionHandles[2];
                            hasHandle = true;
                        }
                    }
                }

                if (hasHandle) {
                    if (activeHandle.type_value != lastMotionHandleVal) {
                        lastMotionHandleVal = activeHandle.type_value;
                        lastMotionSample = 0;
                    }
                    HidSixAxisSensorState samples[16]{};
                    const size_t n =
                        hidGetSixAxisSensorStates(activeHandle, samples, 16);
                    float sumAx = 0.0f, sumAy = 0.0f, sumAz = 0.0f;
                    float sumGx = 0.0f, sumGy = 0.0f, sumGz = 0.0f;
                    int used = 0;
                    uint64_t maxSample = lastMotionSample;

                    for (size_t i = 0; i < n; ++i) {
                        const auto& s = samples[i];
                        if (!(s.attributes & HidSixAxisSensorAttribute_IsConnected))
                            continue;
                        if (lastMotionSample != 0 && s.sampling_number <= lastMotionSample)
                            continue;
                        const auto& a = s.acceleration;
                        const auto& g = s.angular_velocity;
                        if (a.x == 0.0f && a.y == 0.0f &&
                            (a.z == 0.0f || a.z == -1.0f) &&
                            g.x == 0.0f && g.y == 0.0f && g.z == 0.0f)
                            continue;

                        sumAx += a.x;
                        sumAy += a.y;
                        sumAz += a.z;
                        sumGx += g.x;
                        sumGy += g.y;
                        sumGz += g.z;
                        ++used;
                        if (s.sampling_number > maxSample)
                            maxSample = s.sampling_number;
                        // On first read after activation, take only the newest
                        // sample instead of averaging stale pre-stream history.
                        if (lastMotionSample == 0)
                            break;
                    }

                    if (used > 0) {
                        lastMotionSample = maxSample;
                        const float inv = 1.0f / static_cast<float>(used);
                        constexpr float kGravity = 9.80665f;
                        constexpr float kTurnsToDeg = 360.0f;
                        const float ax = sumAx * inv;
                        const float ay = sumAy * inv;
                        const float az = sumAz * inv;
                        const float gx = sumGx * inv;
                        const float gy = sumGy * inv;
                        const float gz = sumGz * inv;
                        ArtemisSendControllerMotionEvent(
                            0, LI_MOTION_TYPE_ACCEL,
                            -ax * kGravity, -az * kGravity, ay * kGravity);
                        ArtemisSendControllerMotionEvent(
                            0, LI_MOTION_TYPE_GYRO,
                            gx * kTurnsToDeg, gz * kTurnsToDeg, -gy * kTurnsToDeg);
                    }
                }
            }
        }
    }

    for (auto& h : motionHandles)
        hidStopSixAxisSensor(h);
#endif
}
