#ifdef __SWITCH__

#include "AudrenAudioRenderer.hpp"
#include <Limelight.h>
#include <Settings.hpp>
#include <algorithm>
#include <borealis.hpp>
#include <climits>
#include <cmath>
#include <cstdint>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr int kSinkChannelCount = 2;
constexpr uint8_t kSinkChannels[kSinkChannelCount] = {0, 1};

// Target ~15-20 ms steady-state latency (3 x 5 ms Opus/audren frames preroll +
// 0-5 ms DSP tick alignment) while absorbing 5 GHz Wi-Fi jitter cleanly.
constexpr int kPrerollMs = 15;
constexpr int kMaxPendingAudioMs = 25;
constexpr int kMaxQueuedMs = 35;
constexpr int kMinDecodeBufferFrames = 960; // Up to 20 ms @ 48 kHz

constexpr size_t alignUp(size_t value, size_t alignment) {
    return (value + (alignment - 1)) & ~(alignment - 1);
}

inline s16 clampSample(float value) {
    const long rounded = std::lround(value);
    if (rounded > SHRT_MAX) {
        return SHRT_MAX;
    }
    if (rounded < SHRT_MIN) {
        return SHRT_MIN;
    }
    return static_cast<s16>(rounded);
}

void applyVolume(s16* buffer, size_t sampleCount, int volume) {
    if (volume <= 0) {
        memset(buffer, 0, sampleCount * sizeof(s16));
        return;
    }
    if (volume == 100) {
        return;
    }
    for (size_t i = 0; i < sampleCount; i++) {
        const int scaled = (static_cast<int>(buffer[i]) * volume) / 100;
        buffer[i] = static_cast<s16>(
            std::min<int>(SHRT_MAX, std::max<int>(SHRT_MIN, scaled)));
    }
}

// Convert decoded PCM (1ch mono, 4ch quad, 6ch 5.1, or 8ch 7.1) to interleaved
// stereo for Switch's 2-channel MainAudioOut sink.
// Moonlight channel order: FL, FR, C, LFE, BL, BR[, SL, SR].
void convertToStereo(const s16* input, s16* output, int frames,
                     int channelCount) {
    constexpr float kCenterGain = 0.70710678f;
    constexpr float kSurroundGain = 0.70710678f;

    if (channelCount == 1) {
        for (int i = 0; i < frames; i++) {
            const s16 s = input[i];
            output[i * 2] = s;
            output[i * 2 + 1] = s;
        }
        return;
    }

    if (channelCount >= 8) {
        for (int i = 0; i < frames; i++) {
            const s16* frame = input + static_cast<size_t>(i) * channelCount;
            const float left = frame[0] + kCenterGain * frame[2] +
                               kSurroundGain * (frame[4] + frame[6]);
            const float right = frame[1] + kCenterGain * frame[2] +
                                kSurroundGain * (frame[5] + frame[7]);
            output[i * 2] = clampSample(left);
            output[i * 2 + 1] = clampSample(right);
        }
        return;
    }

    if (channelCount >= 6) {
        for (int i = 0; i < frames; i++) {
            const s16* frame = input + static_cast<size_t>(i) * channelCount;
            const float left =
                frame[0] + kCenterGain * frame[2] + kSurroundGain * frame[4];
            const float right =
                frame[1] + kCenterGain * frame[2] + kSurroundGain * frame[5];
            output[i * 2] = clampSample(left);
            output[i * 2 + 1] = clampSample(right);
        }
        return;
    }

    if (channelCount >= 4) {
        for (int i = 0; i < frames; i++) {
            const s16* frame = input + static_cast<size_t>(i) * channelCount;
            const float left = frame[0] + kSurroundGain * frame[2];
            const float right = frame[1] + kSurroundGain * frame[3];
            output[i * 2] = clampSample(left);
            output[i * 2 + 1] = clampSample(right);
        }
        return;
    }

    for (int i = 0; i < frames; i++) {
        const s16* frame = input + static_cast<size_t>(i) * channelCount;
        output[i * 2] = frame[0];
        output[i * 2 + 1] = frame[1];
    }
}

