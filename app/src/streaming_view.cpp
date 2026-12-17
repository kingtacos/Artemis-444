#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
#include "streaming/video/deko3d/HandheldFilter.hpp"
#endif
//
//  streaming_view.cpp
//  Moonlight
//
//  Created by Даниил Виноградов on 27.05.2021.
//

#ifdef __SWITCH__
#include <borealis/platforms/switch/switch_input.hpp>
#endif

#include "streaming_view.hpp"
#include "AVFrameHolder.hpp"
#include "InputManager.hpp"
#include "click_gesture_recognizer.hpp"
#include "helper.hpp"
#include "ingame_overlay_view.hpp"
#include "streaming_input_overlay.hpp"
#include "two_finger_scroll_recognizer.hpp"
#include "features/input/InputSettingsStore.hpp"
#include "features/apollo/ApolloHostOptionsStore.hpp"
#include "features/stream/AdvancedStreamOptionsStore.hpp"
#include "features/input/SwitchMotionPolicyStore.hpp"
#include "features/video/ZoomPanStore.hpp"
#include "video/VideoScaleStore.hpp"
#include "features/ui/StatsOverlayLayout.hpp"
#include "streaming/StreamConfigProfileStore.hpp"
#include "streaming/HostProfileKey.hpp"
#include "streaming/StreamDisconnectPolicy.hpp"
#include "streaming/StreamProfileStore.hpp"
#include "streaming/StreamUiLifecycle.hpp"
#include "utils/ArtemisPlatformFeatures.hpp"
#include "utils/UsableMac.hpp"
#include <Limelight.h>
#include <chrono>
#include <filesystem>
#include <nanovg.h>
#include <vector>

#if defined(__SDL3__)
#include <SDL3/SDL.h>
#elif defined(__SDL2__)
#include <SDL2/SDL.h>
#endif

using namespace brls;

namespace {
const char* kProfileSessionBackupSuffix = ".profile-session.bak";

std::vector<std::filesystem::path> globalSettingsFiles() {
    const auto dir =
        std::filesystem::path(Settings::instance().working_dir());
    return {
        dir / "settings.json",
        dir / "artemis_advanced_stream.json",
        dir / "artemis_video_scale.json",
        dir / "artemis_stream.json",
        dir / "artemis_input.json",
        dir / "artemis_zoom_pan.json",
        dir / "artemis_motion.json",
    };
}

void backupGlobalSettingsFiles() {
    std::error_code ec;
    for (const auto& path : globalSettingsFiles()) {
        const auto bak = path.string() + kProfileSessionBackupSuffix;
        std::filesystem::remove(bak, ec);
        if (std::filesystem::exists(path, ec))
            std::filesystem::copy_file(
                path, bak, std::filesystem::copy_options::overwrite_existing,
                ec);
    }
}

void restoreGlobalSettingsFiles() {
    std::error_code ec;
    for (const auto& path : globalSettingsFiles()) {
        const auto bak = path.string() + kProfileSessionBackupSuffix;
        if (std::filesystem::exists(bak, ec)) {
            std::filesystem::copy_file(
                bak, path, std::filesystem::copy_options::overwrite_existing,
                ec);
            std::filesystem::remove(bak, ec);
        }
    }
}
} // namespace

#ifdef PLATFORM_TVOS
extern void updatePreferredDisplayMode(bool streamActive);
#endif

void setBottomBarStatus(const char *value) {
#if defined(__SDL2__) || defined(__SDL3__)
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, value);
#endif
}

void overrideButtonsIfNeeded(bool value) {
#ifdef PLATFORM_SWITCH
    ((SwitchInputManager*) brls::Application::getPlatform()->getInputManager())->setScreenshotButtonOverrideMode(ButtonOverrideMode::NONE);
    ((SwitchInputManager*) brls::Application::getPlatform()->getInputManager())->setHomeButtonOverrideMode(ButtonOverrideMode::NONE);
    if (!value) return;

    switch (Settings::instance().get_overlay_system_button()) {
        case ButtonOverrideType::NONE: break;
        case ButtonOverrideType::HOME:
            ((SwitchInputManager*) brls::Application::getPlatform()->getInputManager())->setHomeButtonOverrideMode(ButtonOverrideMode::CUSTOM_EVENT);
            break;  
        case ButtonOverrideType::SCREENSHOT:
            ((SwitchInputManager*) brls::Application::getPlatform()->getInputManager())->setScreenshotButtonOverrideMode(ButtonOverrideMode::CUSTOM_EVENT);
            break;
    }

    switch (Settings::instance().get_guide_system_button()) {
        case ButtonOverrideType::NONE: break;
        case ButtonOverrideType::HOME:
            ((SwitchInputManager*) brls::Application::getPlatform()->getInputManager())->setHomeButtonOverrideMode(ButtonOverrideMode::GUIDE_BUTTON);
            break;  
        case ButtonOverrideType::SCREENSHOT:
            ((SwitchInputManager*) brls::Application::getPlatform()->getInputManager())->setScreenshotButtonOverrideMode(ButtonOverrideMode::GUIDE_BUTTON);
            break;
    }
#endif
}

StreamingView::StreamingView(const Host& host, const AppInfo& app) : host(host), app(app) {
    Application::getPlatform()->disableScreenDimming(true);

    setFocusable(true);
    setHideHighlight(true);
    loader = new LoadingOverlay(this);

    keyboardHolder = new Box(Axis::COLUMN);
    keyboardHolder->detach();
    keyboardHolder->setJustifyContent(JustifyContent::FLEX_END);
    keyboardHolder->setAlignItems(AlignItems::STRETCH);
    addView(keyboardHolder);

    session = new MoonlightSession(host.preferred_address(), app.app_id,
                                   app.app_uuid);

#if ARTEMIS_END_STREAM_ON_FOCUS_LOSS
    // Switch sleep/HOME: subscribe once here, not in onFocusGained (that fires
    // when overlays close). Disabled on desktop so alt-tab does not kill streams.
    windowFocusSubscription =
        Application::getWindowFocusChangedEvent()->subscribe(
            [this](bool focused) { this->onWindowFocusChanged(focused); });
#endif

    // HOMEBREW exit / language restart: cancel host before ThreadPool dies.
    windowShouldCloseSubscription =
        Application::getWindowShouldCloseEvent()->subscribe([this] {
            MoonlightInputManager::instance().stopFastPollThread();
#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
            svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
            handheld::applyNvdecBoost(false);
            handheld::telemetry.stop();
            handheld::pacingLogger.stop();
#endif
            if (terminated || !session)
                return;
            terminated = true;
            pendingTeardownTerminateApp =
                artemis::streaming::shouldTerminateHostOnApplicationExit();
            session->stopForApplicationExit();
        });

    // The input manager outlives every stream. Forget what the previous host
    // was told so this session re-announces its pads, which is what makes
    // rumble, motion and battery work on the second stream of a run.
    MoonlightInputManager::instance().resetForNewSession();

#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
    // Elevate main render/present thread on Core 0 above AudioRecv (0x2C)
    // to prevent audio packets preempting our tight VSync present deadline.
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x28);
    handheld::applyNvdecBoost(handheld::nvdecMaxClock);
    handheld::pacing.reset();
    Application::setSwapInterval(handheld::disableVsync ? 0 : 1);
