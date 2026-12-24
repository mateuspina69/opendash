// The actual host mixer must play disc music packets, including silent-clock runs used by scripted gameplay.
#include <memory>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include "check.hpp"
#include "audio/mixer.hpp"
#include "audio/music_reverb.hpp"
#include "engine/disc_image.hpp"
#include "engine/file_data.hpp"
#include "engine/game_file.hpp"
#include "engine/ps1_sfx.hpp"

namespace {

// The effects' reverb: a sound marked for it (voiceReverb) goes on being heard after its last sample and then ends; the
// same sound unmarked ends with it, and while it plays both are the same but for the reverb
void soundReverb() {
    constexpr uint32_t kWavAt = 0x1000, kSamples = 4410; // 0.1 s
    std::vector<uint8_t> wav;
    const auto text = [&](const char* t) { wav.insert(wav.end(), t, t + 4); };
    const auto u32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) wav.push_back(uint8_t(v >> (8 * k))); };
    const auto u16 = [&](uint32_t v) { for (int k = 0; k < 2; ++k) wav.push_back(uint8_t(v >> (8 * k))); };
    text("RIFF"), u32(36 + kSamples * 2), text("WAVE");
    text("fmt "), u32(16), u16(1), u16(1), u32(44100), u32(88200), u16(2), u16(16);
    text("data"), u32(kSamples * 2);
    for (uint32_t i = 0; i < kSamples; ++i) u16(uint16_t((i / 50) % 2 ? 12000 : -12000));
    od::LoadedFileData files;
    files.map(kWavAt, std::span<const uint8_t>(wav));
    const od::ScopedLoadedFiles bound(files);
    float during[2]{}, after[2]{}, end[2]{};
    for (int on = 0; on < 2; ++on) {
        od::audio::Mixer mixer({});
        const uint32_t h = mixer.createBuffer(kWavAt, -1);
        CHECK(h != 0);
        mixer.setVolume(h, 127);
        mixer.setPan(h, 64);
        mixer.voiceReverb(h, on != 0);
        mixer.play(h, 44100);
        mixer.advance(0.1);
        during[on] = mixer.takePeak()[0];
        mixer.advance(0.05); // (the last block mixed goes past the sound's end)
        mixer.takePeak();
        mixer.advance(0.2);
        after[on] = mixer.takePeak()[0];
        mixer.advance(4.0);
        mixer.takePeak();
        mixer.advance(0.1);
        end[on] = mixer.takePeak()[0];
    }
    std::printf("sound reverb: during %.4f / %.4f, after %.4f / %.4f, at the end %.6f / %.6f\n", during[0], during[1],
                after[0], after[1], end[0], end[1]);
    CHECK(during[0] > 0.1f && during[1] > 0.1f);
    CHECK(after[0] == 0.0f && after[1] > 0.005f);
    CHECK(end[0] == 0.0f && end[1] == 0.0f);
}

// What is heard of a music after it stops (0.05 s to 0.35 s later), sent to the reverb as the game's musics are or not
float musicTail(std::span<const uint8_t> music, bool sent) {
    od::audio::Mixer mixer({});
    const uint32_t s = mixer.createStream(music, 0);
    if (sent) mixer.streamReverb(s);
    mixer.streamVolume(s, 127);
    mixer.streamPlay(s);
    mixer.advance(3.0);
    CHECK(mixer.takePeak()[0] > 0.001f);
    mixer.streamStop(s);
    mixer.advance(0.05);
    mixer.takePeak();
    mixer.advance(0.3);
    return mixer.takePeak()[0];
}