const AudioRendererConfig kArConfig = {
    .output_rate = AudioRendererOutputRate_48kHz,
    .num_voices = 4,
    .num_effects = 0,
    .num_sinks = 1,
    .num_mix_objs = 1,
    .num_mix_buffers = kSinkChannelCount,
};

} // namespace

AudrenAudioRenderer::AudrenAudioRenderer() {
    mutexInit(&m_update_lock);
}

int AudrenAudioRenderer::init(int audio_configuration,
                              const POPUS_MULTISTREAM_CONFIGURATION opus_config,
                              void* context, int ar_flags) {
    (void)audio_configuration;
    (void)context;
    (void)ar_flags;

    cleanup();

    if (!opus_config || opus_config->channelCount <= 0 ||
        opus_config->sampleRate <= 0) {
        brls::Logger::error("Audren: Invalid Opus configuration");
        return -1;
    }

    m_stopping.store(false, std::memory_order_release);

    m_channel_count = opus_config->channelCount;
    m_sink_channel_count = kSinkChannelCount;
    m_sample_rate = opus_config->sampleRate;
    m_opus_frame_samples = (opus_config->samplesPerFrame > 0)
                               ? opus_config->samplesPerFrame
                               : AUDREN_SAMPLES_PER_FRAME_48KHZ;
    m_decode_buffer_frames =
        std::max(m_opus_frame_samples, kMinDecodeBufferFrames);

    // Align each wavebuf slot to AUDREN_BUFFER_ALIGNMENT (64-byte cache line)
    // so armDCacheFlush on one slot never touches an adjacent slot's cache line.
    const size_t bytes_per_sink_frame =
        static_cast<size_t>(m_sink_channel_count) * sizeof(s16);
    const size_t frames_per_cache_line =
        AUDREN_BUFFER_ALIGNMENT / bytes_per_sink_frame;
    m_wavebuf_capacity_frames = static_cast<int>(alignUp(
        static_cast<size_t>(m_decode_buffer_frames), frames_per_cache_line));
    m_wavebuf_stride_bytes =
        static_cast<size_t>(m_wavebuf_capacity_frames) * bytes_per_sink_frame;

    m_preroll_frames =
        std::max(m_opus_frame_samples, (m_sample_rate * kPrerollMs) / 1000);
    m_max_queued_frames =
        std::max(m_preroll_frames + m_opus_frame_samples * 2,
                 (m_sample_rate * kMaxQueuedMs) / 1000);

    m_mempool_size = alignUp(m_wavebuf_stride_bytes * kBufferCount,
                             AUDREN_MEMPOOL_ALIGNMENT);

    brls::Logger::info(
        "Audren: Init channels={} (sink={}), rate={} Hz, opusFrame={} samples, "
        "preroll={} samples (~{} ms), maxQueue={} samples (~{} ms), "
        "ring={} slots, mempool={} bytes",
        m_channel_count, m_sink_channel_count, m_sample_rate,
        m_opus_frame_samples, m_preroll_frames, kPrerollMs, m_max_queued_frames,
        kMaxQueuedMs, kBufferCount, m_mempool_size);

    m_decoded_buffer = static_cast<s16*>(malloc(
        static_cast<size_t>(m_decode_buffer_frames) * m_channel_count *
        sizeof(s16)));
    m_downmix_buffer = static_cast<s16*>(malloc(
        static_cast<size_t>(m_decode_buffer_frames) * m_sink_channel_count *
        sizeof(s16)));
    if (!m_decoded_buffer || !m_downmix_buffer) {
        brls::Logger::error("Audren: PCM decode buffer alloc failed");
        cleanup();
        return -1;
    }

    int opus_error = OPUS_OK;
    m_decoder = opus_multistream_decoder_create(
        opus_config->sampleRate, opus_config->channelCount,
        opus_config->streams, opus_config->coupledStreams, opus_config->mapping,
        &opus_error);
    if (!m_decoder || opus_error != OPUS_OK) {
        brls::Logger::error("Audren: opus_multistream_decoder_create failed: {}",
                            opus_error);
        cleanup();
        return -1;
    }

    memset(&m_driver, 0, sizeof(m_driver));
    memset(m_wavebufs, 0, sizeof(m_wavebufs));
    m_next_wavebuf = 0;
    m_submitted_frames = 0;
    m_voice_paused = true;
    m_mempool_id = -1;

    mempool_ptr = memalign(AUDREN_MEMPOOL_ALIGNMENT, m_mempool_size);
    if (!mempool_ptr) {
        brls::Logger::error("Audren: mempool alloc failed ({} bytes)",
                            m_mempool_size);
        cleanup();
        return -1;
    }
    memset(mempool_ptr, 0, m_mempool_size);
    armDCacheFlush(mempool_ptr, m_mempool_size);

    Result rc = audrenInitialize(&kArConfig);
    if (R_FAILED(rc)) {
        brls::Logger::error("Audren: audrenInitialize failed: 0x{:x}", rc);
        cleanup();
        return -1;
    }
    m_inited_audren = true;

    rc = audrvCreate(&m_driver, &kArConfig, m_sink_channel_count);
    if (R_FAILED(rc)) {
        brls::Logger::error("Audren: audrvCreate failed: 0x{:x}", rc);
        cleanup();
        return -1;
    }
    m_inited_driver = true;

    for (int i = 0; i < kBufferCount; i++) {
        m_wavebufs[i].data_raw = mempool_ptr;
        m_wavebufs[i].size = m_mempool_size;
        m_wavebufs[i].start_sample_offset = i * m_wavebuf_capacity_frames;
        m_wavebufs[i].end_sample_offset = m_wavebufs[i].start_sample_offset;
        m_wavebufs[i].is_looping = false;
    }

    m_mempool_id = audrvMemPoolAdd(&m_driver, mempool_ptr, m_mempool_size);
    if (m_mempool_id < 0 || !audrvMemPoolAttach(&m_driver, m_mempool_id)) {
        brls::Logger::error("Audren: audrvMemPoolAdd/Attach failed");
        cleanup();
        return -1;
    }

    const int sink_id = audrvDeviceSinkAdd(&m_driver, AUDREN_DEFAULT_DEVICE_NAME,
                                           m_sink_channel_count, kSinkChannels);
    if (sink_id < 0) {
        brls::Logger::error("Audren: audrvDeviceSinkAdd failed");
        cleanup();
        return -1;
    }

    rc = audrenStartAudioRenderer();
    if (R_FAILED(rc)) {
        brls::Logger::error("Audren: audrenStartAudioRenderer failed: 0x{:x}",
                            rc);
        cleanup();
        return -1;
    }

    if (!audrvVoiceInit(&m_driver, 0, m_sink_channel_count, PcmFormat_Int16,
                        m_sample_rate)) {
        brls::Logger::error("Audren: audrvVoiceInit failed");
        cleanup();
        return -1;
    }

    audrvVoiceSetDestinationMix(&m_driver, 0, AUDREN_FINAL_MIX_ID);
    audrvVoiceSetVolume(&m_driver, 0, 1.0f);
    audrvVoiceSetPitch(&m_driver, 0, 1.0f);

    for (int i = 0; i < m_sink_channel_count; i++) {
        for (int j = 0; j < m_sink_channel_count; j++) {
            audrvVoiceSetMixFactor(&m_driver, 0, i == j ? 1.0f : 0.0f, i, j);
        }
    }

    // Keep voice paused until kPrerollMs of audio is queued to prevent initial
    // underrun clicks on the first Wi-Fi jitter spike.
    audrvVoiceSetPaused(&m_driver, 0, true);
    m_voice_paused = true;

    rc = audrvUpdate(&m_driver);
    if (R_FAILED(rc)) {
        brls::Logger::warning("Audren: initial audrvUpdate returned 0x{:x}", rc);
    }

    brls::Logger::info("Audren: Init done!");

    return DR_OK;
}