#endif

#if ARTEMIS_CLEAR_RUMBLE_ON_STREAM_START
    // Clear any rumble left from wireless pads connected before launch.
    clearControllerRumble();
#endif

#ifdef PLATFORM_TVOS
        updatePreferredDisplayMode(true);
#endif

    ASYNC_RETAIN
    GameStreamClient::instance().connect(
        host, [ASYNC_TOKEN](GSResult<SERVER_DATA> result) {
            ASYNC_RELEASE
            if (!result.isSuccess()) {
                terminate(false);
                showError(result.error());
                return;
            }

            session->set_address(
                GameStreamClient::instance().active_address(this->host));

            const auto hostKey = artemis::streaming::host_profile_key(
                this->host, result.value().mac);
            auto& profileStore =
                artemis::streaming::StreamConfigProfileStore::instance();
            const auto selectedProfileId =
                profileStore.selectedForHost(hostKey);
            if (!selectedProfileId.empty()) {
                backupGlobalSettingsFiles();
                profileStore.applyToSettings(selectedProfileId, false);
                appliedProfileToRuntime = true;
            }

            artemis::apollo::ApolloHostOptions stored =
                artemis::apollo::ApolloHostOptionsStore::instance().get(hostKey);
            int profileWidth = Application::windowWidth;
            int profileHeight = Application::windowHeight;
            if (auto named = profileStore.get(selectedProfileId);
                named && named->resolutionHeight > 0) {
                profileWidth = named->resolutionWidth();
                profileHeight = named->resolutionHeight;
            } else {
                const auto customProfile =
                    artemis::streaming::StreamProfileStore::instance().get();
                if (customProfile.customResolutionEnabled) {
                    profileWidth = customProfile.width;
                    profileHeight = customProfile.height;
                } else if (Settings::instance().resolution() > 0) {
                    profileHeight = Settings::instance().resolution();
                    profileWidth = artemis::streaming::streamWidthFromHeight(
                        profileHeight, Settings::instance().aspect_ratio());
                }
            }
            stored = artemis::apollo::validateApolloHostOptions(stored);
            const auto profile = artemis::apollo::resolveVirtualDisplay(
                stored, profileWidth, profileHeight);
            APOLLO_LAUNCH_OPTIONS launch;
            launch.virtualDisplay = profile.enabled && !this->app.input_only;
            launch.appUuid = this->app.app_uuid;
            launch.width = profile.width;
            launch.height = profile.height;
            launch.refreshRate = profile.refreshRate;
            launch.scaleFactor = stored.scaleFactor;
            session->setApolloLaunchOptions(std::move(launch));

            ASYNC_RETAIN
            session->start([ASYNC_TOKEN](GSResult<bool> result) {
                ASYNC_RELEASE

                loader->setHidden(true);
                if (!result.isSuccess()) {
                    terminate(false);
                    showError(result.error());
                }
            }, result.value().isSunshine());
        });

    MoonlightInputManager::instance().reloadButtonMappingLayout();

    static bool lMouseKeyGate = false;
    static bool lMouseKeyUsed = false;
    addGestureRecognizer(new FingersGestureRecognizer([](){
                             return Settings::instance().get_keyboard_fingers();
                         }, [this] { addKeyboard(); }));

    addGestureRecognizer(
        new ClickGestureRecognizer(1, [](TapGestureStatus status) {
            const auto& pointer = artemis::input::InputSettingsStore::instance().pointer();
            if (!artemis::input::isTrackpadMode(pointer.mode) || !pointer.tapToClick) return;

            if (status.state == brls::GestureState::END) {
                Logger::debug("Left mouse click");
                MoonlightInputManager::leftMouseClick();
                lMouseKeyGate = true;
                delay(200, [] { lMouseKeyGate = false; });
            }
        }));

    addGestureRecognizer(
        new ClickGestureRecognizer(2, [](TapGestureStatus status) {
            const auto& pointer = artemis::input::InputSettingsStore::instance().pointer();
            if (!artemis::input::isTrackpadMode(pointer.mode) ||
                !pointer.twoFingerRightClick) return;

            if (status.state == brls::GestureState::END) {
                Logger::debug("Right mouse click");
                MoonlightInputManager::rightMouseClick();
            }
        }));

    addGestureRecognizer(new PanGestureRecognizer(
        [this](PanGestureStatus status, Sound* sound) {
            static bool overlayTriggered = false;

            // Close keyboard by swiping outside of it
            if (status.state == brls::GestureState::START) {
                removeKeyboard();
                overlayTriggered = false;
            }

            // Open overlay by swipe from left screen corner
            bool hasControllers = Application::getPlatform()->getInputManager()->getControllersConnectedCount() > 0;
            if (!Settings::instance().disable_overlay_swipe() && !hasControllers &&
                !overlayTriggered && status.state == brls::GestureState::STAY &&
                status.startPosition.x < 100 && status.position.x > 200) {
                overlayTriggered = true;
                auto overlay = new IngameOverlay(this);
                Application::pushActivity(new Activity(overlay));
            }

            if (!artemis::input::isTrackpadMode(
                    artemis::input::InputSettingsStore::instance().pointer().mode)) return;

            if (status.state == brls::GestureState::UNSURE && lMouseKeyGate) {
                lMouseKeyGate = false;
                lMouseKeyUsed = true;
            } else if (status.state == brls::GestureState::START) {
                if (lMouseKeyUsed) {
//                    Logger::debug("Pressed key at {}", status.state);
                    LiSendMouseButtonEvent(BUTTON_ACTION_PRESS,
                                           BUTTON_MOUSE_LEFT);
                }
            } else if (status.state == brls::GestureState::STAY) {
                brls::RawMouseState mouseState;
                Application::getPlatform()->getInputManager()->updateMouseStates(&mouseState);
                // Dirty hack to not update pan if mouse left button is pressed, because pan gesture recognizer will append its speed with raw mouse value
                // Need to improve gesture recognizers to determine the input source and ignore it for mouse
                if (!mouseState.leftButton) {
                    MoonlightInputManager::instance().updateTouchScreenPanDelta(
                            status);
                }
            } else if (lMouseKeyUsed) {
//                Logger::debug("Release key at {}", status.state);
                LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,
                                       BUTTON_MOUSE_LEFT);
                lMouseKeyUsed = false;
            }
        },
        PanAxis::ANY));

    scrollTouchRecognizer = new TwoFingerScrollGestureRecognizer(
            [this](TwoFingerScrollState state) {
                const auto& pointer = artemis::input::InputSettingsStore::instance().pointer();
                if (!artemis::input::isTrackpadMode(pointer.mode)) return;

                if (state.state == brls::GestureState::START)
                    this->touchScrollCounter = 0;

                int threshold = int(state.delta.y / 25);
                if (threshold != this->touchScrollCounter) {
                    Logger::debug("Scroll on: {}",
                                  threshold - this->touchScrollCounter);
                    int invert = (Settings::instance().swap_mouse_scroll() ? -1 : 1) *
                                 (pointer.naturalScrolling ? -1 : 1);
                    char scrollCount = threshold - this->touchScrollCounter;
                    LiSendScrollEvent(scrollCount * invert * pointer.scrollSensitivity);
                    this->touchScrollCounter = threshold;
                }
            });
    addGestureRecognizer(scrollTouchRecognizer);

    keysSubscription =
        Application::getPlatform()
            ->getInputManager()
            ->getKeyboardKeyStateChanged()
            ->subscribe([this, host, app](brls::KeyState state) {
                if (state.key == BRLS_KBD_KEY_ESCAPE) {
                    static std::chrono::high_resolution_clock::time_point
                        clock_counter;
                    static bool buttonState = false;
                    static bool used = false;

                    auto duration =
                        std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::high_resolution_clock::now() -
                            clock_counter);

                    if (!buttonState && state.pressed) {
                        buttonState = true;
                        clock_counter =
                            std::chrono::high_resolution_clock::now();
                    } else if (buttonState && !state.pressed) {
                        buttonState = false;
                        used = false;
                    } else if (buttonState && duration.count() >= 2 && !used) {
                        used = true;

                        auto overlay = new IngameOverlay(this);
                        Application::pushActivity(new Activity(overlay));
                    }
                }
            });
}

