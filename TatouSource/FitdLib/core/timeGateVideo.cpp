///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Time Gate's videos (.MUX, TIMEGATE.EXE 1A7D0): the intro (AN0 and AN1 at
// the start, AN1 from its coin) and the scenes the scripts ask for
// (PLAY_SEQUENCE). The format, as the MultimediaWiki describes it ("MUX"):
// a header (signature 0xAA07, its size, the sound frequency at 14, the size
// at 28) and a table of frames, then chunks of 6 bytes (type, subtype, size)
// and their data: 06/07 unsigned 8-bit sound, 65/70 a palette of 8-bit
// colours, 64/6F a picture, 05 the end of a frame, 04 the end of the video.
// A picture: flags (0 whole, 2 changes only; 4 and 6 the same packed with a
// small LZ), where it starts, the size of its control bits and of its colours;
// the bits say how many times each colour goes on (or, in a picture of
// changes, how many points stay). Time Gate's 45 videos use 2, 4 and 6.
// The sound plays as one sample and the pictures follow it.
// The Windows edition has the same videos as Smacker files instead
// (ANIM2D\AN<n>.SMK, 640x480, util/smackerVideo.h, BUGS.md G72): shown
// made 320x200 like these, at their own pace.
///////////////////////////////////////////////////////////////////////////////

#include "common.h"
#include "consoleLog.h"
#include "timeGateVideo.h"
#include "languagePack.h"
#include "coreHooks.h"
#include "gameFolder.h"
#include "settings.h"
#include "smackerVideo.h"

#include <chrono>
#include <functional>
#include <string>

#include <cstring>
#include <vector>

namespace
{
    // The colours of the last video that played to its end, whether its
    // last picture is still on screen and when it ended (timeGateFadeOutLastVideo)
    palette_t s_lastVideoPalette = {};
    bool s_lastVideoShown = false;
    // Real time: the game's clock goes back to where it was before the video
    std::chrono::steady_clock::time_point s_lastVideoEnd;

    const u32 kSignature = 0xAA07;
    const int kWidth = 320;
    const int kHeight = 200;
    const int kEscape = 0x1B;
    const int kEnter = 28;

    u32 read32(const u8* p) { u32 v; memcpy(&v, p, 4); return v; }
    u16 read16(const u8* p) { u16 v; memcpy(&v, p, 2); return v; }

    // The control bits: 32-bit words, the top bit first; bytes and nibbles
    // (the high one first, the low one kept for the next) from the same place
    struct Bits
    {
        const u8* data;
        size_t size;
        size_t pos = 0;
        u32 word = 0;
        int left = 0;
        int keptNibble = -1;

        bool ok(size_t n) const { return pos + n <= size; }
        int nextByte() { return ok(1) ? data[pos++] : 0; }
        int bit()
        {
            if (left == 0)
            {
                word = ok(4) ? read32(data + pos) : 0;
                pos += 4;
                left = 32;
            }
            const int b = (word >> 31) & 1;
            word <<= 1;
            left--;
            return b;
        }
        int nibble()
        {
            if (keptNibble >= 0)
            {
                const int v = keptNibble;
                keptNibble = -1;
                return v;
            }
            const int b = nextByte();
            keptNibble = b & 15;
            return b >> 4;
        }
    };

    // The small LZ of flags 4 and 6: 32 flag bits (the last 1 ends them), a
    // 1 copies nibble + 1 bytes, a 0 repeats nibble + 2 bytes from byte back
    std::vector<u8> unpack(const u8* src, size_t srcSize, size_t outSize)
    {
        std::vector<u8> out;
        out.reserve(outSize);
        size_t p = 0;
        int keptNibble = -1;
        auto nibble = [&]() -> int
        {
            if (keptNibble >= 0)
            {
                const int v = keptNibble;
                keptNibble = -1;
                return v;
            }
            const int b = p < srcSize ? src[p++] : 0;
            keptNibble = b & 15;
            return b >> 4;
        };
        while (p + 4 <= srcSize && out.size() < outSize)
        {
            u32 flags = read32(src + p);
            p += 4;
            for (;;)
            {
                const u32 bit = flags >> 31;
                flags <<= 1;
                if (!flags || out.size() >= outSize)
                    break;
                if (bit)
                {
                    const size_t n = (size_t)nibble() + 1;
                    for (size_t i = 0; i < n && p < srcSize; i++)
                        out.push_back(src[p++]);
                }
                else
                {
                    const size_t back = p < srcSize ? src[p++] : 0;
                    const int n = nibble() + 2;
                    for (int i = 0; i < n; i++)
                        out.push_back((back && back <= out.size()) ? out[out.size() - back] : 0);
                }
            }
        }
        out.resize(outSize, 0);
        return out;
    }