void AudrenAudioRenderer::stop() {
    m_stopping.store(true, std::memory_order_release);

    mutexLock(&m_update_lock);
    if (m_inited_driver) {
        audrvVoiceStop(&m_driver, 0);
        audrvUpdate(&m_driver);
        m_voice_paused = true;
        m_submitted_frames = 0;
    }
    mutexUnlock(&m_update_lock);
}

void AudrenAudioRenderer::cleanup() {
    m_stopping.store(true, std::memory_order_release);

    mutexLock(&m_update_lock);

    const bool had_resources = m_inited_driver || m_inited_audren ||
                               m_decoder || m_decoded_buffer ||
                               m_downmix_buffer || mempool_ptr;
    if (had_resources) {
        brls::Logger::info("Audren: Cleanup...");
    }

    if (m_inited_driver) {
        m_inited_driver = false;
        audrvVoiceStop(&m_driver, 0);
        audrvUpdate(&m_driver);
        if (m_mempool_id >= 0) {
            audrvMemPoolDetach(&m_driver, m_mempool_id);
            audrvUpdate(&m_driver);
            audrvMemPoolRemove(&m_driver, m_mempool_id);
            m_mempool_id = -1;
        }
        audrenStopAudioRenderer();
        audrvClose(&m_driver);
    }

    if (m_inited_audren) {
        m_inited_audren = false;
        audrenExit();
    }

    if (m_decoder) {
        opus_multistream_decoder_destroy(m_decoder);
        m_decoder = nullptr;
    }

    if (m_decoded_buffer) {
        free(m_decoded_buffer);
        m_decoded_buffer = nullptr;
    }

    if (m_downmix_buffer) {
        free(m_downmix_buffer);
        m_downmix_buffer = nullptr;
    }

    if (mempool_ptr) {
        free(mempool_ptr);
        mempool_ptr = nullptr;
    }

    m_mempool_size = 0;
    m_next_wavebuf = 0;
    m_submitted_frames = 0;
    m_voice_paused = true;
    memset(m_wavebufs, 0, sizeof(m_wavebufs));

    if (had_resources) {
        brls::Logger::info("Audren: Cleanup done!");
    }

    mutexUnlock(&m_update_lock);
}