void StreamingView::onFocusGained() {
    Box::onFocusGained();

    if (terminated)
        return;

    MoonlightInputManager::instance().setInputEnabled(true);

    if (!blocked) {
        blocked = true;
        Application::blockInputs(true);
    }

    tempInputLock = true;
    ASYNC_RETAIN
    delay(300, [ASYNC_TOKEN]() {
        ASYNC_RELEASE
        this->tempInputLock = false;
    });

    Application::getPlatform()->getInputManager()->setPointerLock(true);

    overrideButtonsIfNeeded(true);
    setBottomBarStatus("1");

    scrollTouchRecognizer->forceReset();
}

#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
extern "C" void LiGetSwitchBatchStats(int* active, uint64_t* calls, uint64_t* pkts);
#endif

void StreamingView::onFocusLost() {
    Box::onFocusLost();

    MoonlightInputManager::instance().setInputEnabled(false);
    MoonlightInputManager::instance().dropInput();

    releaseInputBlock();

    removeKeyboard();
    Application::getPlatform()->getInputManager()->setPointerLock(false);

    overrideButtonsIfNeeded(false);
    setBottomBarStatus("2");

    if (bottombarDelayTask != -1)
        cancelDelay(bottombarDelayTask);
}

void StreamingView::draw(NVGcontext* vg, float x, float y, float width,
                         float height, Style style, FrameContext* ctx) {
    // Once terminate() starts, skip all GPU/input/overlay work so Host menu
    // navigation cannot race deko3d teardown (Switch orange-screen crash).
    if (terminated)
        return;

#if ARTEMIS_END_STREAM_ON_FOCUS_LOSS
    if (pendingSuspendTerminate) {
        // Focus callback only records intent; tear down here on the main loop.
        pendingSuspendTerminate = false;
        terminate(artemis::streaming::shouldTerminateHostOnApplicationExit());
        return;
    }
#endif

    if (session->is_terminated()) {
        terminate(false);
        return;
    }

    if (artemis::streaming::shouldPresentStreamFrame(session->is_terminated(),
                                                     session->is_active())) {
#if defined(PLATFORM_SWITCH)
#if defined(BOREALIS_USE_DEKO3D)
        {
            const float periodMs = Settings::instance().fps() > 0
                ? (1000.0f / static_cast<float>(Settings::instance().fps()))
                : 16.6667f;
            handheld::pacing.onFrameStart(std::chrono::steady_clock::now(),
                                          periodMs);
        }
#endif
        const int presentW =
            Application::windowWidth > 0 ? Application::windowWidth : (int)width;
        const int presentH =
            Application::windowHeight > 0 ? Application::windowHeight
                                          : (int)height;
        session->draw(vg, presentW, presentH);
#else
        session->draw(vg, (int)width, (int)height);
#endif
    }

    if (!tempInputLock && session->is_active())
        handleInput();
    handleOverlayCombo();
    handleMouseInputCombo();

    if (session->connection_status_is_poor()) {
        nvgFontSize(vg, 20);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

        nvgFontBlur(vg, 3);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, 255));
        nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
        nvgText(vg, 50, height - 28, "\uE140 Bad connection...", nullptr);

        nvgFontBlur(vg, 0);
        nvgFillColor(vg, nvgRGBA(255, 255, 255, 255));
        nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
        nvgText(vg, 50, height - 28, "\uE140 Bad connection...", nullptr);
    }

    if (session->use_hdr() != m_use_hdr) {
        m_use_hdr = session->use_hdr();

#ifdef PLATFORM_TVOS
        updatePreferredDisplayMode(true);
#endif
    }