    // A picture into the frame (its points from `start` on)
    void decodePicture(const u8* data, size_t size, std::vector<u8>& frame)
    {
        if (size < 13)
            return;
        const int flags = data[0];
        const u32 start = read32(data + 1);
        const u32 bitsSize = read32(data + 5);
        const u32 coloursSize = read32(data + 9);
        if (flags != 0 && flags != 2 && flags != 4 && flags != 6)
        {
            printf(MAIN_WARN "Time Gate video: picture of kind %d not known" CON_RESET "\n", flags);
            return;
        }
        std::vector<u8> unpacked;
        const u8* bitsData = data + 13;
        if (flags == 4 || flags == 6)
        {
            unpacked = unpack(data + 13, size - 13, (size_t)bitsSize + coloursSize);
            bitsData = unpacked.data();
        }
        else if (13 + (size_t)bitsSize + coloursSize > size)
            return;
        const bool changes = (flags == 2 || flags == 6);
        Bits bits{ bitsData, bitsSize };
        const u8* colours = bitsData + bitsSize;
        size_t colour = 0;
        size_t pos = start;
        const size_t total = frame.size();
        while (pos < total && colour < coloursSize)
        {
            int n;
            if (bits.bit() == 0)
                n = 1;
            else if (bits.bit() == 0)
            {
                const int v = bits.nibble();
                n = v ? v + 4 : bits.nextByte() + 20;
            }
            else if (bits.bit() == 0)
                n = 2;
            else if (bits.bit() == 0)
                n = 3;
            else if (!changes || bits.bit() == 0)
                n = 4;
            else
            {
                pos += bits.nextByte();   // points that stay as they are
                continue;
            }
            const u8 c = colours[colour++];
            for (int i = 0; i < n && pos < total; i++)
                frame[pos++] = c;
        }
    }

    // The sound of the whole video as a WAV file in memory
    std::vector<u8> wavFile(const std::vector<u8>& pcm, int frequency)
    {
        std::vector<u8> wav(44);
        auto put32 = [&](size_t at, u32 v) { memcpy(&wav[at], &v, 4); };
        auto put16 = [&](size_t at, u16 v) { memcpy(&wav[at], &v, 2); };
        memcpy(&wav[0], "RIFF", 4); put32(4, (u32)(36 + pcm.size()));
        memcpy(&wav[8], "WAVEfmt ", 8); put32(16, 16); put16(20, 1); put16(22, 1);
        put32(24, (u32)frequency); put32(28, (u32)frequency); put16(32, 1); put16(34, 8);
        memcpy(&wav[36], "data", 4); put32(40, (u32)pcm.size());
        wav.insert(wav.end(), pcm.begin(), pcm.end());
        return wav;
    }
}

namespace
{
    // A video read whole: its data, where its chunks start, its sound and
    // where each frame ends in it
    struct Video
    {
        std::string name;
        std::vector<u8> data;
        size_t headerSize = 0;
        int frequency = 11111;
        std::vector<u8> pcm;
        std::vector<size_t> frameSound;
    };

