// OpenDash audio output: an SDL3 software mixer behind od::port::SoundBackend (game/audio_logic hands it what the
// original handed DirectSound). Reimplemented, not bit-exact:
//  - buffers: one per bank entry with a sample, PCM16 mono resampled (linear) from the entry's playback frequency
//    to the 44.1 kHz mix; looped samples play [0, end) once, then [loopOfs, end) forever (the intro + loop
//    DirectSound buffer pair of FUN_0040a400); Play restarts from 0 like SetCurrentPosition(0) + Play.
//  - volume / pan: the game's DirectSound mapping (FUN_0040a800 / FUN_0040a860): volume 0..127 -> cB
//    (0 = -10000, else v * 3000 / 127 - 3000), pan 0..128 -> cB (p * 10000 / 64 - 10000) as a per-side
//    attenuation (DirectSound panning), gain = 10^(cB / 2000).
//  - streams: MP3 (music slots, voice clips) decoded with dr_mp3 (vendored, public domain / MIT-0) while mixing,
//    looped by seeking to 0 at the end when the slot's loop flag is set (the Xaudio stream of the original
//    restarts the same way); stream volume = the same cB mapping.
//  - language packs (engine/lang): ODXA voice tracks (CD-XA ADPCM, 18.9 / 37.8 kHz) are decoded per sector while
//    mixing, resampled like MP3 streams of another rate; their packs replace snd/ files of the same name.
//  - DualSense haptics (OpenDash, audio/haptics): the sounds hapticFeel marks are also mixed, at their
//    pan, into a second bus: each sound at its own peak (a quiet sample is felt as much as a loud one) and at the
//    game's volume for it before the SFX master (hapticVolume: the volume options do not weaken it). Each side's
//    envelope drives a carrier, a 180 Hz tap for the light sounds, an 80 Hz thump for the heavy ones, over the
//    sounds themselves (their texture); driven and soft-clipped, then sent to the controller's USB audio device as
//    its channels 3 / 4 (the left / right actuators, felt, not heard; 1 / 2, its speaker, stay silent).
//  - the PS1's reverb (OpenDash; the PC port dropped it): the sounds voiceReverb marks and the musics of the PC
//    (streamReverb: their recordings are dry; the disc's play their own) also go through its unit (engine/spu_reverb),
//    whose output is added to the mix.
//  - without an audio device (--shot runs, no device) advance(seconds) runs the mixer silently so stream "playing"
//    states (the message system waits on voice clips) still progress.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "game/audio_logic.hpp"
#include "engine/spu_reverb.hpp"

struct SDL_AudioStream;

namespace od::audio {

class Mixer : public od::port::SoundBackend {
public:
    static constexpr int kRate = 44100;

    explicit Mixer(std::filesystem::path sndDir);
    ~Mixer() override;
    // opens the default playback device; false = no device (silent mode, advance() keeps time)
    bool open();
    bool hasDevice() const { return stream_ != nullptr; }
    // silent mode: mix `seconds` of output into nothing
    void advance(double seconds);
    void setMasterGain(float g); // user volume 0..1 (F1 menu); 0 = mute
    // the DualSense's 4-channel output (re)found and opened; false = none (no controller on a cable)
    bool openHaptics();
    bool hasHaptics() const { return haptic_ != nullptr; }
    void setHapticGain(float g); // 0..2 (F1 menu); 0 = off
    // the output held where it is (OpenDash's photo mode): no sound and no haptics, every voice and stream keeps its
    // place and plays on from it when let go
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    float masterGain() const { return master_; }
    // peak |sample| of the output since the last call (0..1), per channel, and the number of samples mixed
    std::array<float, 2> takePeak();
    struct Stats {
        int buffers = 0, playingBuffers = 0, streams = 0, playingStreams = 0;
    };
    Stats stats();