#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
    if (session->is_active()) {
        const auto stats = session->session_stats();
        const auto& video = stats->video_decode_stats;
        const auto& render = stats->video_render_stats;
        const auto& holder = AVFrameHolder::instance();
        const bool isPoor = session->connection_status_is_poor();

        if (handheld::nvdecMaxClock) {
            handheld::updateNvdecDfs(video.current_decoding_time,
                                     handheld::pacing.consumeDecSpikeMs(),
                                     LiGetMillis());
        }

        static const void* s_lastSession = nullptr;
        static uint64_t s_sessionStartMs = 0;
        static uint64_t s_lastPollMs = 0;
        static uint64_t s_lastDrops = 0;
        static uint64_t s_dropsPerSec = 0;
        static size_t s_lastRepeats = 0;
        static size_t s_lastSkips = 0;
        static size_t s_repeatsPerSec = 0;
        static size_t s_skipsPerSec = 0;
        static uint32_t s_poorTrips = 0;
        static bool s_wasPoor = false;
        static uint32_t s_rtt = 0, s_rttVar = 0;
        static bool s_haveRtt = false;
        static bool s_haveLink = false, s_isWifi = true;
        static uint32_t s_bars = 0;
        static int s_rcvBufKB = 0;
        static bool s_isAppMode = true;
        static bool s_telemetryActive = false;
        static bool s_pacingLogActive = false;

        const uint64_t nowMs = LiGetMillis();
        if (s_lastSession != session) {
            s_lastSession = session;
            s_sessionStartMs = nowMs;
            s_lastPollMs = 0;
            s_lastDrops = 0;
            s_dropsPerSec = 0;
            s_lastRepeats = 0;
            s_lastSkips = 0;
            s_repeatsPerSec = 0;
            s_skipsPerSec = 0;
            s_poorTrips = 0;
            s_wasPoor = false;
            s_haveRtt = false;
            s_haveLink = false;
            handheld::readNetEnv(s_rcvBufKB, s_isAppMode);
            handheld::netReasmMs.store(0.0f, std::memory_order_relaxed);
            handheld::netReasmMaxMs.store(0.0f, std::memory_order_relaxed);
            handheld::decQueueMs.store(0.0f, std::memory_order_relaxed);
            handheld::maxFrameKB.store(0, std::memory_order_relaxed);
            handheld::decodeErrors.store(0, std::memory_order_relaxed);
            handheld::pacing.reset();
            handheld::pacingLogger.stop();
            s_pacingLogActive = false;
            handheld::telemetry.stop();
            s_telemetryActive = false;
        }
        if (handheld::pacingMetrics && !s_pacingLogActive) {
            handheld::pacingLogger.start(Settings::instance().working_dir());
            s_pacingLogActive = true;
        } else if (!handheld::pacingMetrics && s_pacingLogActive) {
            handheld::pacingLogger.stop();
            s_pacingLogActive = false;
        }
        if (handheld::netDebug && !s_telemetryActive) {
            handheld::telemetry.start(session->address(), nowMs);
            s_telemetryActive = true;
        } else if (!handheld::netDebug && s_telemetryActive) {
            handheld::telemetry.stop();
            s_telemetryActive = false;
        }

        if (isPoor && !s_wasPoor) {
            s_poorTrips++;
        }
        s_wasPoor = isPoor;

        const uint64_t totalFrames =
            static_cast<uint64_t>(video.total_received_frames) +
            static_cast<uint64_t>(video.network_dropped_frames);
        const double dropPct = totalFrames > 0
            ? (100.0 * static_cast<double>(video.network_dropped_frames) /
               static_cast<double>(totalFrames))
            : 0.0;
        const double targetMbps = Settings::instance().bitrate() / 1000.0;
        const int pendQ = LiGetPendingVideoFrames();
        const float netMs = handheld::netReasmMs.load(std::memory_order_relaxed);
        const float decQMs = handheld::decQueueMs.load(std::memory_order_relaxed);
        const uint32_t decErrs = handheld::decodeErrors.load(std::memory_order_relaxed);

        if (s_lastPollMs == 0 || nowMs - s_lastPollMs >= 1000) {
            const size_t curRepeats = holder.getFakeFrameStat();
            const size_t curSkips = holder.getFrameDropStat();
            if (s_lastPollMs != 0) {
                s_dropsPerSec = video.network_dropped_frames >= s_lastDrops
                    ? (video.network_dropped_frames - s_lastDrops) : 0;
                s_repeatsPerSec = curRepeats >= s_lastRepeats
                    ? (curRepeats - s_lastRepeats) : 0;
                s_skipsPerSec = curSkips >= s_lastSkips
                    ? (curSkips - s_lastSkips) : 0;
            } else {
                s_dropsPerSec = 0;
                s_repeatsPerSec = 0;
                s_skipsPerSec = 0;
            }
            s_lastDrops = video.network_dropped_frames;
            s_lastRepeats = curRepeats;
            s_lastSkips = curSkips;
            s_haveRtt = LiGetEstimatedRttInfo(&s_rtt, &s_rttVar);
            s_haveLink = handheld::readLinkInfo(s_isWifi, s_bars);
            const auto pSnap = handheld::pacing.flushSecond();
            s_lastPollMs = nowMs;

            if (s_pacingLogActive && pSnap.valid) {
                const double tSec = (nowMs >= s_sessionStartMs)
                    ? static_cast<double>(nowMs - s_sessionStartMs) / 1000.0
                    : 0.0;
                const auto& gpu = handheld::timing;
                const auto pRow = fmt::format(
                    "{:.1f},{:.1f},{:.2f},{:.2f},{:.2f},{:.2f},{},{},"
                    "{},{},{},{},{:.2f},{:.2f},"
                    "{:.2f},{:.2f},{:.2f},{},{:.1f},{:.1f},{},{},{:.1f}\n",
                    tSec, render.rendered_fps,
                    pSnap.dtP50, pSnap.dtP95, pSnap.dtP99, pSnap.dtMax,
                    pSnap.hitches22Sec, pSnap.hitchesTotal,
                    s_repeatsPerSec, s_skipsPerSec,
                    pSnap.llWaitsSec, pSnap.llMissesSec,
                    gpu.mean, gpu.p95,
                    video.current_decoding_time, pSnap.decP95, pSnap.decMax,
                    handheld::nvdecClockMHz,
                    video.current_queue_wait_ms, video.current_client_pipeline_ms,
                    holder.getFrameQueueSize(),
                    video.network_dropped_frames, video.current_video_mbps);
                handheld::pacingLogger.logRow(pRow);
            }

            if (s_telemetryActive) {
                const float netMaxMs =
                    handheld::netReasmMaxMs.exchange(0.0f, std::memory_order_relaxed);
                const uint32_t maxFrmKB =
                    handheld::maxFrameKB.exchange(0, std::memory_order_relaxed);
                const double tSec = (nowMs >= s_sessionStartMs)
                    ? static_cast<double>(nowMs - s_sessionStartMs) / 1000.0
                    : 0.0;
                const auto& gpu = handheld::timing;
                const auto row = fmt::format(
                    "ROW,{:.1f},{},{},{:.0f},{:.1f},{},{},{},"
                    "{:.1f},{:.1f},{:.1f},{:.1f},{},{},{:.2f},"
                    "{:.1f},{:.1f},{:.1f},{},{},{:.2f},{},{},"
                    "{:.2f},{:.2f},{:.1f},{:.1f},{},{},{},{},{},{},{}\n",
                    tSec, isPoor ? 1 : 0, s_poorTrips,
                    targetMbps, video.current_video_mbps,
                    s_haveRtt ? static_cast<int>(s_rtt) : -1,
                    s_haveRtt ? static_cast<int>(s_rttVar) : -1,
                    s_haveLink ? (s_isWifi ? static_cast<int>(s_bars) : 9) : -1,
                    video.current_host_fps, video.current_received_fps,
                    video.current_decoded_fps, render.rendered_fps,
                    video.network_dropped_frames, s_dropsPerSec, dropPct,
                    netMs, netMaxMs, decQMs, pendQ, maxFrmKB,
                    video.current_decoding_time, handheld::nvdecClockMHz, decErrs,
                    gpu.mean, gpu.p95,
                    video.current_queue_wait_ms, video.current_client_pipeline_ms,
                    holder.getFrameQueueSize(),
                    holder.getFrameQueueOverflowDropStat(),
                    holder.getFakeFrameStat(),
                    holder.getFrameDropStat(),
                    s_rcvBufKB, handheld::streamPacketSize,
                    s_isAppMode ? "App" : "Apl");
                handheld::telemetry.logRow(row);
            }
        }

        if (handheld::hud && !draw_stats) {
            const auto& gpu = handheld::timing;
            std::string fxTags;
            if (Settings::instance().rcas() && Settings::instance().rcas_strength() > 0.0f) {
                fxTags += fmt::format(" +RCAS{:.0f}", Settings::instance().rcas_strength() * 100.0f);
            }
            const auto& pSnap = handheld::pacing.lastSnap;
            const auto text = fmt::format(
                "{}{}{}   {:.0f} fps   {:.1f} Mbps\n"
                "GPU full   {}{}\n"
                "Decode {:.1f} (p95 {:.1f} max {:.1f})   Q {:.1f}   Cli {:.1f} ms\n"
                "Pacing dt {:.1f} / p95 {:.1f} / max {:.1f} ms   Hitch {} ({})",
                handheld::active
                    ? (handheld::is1440p
                        ? (handheld::tiled444 ? "4:4:4 RGB" : "Lin-L3 2x")
                        : "Lin-L3 1080p")
                    : "Bilinear",
                handheld::is10Bit ? (handheld::isPQ ? " 10b-PQ" : " 10b") : " 8b",
                fxTags,
                render.rendered_fps, video.current_video_mbps,
                gpu.count ? fmt::format("{:.2f} avg   {:.2f} p95 ms", gpu.mean, gpu.p95)
                          : std::string("waiting"),
                handheld::nvdecClockMHz ? fmt::format("   NVDEC {}M", handheld::nvdecClockMHz)
                                        : std::string(""),
                video.current_decoding_time, pSnap.decP95, pSnap.decMax,
                video.current_queue_wait_ms, video.current_client_pipeline_ms,
                pSnap.dtP50, pSnap.dtP95, pSnap.dtMax,
                pSnap.hitches22Sec, pSnap.hitchesTotal);
            nvgSave(vg);
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x+14, y+14, 620, 114, 10);
            nvgFillColor(vg, nvgRGBA(9,17,28,220));
            nvgFill(vg);
            nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
            nvgFontSize(vg, 18);
            nvgTextLineHeight(vg, 1.2f);
            nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
            nvgFillColor(vg, nvgRGB(219,247,239));
            nvgTextBox(vg, x+28, y+24, 557, text.c_str(), nullptr);
            nvgRestore(vg);
        }

        if (handheld::netDebug && !draw_stats) {
            const std::string linkStr = s_haveLink
                ? (s_isWifi ? fmt::format("Wi-Fi {}/3", s_bars) : std::string("Eth"))
                : std::string("Link ?");
            const std::string rttStr = s_haveRtt
                ? fmt::format("RTT {}+/-{}ms", s_rtt, s_rttVar)
                : std::string("RTT ?");

            int batchActive = 0;
            uint64_t batchCalls = 0, batchPkts = 0;
            LiGetSwitchBatchStats(&batchActive, &batchCalls, &batchPkts);
            static uint64_t s_prevBatchCalls = 0, s_prevBatchPkts = 0;
            static float s_batchAvg = 0.0f;
            if (batchActive && batchCalls >= s_prevBatchCalls + 16) {
                const uint64_t dc = batchCalls - s_prevBatchCalls;
                const uint64_t dp = batchPkts >= s_prevBatchPkts ? (batchPkts - s_prevBatchPkts) : 0;
                s_batchAvg = static_cast<float>(dp) / static_cast<float>(dc);
                s_prevBatchCalls = batchCalls;
                s_prevBatchPkts = batchPkts;
            } else if (batchActive && s_prevBatchCalls == 0 && batchCalls > 0) {
                s_batchAvg = static_cast<float>(batchPkts) / static_cast<float>(batchCalls);
                s_prevBatchCalls = batchCalls;
                s_prevBatchPkts = batchPkts;
            } else if (!batchActive) {
                s_prevBatchCalls = 0;
                s_prevBatchPkts = 0;
                s_batchAvg = 0.0f;
            }
            const std::string batchStr = batchActive
                ? fmt::format("Batch {:.1f}x", s_batchAvg)
                : std::string("Batch OFF");

            const auto netText = fmt::format(
                "NET {} (poor:{})   {}   {}\n"
                "Rate {:.1f}/{:.0f}M   Rx {:.1f} / Host {:.1f} fps\n"
                "Drops {} ({:.2f}%, +{}/s)   Net {:.1f}  DecQ {:.1f} ms\n"
                "RcvBuf {}KB({})   Pkt {}B   {}   PendQ {}\n"
                "Q {}   Ovfl {}   Undr {}   Skip {}   DecErr {}",
                isPoor ? "POOR" : "OK", s_poorTrips, rttStr, linkStr,
                video.current_video_mbps, targetMbps,
                video.current_received_fps, video.current_host_fps,
                video.network_dropped_frames, dropPct, s_dropsPerSec,
                netMs, decQMs,
                s_rcvBufKB, s_isAppMode ? "App" : "Apl",
                handheld::streamPacketSize, batchStr, pendQ,
                holder.getFrameQueueSize(),
                holder.getFrameQueueOverflowDropStat(),
                holder.getFakeFrameStat(),
                holder.getFrameDropStat(),
                decErrs);

            const float boxW = 545.0f;
            const float boxH = 136.0f;
            const float boxX = x + width - boxW - 14.0f;
            const float boxY = y + 14.0f;
            nvgSave(vg);
            nvgBeginPath(vg);
            nvgRoundedRect(vg, boxX, boxY, boxW, boxH, 10);
            nvgFillColor(vg, isPoor ? nvgRGBA(72, 16, 16, 232) : nvgRGBA(9, 17, 28, 220));
            nvgFill(vg);
            nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
            nvgFontSize(vg, 18);
            nvgTextLineHeight(vg, 1.2f);
            nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
            nvgFillColor(vg, isPoor ? nvgRGB(255, 220, 210) : nvgRGB(219, 247, 239));
            nvgTextBox(vg, boxX + 14.0f, boxY + 10.0f, boxW - 28.0f, netText.c_str(), nullptr);
            nvgRestore(vg);
        }
    }