    bool readVideo(int number, Video& video, bool quiet)
    {
        // In cd/TIMEGATE of the game folder (the French CD copied), or beside
        // it, as the Brazilian CD copied as it came: the game in FILES, the
        // videos in TIMEGATE next to it (BUGS.md G84)
        DataFile file;
        bool found = false;
        for (const char* folder : { "cd/TIMEGATE/", "../TIMEGATE/" })
        {
            video.name = std::string(folder) + "AN" + std::to_string(number) + ".MUX";
            if (file.open(video.name.c_str()))
            {
                found = true;
                break;
            }
        }
        if (!found)
        {
            video.name = "cd/TIMEGATE/AN" + std::to_string(number) + ".MUX";
            if (!quiet)
                printf(MAIN_TAG "Time Gate video %s not found\n", video.name.c_str());
            return false;
        }
        std::vector<u8>& data = video.data;
        data.resize((size_t)file.size());
        file.read(data.data(), data.size());
        if (data.size() < 32 || read32(data.data()) != kSignature)
        {
            printf(MAIN_WARN "Time Gate video %s: not a MUX video" CON_RESET "\n", video.name.c_str());
            return false;
        }
        video.headerSize = read16(&data[4]);
        video.frequency = read16(&data[14]) ? read16(&data[14]) : 11111;
        if (read16(&data[28]) != kWidth || read16(&data[30]) != kHeight || video.headerSize >= data.size())
            return false;

        // The sound, all of it, and where each frame ends in it
        for (size_t p = video.headerSize; p + 6 <= data.size();)
        {
            const int type = data[p];
            const u32 size = read32(&data[p + 2]);
            if (p + 6 + size > data.size() || type == 4)
                break;
            if (type == 6 || type == 7)
                video.pcm.insert(video.pcm.end(), &data[p + 6], &data[p + 6] + size);
            else if (type == 5)
                video.frameSound.push_back(video.pcm.size());
            p += 6 + size;
        }
        return true;
    }

    // The Windows edition's video (BUGS.md G72): ANIM2D\AN<n>.SMK, Smacker,
    // 640x480, in the game folder, or beside it as on the CD (the game's
    // files are in its KNIGHTS folder, the videos in ANIM2D next to it)
    bool readSmacker(int number, SmackerVideo& video, std::string& name, bool quiet)
    {
        for (const char* folder : { "ANIM2D/", "../ANIM2D/" })
        {
            name = std::string(folder) + "AN" + std::to_string(number) + ".SMK";
            DataFile file;
            if (!file.open(name.c_str()))
                continue;
            std::vector<u8> data((size_t)file.size());
            data.resize(file.read(data.data(), data.size()));
            if (video.open(std::move(data)))
                return true;
            printf(MAIN_WARN "Time Gate video %s: not a Smacker video this game knows" CON_RESET "\n", name.c_str());
            return false;
        }
        if (!quiet)
            printf(MAIN_WARN "Time Gate video AN%d not found (cd/TIMEGATE/AN%d.MUX, ANIM2D/AN%d.SMK)" CON_RESET "\n",
                number, number, number);
        return false;
    }

    // A Smacker picture made the game's 320x200 (the pixel in the middle of
    // each part of it) and its colours
    void shrinkSmacker(const SmackerVideo& video, std::vector<u8>& frame, palette_t& palette)
    {
        const int width = video.width(), height = video.height();
        const u8* pixels = video.pixels();
        for (int y = 0; y < kHeight; y++)
        {
            const u8* row = pixels + (size_t)((2 * y + 1) * height / (2 * kHeight)) * width;
            for (int x = 0; x < kWidth; x++)
                frame[(size_t)y * kWidth + x] = row[(2 * x + 1) * width / (2 * kWidth)];
        }
        copyPalette((void*)video.palette(), palette);
    }

    // The sound of a whole Smacker video (its pictures are not decoded)
    std::vector<u8> smackerSound(SmackerVideo& video)
    {
        std::vector<u8> pcm;
        while (video.nextFrame(pcm, false))
        {
        }
        video.rewind();
        return pcm;
    }

