#pragma once
#ifdef __SWITCH__

#include "IAudioRenderer.hpp"
#include <atomic>
#include <cstddef>
#include <opus/opus_multistream.h>
#include <switch.h>

class AudrenAudioRenderer : public IAudioRenderer {
  public:
    AudrenAudioRenderer();
    ~AudrenAudioRenderer() override { cleanup(); }

    int init(int audio_configuration,
             const POPUS_MULTISTREAM_CONFIGURATION opus_config, void* context,
             int ar_flags) override;
    void stop() override;
    void cleanup() override;
    void decode_and_play_sample(char* sample_data, int sample_length) override;
    int capabilities() override;

  private:
    static constexpr int kBufferCount = 8;

    ssize_t free_wavebuf_index();
    void write_frames(const s16* pcm, int frame_count);

    OpusMSDecoder* m_decoder = nullptr;
    s16* m_decoded_buffer = nullptr;
    s16* m_downmix_buffer = nullptr;
    void* mempool_ptr = nullptr;
    size_t m_mempool_size = 0;

    AudioDriver m_driver{};
    AudioDriverWaveBuf m_wavebufs[kBufferCount]{};
    Mutex m_update_lock{};

    std::atomic<bool> m_stopping{false};
    bool m_inited_audren = false;
    bool m_inited_driver = false;
    bool m_voice_paused = true;
    int m_mempool_id = -1;
    int m_next_wavebuf = 0;

    int m_channel_count = 0;
    int m_sink_channel_count = 2;
    int m_sample_rate = 0;
    int m_opus_frame_samples = AUDREN_SAMPLES_PER_FRAME_48KHZ;
    int m_decode_buffer_frames = AUDREN_SAMPLES_PER_FRAME_48KHZ;
    int m_wavebuf_capacity_frames = 0;
    size_t m_wavebuf_stride_bytes = 0;
    int m_preroll_frames = 0;
    int m_max_queued_frames = 0;

    u32 m_submitted_frames = 0;
};

#endif // __SWITCH__