#endif
    if (draw_stats) {
        auto stats = session->session_stats();

        auto statistics = fmt::format(
                    "Estimated host PC frame rate: {:.{}f} FPS\n"
                        "Incoming frame rate from network: {:.{}f} FPS\n"
                        "Decoding frame rate: {:.{}f} FPS\n"
                        "Rendering frame rate: {:.{}f} FPS\n",
                    stats->video_decode_stats.current_host_fps, 2,
                    stats->video_decode_stats.current_received_fps, 2,
                    stats->video_decode_stats.current_decoded_fps, 2,
                    stats->video_render_stats.rendered_fps, 2);

        statistics += fmt::format("Frames dropped by your network connection: {}\n"
                                  "Average receive time: {:.{}f} | {:.{}f} ms\n"
                                  "Average decode time: {:.{}f} | {:.{}f} ms\n"
                                  "Average decoder delay: {:.{}f} | {:.{}f} ms\n"
                                  "Average rendering time: {:.{}f} ms\n",
                                  stats->video_decode_stats.network_dropped_frames,
                                  stats->video_decode_stats.current_receive_time, 2,
                                  stats->video_decode_stats.session_receive_time, 2,
                                  stats->video_decode_stats.current_decoding_time, 2,
                                  stats->video_decode_stats.session_decoding_time, 2,
                                  stats->video_decode_stats.current_decoder_delay, 2,
                                  stats->video_decode_stats.session_decoder_delay, 2,
                                  stats->video_render_stats.rendering_time, 2);

        if (stats->video_render_stats.gpu_timed_frames > 0) {
            statistics += fmt::format("Average GPU render time: {:.{}f} ms\n",
                                      stats->video_render_stats.gpu_rendering_time, 2);
        }

        if (stats->video_render_stats.post_processed_frames > 0) {
            statistics += fmt::format(
                "Average post-processing pass time: {:.{}f} ms (D:{:.{}f} | U:{:.{}f} | S:{:.{}f})\n",
                /* "Post-processed frames: {} / {}\n", */
                stats->video_render_stats.post_processing_time, 2,
                stats->video_render_stats.dithering_time, 2,
                stats->video_render_stats.upscaling_time, 2,
                stats->video_render_stats.sharpening_time, 2
                /*stats->video_render_stats.post_processed_frames, */
                /*stats->video_render_stats.rendered_frames*/);
        }

        statistics += fmt::format("Frames queue underflows | skipped: {} | {}\n"
                                  "Queue empty | startup holds: {} | {}\n"
                                  "Queue overflow | paced skips: {} | {}\n"
                                  "Scheduled frame holds: {}\n"
                                  "Frames presented by local clock: {}\n"
                                  "Playout resyncs | estimated source: {} | {:.2f} FPS\n"
                                  "Max pushes between draws: {}\n"
                                  "Frames queue depth | target | capacity: {} | {} | {}",
                                  AVFrameHolder::instance().getFakeFrameStat(),
                                  AVFrameHolder::instance().getFrameDropStat(),
                                  AVFrameHolder::instance().getFrameQueueEmptyStat(),
                                  AVFrameHolder::instance().getFrameQueueRebufferHoldStat(),
                                  AVFrameHolder::instance().getFrameQueueOverflowDropStat(),
                                  AVFrameHolder::instance().getFrameQueuePacingSkipStat(),
                                  AVFrameHolder::instance().getFrameQueueScheduledHoldStat(),
                                  AVFrameHolder::instance().getFrameQueueLocalClockPacedFrameStat(),
                                  AVFrameHolder::instance().getFrameQueuePlayoutResyncStat(),
                                  AVFrameHolder::instance().getFrameQueueEstimatedSourceFps(),
                                  AVFrameHolder::instance().getFrameQueueMaxPushBurstStat(),
                                  AVFrameHolder::instance().getFrameQueueSize(),
                                  AVFrameHolder::instance().getFrameQueueTargetDepth(),
                                  AVFrameHolder::instance().getFrameQueueCapacity());
#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
        {
            const auto& pSnap = handheld::pacing.lastSnap;
            const auto& gpu = handheld::timing;
            statistics += fmt::format(
                "\nPacing dt p50/p95/p99/max: {:.1f} / {:.1f} / {:.1f} / {:.1f} ms\n"
                "Hitches >22ms (1s | total): {} | {}  (JIT wait/miss: {}/{})\n"
                "GPU full avg/p95: {:.2f} / {:.2f} ms | Dec p95/max: {:.1f} / {:.1f} ms | NVDEC {} MHz",
                pSnap.dtP50, pSnap.dtP95, pSnap.dtP99, pSnap.dtMax,
                pSnap.hitches22Sec, pSnap.hitchesTotal,
                pSnap.llWaitsSec, pSnap.llMissesSec,
                gpu.mean, gpu.p95, pSnap.decP95, pSnap.decMax,
                handheld::nvdecClockMHz);
        }
#endif

        nvgFontFaceId(vg, Application::getFont(FONT_REGULAR));
        nvgFontSize(vg, 20);
        const auto origin = artemis::ui::stats_overlay_origin(
            static_cast<artemis::ui::StatsCorner>(
                Settings::instance().get_debug_stats_corner()),
            width, height);
        int align = 0;
        align |= origin.alignRight ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT;
        align |= origin.alignBottom ? NVG_ALIGN_BOTTOM : NVG_ALIGN_TOP;
        nvgTextAlign(vg, align);

        const float boxWidth = width - 40;
        nvgFontBlur(vg, 1);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, 255));
        nvgTextBox(vg, origin.alignRight ? origin.x - boxWidth : origin.x,
                   origin.y, boxWidth, statistics.c_str(), nullptr);

        nvgFontBlur(vg, 0);
        nvgFillColor(vg, nvgRGBA(0, 255, 0, 255));
        nvgTextBox(vg, origin.alignRight ? origin.x - boxWidth : origin.x,
                   origin.y, boxWidth, statistics.c_str(), nullptr);
    }

    Box::draw(vg, x, y, width, height, style, ctx);
}