    // The chosen language's voice for a video whose picture is the installed
    // game's: cd/TIMEGATE/AN<n>.ogg in its folder or language pack (a pack
    // keeps only the voice of those videos, languageFolder.h); empty if none
    std::vector<u8> languageVoice(int number)
    {
        std::vector<u8> sound;
        const std::string name = "cd/TIMEGATE/AN" + std::to_string(number) + ".ogg";
        DataFile file;
        if (!file.open(name.c_str()))
            return sound;
        sound.resize((size_t)file.size());
        sound.resize(file.read(sound.data(), sound.size()));
        if (!sound.empty())
            printf(MAIN_TAG "Time Gate video AN%d: the language's voice (%s)\n", number, name.c_str());
        return sound;
    }

    // The modder's sound for the video, with "Custom backgrounds" on:
    // Backgrounds/sequences/AN<n>/sound.wav (or .ogg, .mp3, .flac); empty if
    // there is none, and then the video's own sound plays (BUGS.md G52)
    std::vector<u8> customSound(int number)
    {
        std::vector<u8> sound;
        if (!g_settings.graphics.customBackgrounds)
            return sound;
        for (const char* extension : { "wav", "ogg", "mp3", "flac" })
        {
            const std::string path = std::string(customPicturesFolder()) + "sequences/AN" + std::to_string(number) + "/sound." + extension;
            FILE* file = fopen(path.c_str(), "rb");
            if (!file)
                continue;
            fseek(file, 0, SEEK_END);
            const long size = ftell(file);
            fseek(file, 0, SEEK_SET);
            sound.resize(size > 0 ? (size_t)size : 0);
            const size_t read = sound.empty() ? 0 : fread(sound.data(), 1, sound.size(), file);
            fclose(file);
            sound.resize(read);
            if (!sound.empty())
            {
                printf(MAIN_TAG "Time Gate video AN%d: the sound of %s\n", number, path.c_str());
                return sound;
            }
        }
        return sound;
    }

    // The next frame of a video: its picture and colours (newPalette when
    // they change with it) and when it is due, in 60ths of a second from the
    // start. False at the end
    using NextFrame = std::function<bool(std::vector<u8>& frame, palette_t& palette, bool& newPalette, unsigned int& due)>;

    // A video's frame at its own size, RGBA (the Windows edition's, 640x480)
    struct FullFrame
    {
        std::vector<u8> rgba;
        int width = 0, height = 0;
    };