    // ---- SoundBackend ----
    uint32_t createBuffer(uint32_t wav, int32_t loopOfs) override;
    void releaseBuffer(uint32_t h) override;
    bool play(uint32_t h, uint32_t freq) override;
    void setVolume(uint32_t h, int32_t v) override;
    void setPan(uint32_t h, int32_t p) override;
    void setFrequency(uint32_t h, uint32_t f) override;
    void stop(uint32_t h) override;
    void pause(uint32_t h) override;
    void resume(uint32_t h) override;
    void voiceSound(uint32_t h, uint16_t id) override;
    void voiceReverb(uint32_t h, bool on) override;
    void streamReverb(uint32_t s) override;
    void hapticVolume(uint32_t h, int32_t v) override;
    uint32_t createStream(std::span<const uint8_t> mp3, uint32_t loop) override;
    void destroyStream(uint32_t s) override;
    void streamPlay(uint32_t s) override;
    void streamStop(uint32_t s) override;
    void streamVolume(uint32_t s, int32_t v) override;
    void streamPause(uint32_t s) override;
    void streamResume(uint32_t s) override;
    bool streamPlaying(uint32_t s) override;
    double streamSeconds(uint32_t s) override;
    std::vector<uint8_t> readVoiceTrack(const std::string& file, uint32_t track) override;
    // language pack voice dirs, searched in order before the game's snd/ (same file names; ODXA or MP3 tracks):
    // e.g. <pack>/snd. Empty = the game's snd/ only
    void setVoiceDirs(std::vector<std::filesystem::path> dirs);
    // A pack without a folder (the PS1 disc). afterDirs keeps optional translated voices first.
    using VoiceSource = std::function<std::vector<uint8_t>(const std::string& file, uint32_t track)>;
    void setVoiceSource(VoiceSource source, bool afterDirs = false);

    // the game's DirectSound volume / pan mapping as linear gains (exposed for tests / logs)
    static float volumeGain(int32_t v);
    static std::array<float, 2> panGains(int32_t p);

private:
    struct Buffer {
        std::vector<int16_t> pcm;
        int64_t loopStart = -1; // frame where the loop part starts, -1 = one-shot
        uint32_t freq = 22050;
        float gain = 1.0f;
        std::array<float, 2> pan{1.0f, 1.0f};
        float haptic = 0.0f;      // its sound's weight on the actuators (voiceSound)
        bool hapticHeavy = false; // a thump rather than a tap
        float hapticLevel = 1.0f; // the game's volume for it, before the SFX master (hapticVolume)
        float hapticNorm = 0.0f;  // 1 / its peak (0: not measured yet)
        double pos = 0.0;
        bool playing = false, paused = false;
        bool reverb = false; // its sound goes to the reverb too (voiceReverb)
    };
    struct Stream;
    void mix(float* out, int frames); // under lock_
    static void callback(void* user, SDL_AudioStream* s, int additional, int total);

    std::filesystem::path sndDir_;
    std::vector<std::filesystem::path> voiceDirs_;
    VoiceSource voiceSource_;
    bool voiceSourceAfterDirs_ = false;
    SDL_AudioStream* stream_ = nullptr;
    std::mutex lock_;
    std::map<uint32_t, Buffer> buffers_;
    std::map<uint32_t, std::unique_ptr<Stream>> streams_;
    uint32_t nextBuffer_ = 0x100, nextStream_ = 1;
    float master_ = 1.0f;
    std::array<float, 2> peak_{0.0f, 0.0f};
    std::vector<float> scratch_, decode_;
    // the reverb: what the sounds and the musics send it (stereo), the unit, the frames of its tail left
    std::vector<float> reverbBus_;
    od::SpuReverb reverb_;
    int reverbTail_ = 0;
    void mixReverb(float* out, int frames); // under lock_
    SDL_AudioStream* haptic_ = nullptr; // the DualSense's output (4 channels)
    float hapticGain_ = 1.0f;
    bool paused_ = false;
    std::vector<float> hapticBus_, hapticOut_;
    std::array<float, 4> hapticEnv_{};             // the envelope followers: light left / right, heavy left / right
    std::array<float, 2> hapticPhase_{};           // the carriers', in turns: light, heavy
    void hapticSend(int frames); // under lock_: the bus (light L / R, heavy L / R a frame) shaped and queued
};

} // namespace od::audio