void AudrenAudioRenderer::decode_and_play_sample(char* data, int length) {
    if (m_stopping.load(std::memory_order_acquire)) {
        return;
    }

    if (!m_decoder || !m_decoded_buffer) {
        brls::Logger::error("Audren: Invalid call of decode_and_play_sample");
        return;
    }

    // Moonlight invokes decode_and_play_sample(NULL, 0) on lost packets to
    // trigger Opus Packet Loss Concealment (PLC). For PLC, frame_size must be
    // the exact missing packet duration (240 samples = 5 ms @ 48 kHz).
    const unsigned char* opus_data =
        (data != nullptr && length > 0)
            ? reinterpret_cast<const unsigned char*>(data)
            : nullptr;
    const int opus_len = opus_data ? length : 0;
    const int requested_frames =
        opus_data ? m_decode_buffer_frames : m_opus_frame_samples;

    const int decoded_samples = opus_multistream_decode(
        m_decoder, opus_data, opus_len, m_decoded_buffer, requested_frames, 0);
    if (decoded_samples <= 0) {
        return;
    }

    // Shed stale backlog queued in moonlight-common-c *after* Opus decoding so
    // decoder state remains synchronized without clicks when catching up.
    if (LiGetPendingAudioDuration() > kMaxPendingAudioMs) {
        return;
    }

    s16* playback = m_decoded_buffer;
    if (m_channel_count != m_sink_channel_count) {
        if (!m_downmix_buffer) {
            return;
        }
        convertToStereo(m_decoded_buffer, m_downmix_buffer, decoded_samples,
                        m_channel_count);
        playback = m_downmix_buffer;
    }

    const int volume = Settings::instance().get_volume();
    if (volume != 100) {
        applyVolume(playback,
                    static_cast<size_t>(decoded_samples) * m_sink_channel_count,
                    volume);
    }

    write_frames(playback, decoded_samples);
}

int AudrenAudioRenderer::capabilities() {
#if defined(PLATFORM_SWITCH)
    return 0;
#else
    return CAPABILITY_DIRECT_SUBMIT;
#endif
}

ssize_t AudrenAudioRenderer::free_wavebuf_index() {
    for (int offset = 0; offset < kBufferCount; offset++) {
        const int index = (m_next_wavebuf + offset) % kBufferCount;
        if (m_wavebufs[index].state == AudioDriverWaveBufState_Free ||
            m_wavebufs[index].state == AudioDriverWaveBufState_Done) {
            m_next_wavebuf = (index + 1) % kBufferCount;
            return index;
        }
    }
    return -1;
}