    // Plays a video: its sound (the modder's, else the language's voice,
    // else its own) and its frames, each shown when its time comes. Esc,
    // Enter or a click skips it. Returns whether it was skipped
    bool showVideo(int number, const std::string& name, const std::vector<u8>& ownSound, const NextFrame& next,
        const FullFrame* full = nullptr)
    {
        ScreenOverPlay screenOverPlay;   // a 4:3 screen in the zoomed aspect ratios (widescreen.cpp)
        const std::string pictures = "AN" + std::to_string(number);   // its folder of pictures, sequences/AN<n>

        SaveTimerAnim();
        const palette_t gamePalette = currentGamePalette;
        // Its frames have no 3D: in the game the screen repainted the last
        // scene over them, only the sound came (the museum's painting, AN28),
        // unless it is a menu's picture, as the scripts' PICTURE (BUGS.md G20)
        const bool menuWasActive = g_menuActive;
        g_menuActive = true;
        // A video has no texts: the last ones written (the inventory's name of
        // the object used, as the sheepskin before AN6) stayed over all of it
        // (BUGS.md G56)
        uiLayer.fill(0);
        // The pictures keep the pace of the video's own sound either way
        std::vector<u8> sound = customSound(number);
        if (sound.empty())
            sound = languageVoice(number);
        if (sound.empty())
            sound = ownSound;
        if (!sound.empty())
            osystem_playSample((char*)sound.data(), (int)sound.size());   // the mixer keeps a copy

        std::vector<u8> frame(kWidth * kHeight, 0);
        palette_t palette = {};
        bool newPalette = false;   // read, waiting for the frame that uses it
        unsigned int due = 0;
        const unsigned int start = timer;
        int shown = 0;
        bool skipped = false;
        bool waitRelease = key || JoyD || Click;
        while (!skipped && next(frame, palette, newPalette, due))
        {
            // Shown when its time comes; meanwhile the one before stays on screen
            bool first = true;
            while (!skipped && (first || timer - start < due))
            {
                if (timer - start >= due)
                {
                    memcpy(logicalScreen, frame.data(), frame.size());
                    // The modder's picture of it (Backgrounds/sequences/AN<n>/
                    // 005.png...), as the other games' sequences (BUGS.md G52)
                    // and at its own size, shown over it (BUGS.md G78). Without
                    // the modder's pictures, after the first frame both change
                    // in one step: told as a new picture each frame, the big
                    // one was taken away a moment and the video flickered
                    const bool big = full && !full->rgba.empty();
                    if (big && shown > 0 && !g_settings.graphics.customBackgrounds)
                        coreFullPictureShown(pictures.c_str(), shown, full->rgba.data(), full->width, full->height,
                            frame.data());
                    else
                    {
                        coreSequenceFrameShown(pictures.c_str(), shown, frame.data());
                        if (big)
                            coreFullPictureShown(pictures.c_str(), shown, full->rgba.data(), full->width, full->height);
                    }
                    // Set when its frame shows: set at once, the frame before
                    // showed a moment in the next scene's colours (BUGS.md G21)
                    if (newPalette)
                    {
                        setPalette(palette);
                        newPalette = false;
                    }
                }
                first = timer - start < due;
                osystem_startFrame();
                osystem_CopyBlockPhys((unsigned char*)logicalScreen, 0, 0, kWidth, kHeight);
                osystem_stopFrame();
                osystem_flip(NULL);
                process_events();
                if (waitRelease)
                    waitRelease = key || JoyD || Click;
                else if (key == kEscape || key == kEnter || Click)
                    skipped = true;
            }
            shown++;
        }

        // Only its own sound: the game's looping ones wait paused (BUGS.md G22)
        if (skipped)
            osystem_stopLastSample();
        while (key || JoyD || Click)
            process_events();
        s_lastVideoPalette = palette;
        s_lastVideoShown = !skipped;
        s_lastVideoEnd = std::chrono::steady_clock::now();
        currentGamePalette = gamePalette;
        setPalette(currentGamePalette);
        g_menuActive = menuWasActive;
        RestoreTimerAnim();
        printf(MAIN_OK "Time Gate video %s %s\n", name.c_str(), skipped ? "skipped" : "ended");
        return skipped;
    }
}

bool decodeTimeGateVideo(int number, const std::function<void(int frame, const unsigned char* pixels, const palette_t& colours)>& onFrame,
    std::vector<unsigned char>& wav)
{
    Video video;
    std::vector<u8> frame(kWidth * kHeight, 0);
    palette_t palette = {};
    int shown = 0;
    if (!readVideo(number, video, true))
    {
        // The Windows edition's video, made 320x200 as the others
        SmackerVideo smacker;
        std::string name;
        if (!readSmacker(number, smacker, name, true))
            return false;
        std::vector<u8> pcm;
        while (smacker.nextFrame(pcm))
        {
            shrinkSmacker(smacker, frame, palette);
            onFrame(shown++, frame.data(), palette);
        }
        wav = wavFile(pcm, smacker.soundRate() > 0 ? smacker.soundRate() : 11025);
        return true;
    }
    const std::vector<u8>& data = video.data;
    for (size_t p = video.headerSize; p + 6 <= data.size();)
    {
        const int type = data[p];
        const u32 size = read32(&data[p + 2]);
        if (p + 6 + size > data.size() || type == 4)
            break;
        const u8* chunk = &data[p + 6];
        if ((type == 0x65 || type == 0x70) && size >= 768)
            copyPalette((u8*)chunk, palette);
        else if (type == 0x64 || type == 0x6F)
            decodePicture(chunk, size, frame);
        else if (type == 5)
            onFrame(shown++, frame.data(), palette);
        p += 6 + size;
    }
    wav = wavFile(video.pcm, video.frequency);
    return true;
}