void StreamingView::addKeyboard() {
    if (keyboard)
        return;

    keyboard = new KeyboardView(false);
    keyboardHolder->addView(keyboard);
}

void StreamingView::removeKeyboard() {
    if (!keyboard)
        return;

    keyboard->removeFromSuperView();
    keyboard = nullptr;
    Application::giveFocus(this);
}

void StreamingView::clearControllerRumble() {
    MoonlightInputManager::instance().stopAllRumble();
}

void StreamingView::onWindowFocusChanged(bool focused) {
#if !ARTEMIS_END_STREAM_ON_FOCUS_LOSS
    (void)focused;
    return;
#else
    if (focused || terminated)
        return;

    // Sleep or HOME took focus. End the stream on the next draw() rather than
    // calling terminate() inside the event iteration.
    Logger::info("StreamingView: window focus lost, will end the stream");
    MoonlightInputManager::instance().setInputEnabled(false);
    MoonlightInputManager::instance().dropInput();
    pendingSuspendTerminate = true;
#endif
}

void StreamingView::restoreGlobalSettingsIfNeeded() {
    if (!appliedProfileToRuntime)
        return;
    appliedProfileToRuntime = false;
    restoreGlobalSettingsFiles();
    Settings::instance().load();
    brls::Application::setSwapABInputKeys(Settings::instance().swap_ui_ab());
    brls::Application::setSwapXYInputKeys(Settings::instance().swap_ui_xy());
    artemis::stream::AdvancedStreamOptionsStore::instance().reload();
    artemis::video::VideoScaleStore::instance().reload();
    artemis::streaming::StreamProfileStore::instance().reload();
    artemis::input::InputSettingsStore::instance().reload();
    artemis::input::SwitchMotionPolicyStore::instance().reload();
    artemis::video::ZoomPanStore::instance().reload();
}