void AudrenAudioRenderer::write_frames(const s16* pcm, int frame_count) {
    if (frame_count <= 0) {
        return;
    }

    mutexLock(&m_update_lock);

    if (!m_inited_driver || m_stopping.load(std::memory_order_acquire)) {
        mutexUnlock(&m_update_lock);
        return;
    }

    // Reclaim completed wavebufs and refresh played_sample_count from DSP.
    audrvUpdate(&m_driver);

    int active_wavebufs = 0;
    int active_frames = 0;
    for (int i = 0; i < kBufferCount; i++) {
        if (m_wavebufs[i].state != AudioDriverWaveBufState_Free &&
            m_wavebufs[i].state != AudioDriverWaveBufState_Done) {
            active_wavebufs++;
            active_frames += m_wavebufs[i].end_sample_offset -
                             m_wavebufs[i].start_sample_offset;
        }
    }

    const u32 played_frames = audrvVoiceGetPlayedSampleCount(&m_driver, 0);

    if (active_wavebufs == 0) {
        // Startup or post-underrun: re-anchor submitted counter to DSP's played
        // counter and pause briefly to rebuild the preroll jitter cushion.
        m_submitted_frames = played_frames;
        if (!m_voice_paused) {
            audrvVoiceSetPaused(&m_driver, 0, true);
            m_voice_paused = true;
        }
    }

    // Wrap-safe 32-bit modular difference in samples-per-channel (frames),
    // clamped >= 0 so unsigned underflow can never occur (stereo or 5.1).
    const s32 raw_delta = static_cast<s32>(m_submitted_frames - played_frames);
    const int queued_frames =
        (active_wavebufs == 0 || raw_delta <= 0) ? 0 : raw_delta;

    // Tight low-latency backlog cap: drop excess frames cleanly instead of
    // blocking on audrenWaitFrame() and backing up moonlight-common-c's queue.
    if (queued_frames >= m_max_queued_frames) {
        mutexUnlock(&m_update_lock);
        return;
    }

    int offset_frames = 0;
    bool submitted_any = false;
    while (offset_frames < frame_count) {
        const ssize_t index = free_wavebuf_index();
        if (index < 0) {
            break;
        }

        const int chunk_frames =
            std::min(frame_count - offset_frames, m_wavebuf_capacity_frames);
        const size_t chunk_bytes = static_cast<size_t>(chunk_frames) *
                                   m_sink_channel_count * sizeof(s16);

        uint8_t* slot_ptr =
            static_cast<uint8_t*>(mempool_ptr) +
            static_cast<size_t>(index) * m_wavebuf_stride_bytes;
        const s16* src_ptr =
            pcm + static_cast<size_t>(offset_frames) * m_sink_channel_count;

        memcpy(slot_ptr, src_ptr, chunk_bytes);
        armDCacheFlush(slot_ptr, alignUp(chunk_bytes, AUDREN_BUFFER_ALIGNMENT));

        AudioDriverWaveBuf& wb = m_wavebufs[index];
        wb.data_raw = mempool_ptr;
        wb.size = m_mempool_size;
        wb.start_sample_offset =
            static_cast<s32>(index * m_wavebuf_capacity_frames);
        wb.end_sample_offset = wb.start_sample_offset + chunk_frames;
        wb.is_looping = false;

        if (!audrvVoiceAddWaveBuf(&m_driver, 0, &wb)) {
            brls::Logger::warning(
                "Audren: audrvVoiceAddWaveBuf failed for slot {}", index);
            break;
        }

        m_submitted_frames += static_cast<u32>(chunk_frames);
        active_frames += chunk_frames;
        offset_frames += chunk_frames;
        submitted_any = true;
    }

    if (submitted_any) {
        if (m_voice_paused && active_frames >= m_preroll_frames) {
            audrvVoiceStart(&m_driver, 0);
            m_voice_paused = false;
        } else if (!m_voice_paused && !audrvVoiceIsPlaying(&m_driver, 0)) {
            audrvVoiceStart(&m_driver, 0);
        }

        audrvUpdate(&m_driver);
    }

    mutexUnlock(&m_update_lock);
}

#endif // __SWITCH__