void timeGateFadeOutLastVideo()
{
    // Only just after it: later the game has drawn its room again
    const bool justEnded = s_lastVideoShown &&
        std::chrono::steady_clock::now() - s_lastVideoEnd < std::chrono::milliseconds(500);
    s_lastVideoShown = false;
    if (!justEnded)
        return;
    // Its last picture is still the screen's; shown again in its own colours
    // (with the game's it showed wrong), then faded to black
    copyPalette(s_lastVideoPalette, currentGamePalette);
    setPalette(currentGamePalette);
    osystem_startFrame();
    osystem_CopyBlockPhys((unsigned char*)logicalScreen, 0, 0, kWidth, kHeight);
    osystem_stopFrame();
    osystem_flip(NULL);
    FadeOutPhys(16, 0);
}

bool playTimeGateVideo(int number)
{
    Video video;
    if (readVideo(number, video, true))
    {
        printf(MAIN_OK "Time Gate video %s: %d frames, %.1f s\n", video.name.c_str(), (int)video.frameSound.size(),
            video.pcm.size() / (double)video.frequency);
        // Its chunks, frame by frame; a frame is due when the sound has
        // played up to its start (the first chunk of sound is that of frame 0)
        size_t p = video.headerSize;
        int frameNumber = 0;
        const std::vector<u8>& data = video.data;
        showVideo(number, video.name, wavFile(video.pcm, video.frequency),
            [&](std::vector<u8>& frame, palette_t& palette, bool& newPalette, unsigned int& due)
            {
                while (p + 6 <= data.size())
                {
                    const int type = data[p];
                    const u32 size = read32(&data[p + 2]);
                    if (p + 6 + size > data.size() || type == 4)
                        return false;
                    const u8* chunk = &data[p + 6];
                    p += 6 + size;
                    if ((type == 0x65 || type == 0x70) && size >= 768)
                    {
                        copyPalette((u8*)chunk, palette);
                        newPalette = true;
                    }
                    else if (type == 0x64 || type == 0x6F)
                        decodePicture(chunk, size, frame);
                    else if (type == 5)
                    {
                        const size_t soundBefore = frameNumber > 0 ? video.frameSound[frameNumber - 1] : 0;
                        due = (unsigned int)(soundBefore * 60 / (size_t)video.frequency);
                        frameNumber++;
                        return true;
                    }
                }
                return false;
            });
        return true;
    }

    // The Windows edition (BUGS.md G72): frames at the video's own pace
    SmackerVideo smacker;
    std::string name;
    if (!readSmacker(number, smacker, name, false))
        return false;
    const std::vector<u8> pcm = smackerSound(smacker);
    printf(MAIN_OK "Time Gate video %s: %d frames, %.1f s\n", name.c_str(), smacker.frameCount(),
        smacker.frameCount() / smacker.frameRate());
    int frameNumber = 0;
    std::vector<u8> unused;
    palette_t shownColours = {};
    FullFrame full;
    full.width = smacker.width();
    full.height = smacker.height();
    full.rgba.resize((size_t)full.width * full.height * 4);
    showVideo(number, name, pcm.empty() ? pcm : wavFile(pcm, smacker.soundRate()),
        [&](std::vector<u8>& frame, palette_t& palette, bool& newPalette, unsigned int& due)
        {
            unused.clear();
            if (!smacker.nextFrame(unused))
                return false;
            shrinkSmacker(smacker, frame, palette);
            // The whole frame too, in its colours
            const u8* pixels = smacker.pixels();
            const u8* colours = smacker.palette();
            for (size_t i = 0; i < (size_t)full.width * full.height; i++)
            {
                memcpy(&full.rgba[i * 4], colours + pixels[i] * 3, 3);
                full.rgba[i * 4 + 3] = 255;
            }
            if (frameNumber == 0 || palette != shownColours)
            {
                shownColours = palette;
                newPalette = true;
            }
            due = (unsigned int)(frameNumber * 60.0 / smacker.frameRate());
            frameNumber++;
            return true;
        }, &full);
    return true;
}