// The musics' reverb: the PC's recording of a tune the PS1's instruments play goes on in the reverb when it stops, at
// the tune's level; the staff roll's song, streamed by the disc with its reverb off, does not, the PC's nor the disc's
void musicReverb(const od::DiscImage& disc, const std::string& datDir) {
    const auto pcMusic = [&](const std::string& name) {
        std::ifstream in(datDir + "/" + name + ".DAT", std::ios::binary);
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
        const od::GameFile file = od::pcGameFile(name + ".DAT", bytes);
        const od::FilePart* part = file.first(od::FilePart::Kind::Mp3Music);
        CHECK(part != nullptr);
        return part ? part->bytes : std::vector<uint8_t>{};
    };
    const struct { const char* name; float level; } tunes[] = {
        {"ST09T", 1.0f}, {"ST03T", 1.0f}, {"G_OVER00", 1.0f}, {"G_OVER01", 1.0f}, {"TITLE", 0.57f}, {"ST21T", 0.72f},
        {"STAFF", 0.0f}};
    for (const auto& t : tunes) {
        const std::vector<uint8_t> music = pcMusic(t.name);
        const float dry = musicTail(music, false), sent = musicTail(music, true);
        std::printf("music reverb: %s level %.2f, after it stops %.4f / %.4f\n", t.name,
                    od::audio::musicReverbLevel(music), dry, sent);
        CHECK(od::audio::musicReverbLevel(music) == t.level);
        CHECK(dry == 0.0f);
        CHECK(t.level > 0.0f ? sent > 0.001f : sent == 0.0f);
    }
    const od::GameFile staff = od::ps1GameFile("STAFF.DAT", disc.file("COMMON/STAFF.BIN"));
    const od::FilePart* song = staff.first(od::FilePart::Kind::Ps1Music);
    CHECK(song != nullptr && od::isPs1StreamedMusic(song->bytes));
    if (song) CHECK(musicTail(song->bytes, true) == 0.0f);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    soundReverb();
    const od::DiscImage disc(argv[1]);
    musicReverb(disc, argv[2]);
    const od::GameFile stage = od::ps1GameFile("ST09T.DAT", disc.file("DAT/ST09T.BIN"));
    const od::FilePart* music = stage.first(od::FilePart::Kind::Ps1Music);
    CHECK(music != nullptr);
    if (!music) return testResult("test_ps1_mixer");
    od::audio::Mixer mixer({}); // no PC snd/ fallback and no sound device
    const uint32_t stream = mixer.createStream(music->bytes, music->arg);
    mixer.streamVolume(stream, 127);
    mixer.streamPlay(stream);
    mixer.advance(1.0);
    const auto first = mixer.takePeak();
    CHECK(first[0] > 0.001f && first[1] > 0.001f);
    CHECK(mixer.streamPlaying(stream));
    mixer.streamPause(stream);
    mixer.advance(0.1);
    const auto paused = mixer.takePeak();
    CHECK(paused[0] == 0.0f && paused[1] == 0.0f);
    mixer.streamResume(stream);
    mixer.advance(0.2);
    const auto resumed = mixer.takePeak();
    CHECK(resumed[0] > 0.001f || resumed[1] > 0.001f);
    mixer.streamStop(stream);
    CHECK(!mixer.streamPlaying(stream));
    mixer.streamPlay(stream); // rewind sampler state as well as the host's interpolation state
    mixer.advance(1.0);
    CHECK(mixer.takePeak() == first);
    mixer.destroyStream(stream);
    CHECK(!mixer.streamPlaying(stream));
    {
        od::audio::Mixer own({}); // the disc's music has its own reverb: not sent to the mixer's too
        const uint32_t s = own.createStream(music->bytes, music->arg);
        own.streamReverb(s);
        own.streamVolume(s, 127);
        own.streamPlay(s);
        own.advance(1.0);
        CHECK(own.takePeak() == first);
    }
    {
        namespace fs = std::filesystem;
        const auto scratch = fs::temp_directory_path() /
            ("opendash-voice-priority-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(scratch / "restored");
        fs::create_directories(scratch / "original");
        auto voice = [&](const fs::path& path, std::initializer_list<uint8_t> bytes) {
            std::ofstream out(path, std::ios::binary);
            for (uint8_t b : bytes) out.put(char(b));
        };
        voice(scratch / "restored/test.dat", {8,0,0,0,9,0,0,0,0x11});
        voice(scratch / "original/test.dat", {12,0,0,0,13,0,0,0,14,0,0,0,0x22,0x33});
        od::audio::Mixer voices({});
        voices.setVoiceDirs({scratch / "restored", scratch / "original"});
        CHECK(voices.readVoiceTrack("test.dat", 0) == std::vector<uint8_t>{0x11});
        CHECK(voices.readVoiceTrack("test.dat", 1) == std::vector<uint8_t>{0x33});
        voices.setVoiceSource([](const std::string&, uint32_t) { return std::vector<uint8_t>{0x44}; }, true);
        CHECK(voices.readVoiceTrack("test.dat", 0) == std::vector<uint8_t>{0x11});
        CHECK(voices.readVoiceTrack("test.dat", 2) == std::vector<uint8_t>{0x44});
        // An empty native sound directory must not accidentally read a file in the working directory.
        const auto previous = fs::current_path();
        fs::current_path(scratch / "original");
        od::audio::Mixer noPcSound({});
        CHECK(noPcSound.readVoiceTrack("test.dat", 0).empty());
        fs::current_path(previous);
        fs::remove_all(scratch);
    }
    return testResult("test_ps1_mixer");
}