void StreamingView::releaseInputBlock() {
    if (!blocked)
        return;
    blocked = false;
    Application::unblockInputs();
}

void StreamingView::terminate(bool terminateApp) {
    if (terminated)
        return;
    terminated = true;
    pendingTeardownTerminateApp = terminateApp;

    // Host deleted/closed the app: drop the stream input grab immediately so
    // the Applications list is not left with a stuck blockInputs token.
    MoonlightInputManager::instance().setInputEnabled(false);
    MoonlightInputManager::instance().dropInput();
    MoonlightInputManager::instance().stopFastPollThread();
    releaseInputBlock();
    clearControllerRumble();
#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
    handheld::applyNvdecBoost(false);
    handheld::telemetry.stop();
    Application::setSwapInterval(1);
#endif
    if (loader)
        loader->setHidden(true);

    // Do not LiStopConnection / dismiss during this draw() — destroying deko3d
    // mid-frame is the Switch orange-screen crash.
    ASYNC_RETAIN
    delay(1, [ASYNC_TOKEN] {
        ASYNC_RELEASE
        finishTeardown();
    });
}

void StreamingView::finishTeardown() {
    if (teardownStarted)
        return;
    teardownStarted = true;

    if (session)
        session->stop(pendingTeardownTerminateApp,
                      /*sync_host_quit=*/pendingTeardownTerminateApp);
    restoreGlobalSettingsIfNeeded();
    releaseInputBlock();

    Activity* streamActivity = this->getParentActivity();
    auto stack = Application::getActivitiesStack();
    const bool streamIsTop =
        !stack.empty() && stack.back() == streamActivity;

    // View::dismiss → AppletFrame::popContentView → popActivity always pops
    // the top activity. When overlays sit above the stream, the first dismiss
    // clears one overlay; keep clearing until the stream is top, then exit.
    if (streamIsTop) {
        this->dismiss();
        return;
    }

    this->dismiss([this, streamActivity] {
        auto stack = Application::getActivitiesStack();
        while (stack.size() > 1 && stack.back() != streamActivity) {
            Application::popActivity(TransitionAnimation::NONE);
            stack = Application::getActivitiesStack();
        }
        if (!stack.empty() && stack.back() == streamActivity)
            this->dismiss();
    });
}

void StreamingView::applyVirtualDisplay(
    const artemis::apollo::ApolloHostOptions& requested) {
    const auto server = GameStreamClient::instance().server_data(host);
    const auto options = artemis::apollo::validateApolloHostOptions(requested);
    if (!server.supportsExtendedLaunchOptions()) {
        showError("artemis/overlay/virtual_display_host_only"_i18n);
        return;
    }
    if (options.target != artemis::apollo::VirtualDisplayTarget::Off &&
        (!server.virtualDisplayCapable ||
         !server.virtualDisplayDriverReady)) {
        showError(!server.virtualDisplayCapable
                      ? "artemis/overlay/virtual_display_unsupported"_i18n
                      : "artemis/overlay/virtual_display_driver_not_ready"_i18n);
        return;
    }

    const std::string hostKey =
        artemis::streaming::host_profile_key(host, server.mac);
    auto& store = artemis::apollo::ApolloHostOptionsStore::instance();
    const auto previous = store.get(hostKey);

    int profileWidth = Application::windowWidth;
    int profileHeight = Application::windowHeight;
    auto& profileStore =
        artemis::streaming::StreamConfigProfileStore::instance();
    const auto selectedProfileId = profileStore.selectedForHost(hostKey);
    if (auto named = profileStore.get(selectedProfileId);
        named && named->resolutionHeight > 0) {
        profileWidth = named->resolutionWidth();
        profileHeight = named->resolutionHeight;
    } else {
        const auto custom =
            artemis::streaming::StreamProfileStore::instance().get();
        if (custom.customResolutionEnabled) {
            profileWidth = custom.width;
            profileHeight = custom.height;
        } else if (Settings::instance().resolution() > 0) {
            profileHeight = Settings::instance().resolution();
            profileWidth = artemis::streaming::streamWidthFromHeight(
                profileHeight, Settings::instance().aspect_ratio());
        }
    }

    const auto makeLaunch = [this, profileWidth, profileHeight](
                                const auto& value) {
        const auto resolved = artemis::apollo::resolveVirtualDisplay(
            value, profileWidth, profileHeight);
        APOLLO_LAUNCH_OPTIONS launch;
        launch.virtualDisplay = resolved.enabled && !app.input_only;
        launch.appUuid = app.app_uuid;
        launch.width = resolved.width;
        launch.height = resolved.height;
        launch.refreshRate = resolved.refreshRate;
        launch.scaleFactor = value.scaleFactor;
        return launch;
    };

    MoonlightInputManager::instance().dropInput();
    loader->setHidden(false);
    ASYNC_RETAIN
    session->restartWithApolloOptions(
        makeLaunch(options),
        [ASYNC_TOKEN, options, previous, hostKey, makeLaunch](
            GSResult<bool> result) mutable {
            ASYNC_RELEASE
            if (result.isSuccess()) {
                artemis::apollo::ApolloHostOptionsStore::instance().set(
                    hostKey, options);
                loader->setHidden(true);
                auto* dialog = new Dialog(
                    "artemis/overlay/virtual_display_applied"_i18n);
                dialog->addButton("common/close"_i18n, [] {});
                dialog->open();
                return;
            }

            const std::string applyError = result.error();
            session->restartWithApolloOptions(
                makeLaunch(previous),
                [this, applyError](GSResult<bool> rollback) {
                    loader->setHidden(true);
                    if (rollback.isSuccess()) {
                        showError(
                            "artemis/overlay/virtual_display_rollback"_i18n +
                            "\n\n" + applyError);
                    } else {
                        showError(
                            "artemis/overlay/virtual_display_rollback_failed"_i18n +
                            "\n\n" + applyError + "\n" + rollback.error(),
                            [this] { terminate(false); });
                    }
                });
        });
}

void StreamingView::handleInput() {
    if (!this->focused) {
        MoonlightInputManager::instance().dropInput();
        return;
    }

    if (keyboard) {
        static KeyboardState oldKeyboardState;
        KeyboardState keyboardState = keyboard->getKeyboardState();

        for (int i = 0; i < _VK_KEY_MAX; i++) {
            if (keyboardState.keys[i] != oldKeyboardState.keys[i]) {
                oldKeyboardState.keys[i] = keyboardState.keys[i];
                LiSendKeyboardEvent(
                    keyboard->getKeyCode((KeyboardKeys)i),
                    keyboardState.keys[i] ? KEY_ACTION_DOWN : KEY_ACTION_UP, 0);
            }
        }

        // Drop input if keyboard overlay presented
//        MoonlightInputManager::instance().dropInput();
    }
//    else {
    MoonlightInputManager::instance().handleInput(keyboard != nullptr);
//    }

    if (!Application::currentTouchState.empty()) {
        setBottomBarStatus("2");

        if (bottombarDelayTask != -1)
            cancelDelay(bottombarDelayTask);

        ASYNC_RETAIN
        bottombarDelayTask = delay(3000, [ASYNC_TOKEN]() {
            ASYNC_RELEASE
            setBottomBarStatus("1");
            bottombarDelayTask = -1;
        });
    }
}

void StreamingView::handleOverlayCombo() {
    if (!this->focused)
        return;

    KeyComboOptions options = Settings::instance().overlay_options();

    static ControllerState controller;
    Application::getPlatform()->getInputManager()->updateUnifiedControllerState(
        &controller);

    static std::chrono::high_resolution_clock::time_point clock_counter;
    static bool buttonState = false;
    static bool used = false;

    auto duration = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::high_resolution_clock::now() - clock_counter);

    bool buttonsPressed = true;
    for (auto button : options.buttons) {
        buttonsPressed &= controller.buttons[button];
    }

    if (!buttonState && buttonsPressed) {
        buttonState = true;
        clock_counter = std::chrono::high_resolution_clock::now();
    } else if (buttonState && !buttonsPressed) {
        buttonState = false;
        used = false;
    } else if (buttonState && duration.count() >= options.holdTime && !used) {
        used = true;

        auto overlay = new IngameOverlay(this);
        Application::pushActivity(new Activity(overlay));
    }

#ifdef PLATFORM_SWITCH
    static bool oldSystemButtonOverlayPressed = false;
    bool systemButtonOverlayPressed = false;
    if (Settings::instance().get_overlay_system_button() == ButtonOverrideType::HOME)
        systemButtonOverlayPressed |= ((SwitchInputManager*) Application::getPlatform()->getInputManager())->isHomeButtonPressed();

    if (Settings::instance().get_overlay_system_button() == ButtonOverrideType::SCREENSHOT)
        systemButtonOverlayPressed |= ((SwitchInputManager*) Application::getPlatform()->getInputManager())->isScreenshotButtonPressed();

    if (oldSystemButtonOverlayPressed != systemButtonOverlayPressed) {
        oldSystemButtonOverlayPressed = systemButtonOverlayPressed;
        if (systemButtonOverlayPressed) {
            auto overlay = new IngameOverlay(this);
            Application::pushActivity(new Activity(overlay));
        }
    }
#endif
}

void StreamingView::handleMouseInputCombo() {
    if (!this->focused)
        return;

    KeyComboOptions options = Settings::instance().mouse_input_options();
    if (options.buttons.empty())
        return;

    static ControllerState controller;
    Application::getPlatform()->getInputManager()->updateUnifiedControllerState(
        &controller);

    static std::chrono::high_resolution_clock::time_point clock_counter;
    static bool buttonState = false;
    static bool used = false;

    auto duration = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::high_resolution_clock::now() - clock_counter);

    bool buttonsPressed = true;
    for (auto button : options.buttons) {
        buttonsPressed &= controller.buttons[button];
    }

    if (!buttonState && buttonsPressed) {
        buttonState = true;
        clock_counter = std::chrono::high_resolution_clock::now();
    } else if (buttonState && !buttonsPressed) {
        buttonState = false;
        used = false;
    } else if (buttonState && duration.count() >= options.holdTime && !used) {
        used = true;

        auto overlay = new StreamingInputOverlay(this);
        Application::pushActivity(new Activity(overlay));
    }
}

void StreamingView::onLayout() {
    Box::onLayout();
    if (loader)
        loader->layout();

    if (keyboardHolder) {
        keyboardHolder->setWidth(getWidth());
        keyboardHolder->setHeight(getHeight());
    }
}

StreamingView::~StreamingView() {
#ifdef PLATFORM_TVOS
    updatePreferredDisplayMode(false);
#endif
    
    Application::getPlatform()->disableScreenDimming(false);
    Application::getPlatform()
        ->getInputManager()
        ->getKeyboardKeyStateChanged()
        ->unsubscribe(keysSubscription);
#if ARTEMIS_END_STREAM_ON_FOCUS_LOSS
    Application::getWindowFocusChangedEvent()->unsubscribe(
        windowFocusSubscription);
#endif
    Application::getWindowShouldCloseEvent()->unsubscribe(
        windowShouldCloseSubscription);
    releaseInputBlock();
    // Covers the destroy paths that never run terminate(), so motors do not
    // keep buzzing after the stream is gone.
    MoonlightInputManager::instance().stopFastPollThread();
    clearControllerRumble();
#if defined(PLATFORM_SWITCH) && defined(BOREALIS_USE_DEKO3D)
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
    handheld::applyNvdecBoost(false);
    handheld::telemetry.stop();
    handheld::pacingLogger.stop();
#endif
    restoreGlobalSettingsIfNeeded();
    if (session) {
        // Prefer pending teardown choice; otherwise force host cancel on
        // unexpected destroy (Application::clear during exit).
        const bool terminateHost =
            teardownStarted
                ? pendingTeardownTerminateApp
                : artemis::streaming::shouldTerminateHostOnApplicationExit();
        session->stop(terminateHost, /*sync_host_quit=*/terminateHost);
        delete session;
        session = nullptr;
    }
    artemis::streaming::markStreamUiClosed();
}
