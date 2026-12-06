///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Time Gate's music: its songs are MIDI (core/music.cpp turns them into a
// standard MIDI file), which the original sent to a General MIDI synthesizer
// (the GOG version, DOSBox's MPU-401). Here TinySoundFont plays them with the
// General MIDI soundfont next to the program (TimGM6mb.sf2, GPL v2), or one
// the player put in SoundFonts (audio.soundFont, chosen with the sound coin),
// as one more source of the music group (osystemAL_playMusicSource): its
// volume is the music volume of F1 and the launcher. On Windows the songs can
// also go to Windows' own MIDI output (kSystemMidiName, issue #4, BUGS.md
// G87), where the player's own synthesizer plays them (VirtualMidiSynth...):
// the stream then only keeps the time of the song, silent, and sends each
// message to it; the music volume goes as each channel's volume.
///////////////////////////////////////////////////////////////////////////////

#include "soloud.h"

#include "common.h"
#include "osystemAL.h"
#include "consoleLog.h"
#include "settings.h"
#include "userFolder.h"
#include "audioVolume.h"

#include <SDL3/SDL.h>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#define TSF_IMPLEMENTATION
#include "tsf.h"
#define TML_IMPLEMENTATION
#include "tml.h"

extern SoLoud::Soloud* gSoloud;
SoLoud::handle osystemAL_playMusicSource(SoLoud::AudioSource& source);   // osystemAL.cpp

static const char* kSoundFontName = "TimGM6mb.sf2";

// The song playing, shared by the game thread (which starts and stops it)
// and the mixer thread (which plays it)
static std::mutex s_songMutex;
static tsf* s_synth = nullptr;
static tml_message* s_song = nullptr;        // the whole song (tml_free)
static tml_message* s_nextMessage = nullptr; // the next one to play
static double s_songTime = 0.0;              // milliseconds since it started
static bool s_loop = false;
static bool s_playing = false;

// Windows' MIDI output, while the music goes there (else null), the volume
// each channel of the song asked for (controller 7) and the music volume
// last applied to them
#ifdef _WIN32
static HMIDIOUT s_midiOut = nullptr;
#endif
static int s_channelVolume[16];
static float s_sentGain = -1.0f;

static bool systemMidi()
{
#ifdef _WIN32
    return s_midiOut != nullptr;
#else
    return false;
#endif
}

static void sendMidi(int status, int data1, int data2)
{
#ifdef _WIN32
    if (s_midiOut)
        midiOutShortMsg(s_midiOut, (DWORD)(status | (data1 << 8) | (data2 << 16)));
#endif
}

// A channel's volume with the music volume: MIDI volume is heard as its square
// (General MIDI), so the gain goes in as its square root
static void sendChannelVolume(int channel)
{
    const float gain = audioVolumeGain(g_settings.audio.musicVolume);
    const int value = (int)lroundf(s_channelVolume[channel] * sqrtf(gain));
    sendMidi(0xB0 | channel, 7, (std::max)(0, (std::min)(127, value)));
}

// No note left sounding on the MIDI output
static void silenceSystemMidi()
{
    for (int channel = 0; channel < 16; channel++)
        sendMidi(0xB0 | channel, 123, 0);
}

// Puts every channel back as at the start of a song: no notes, the default
// instrument, drums on channel 10
static void resetChannels()
{
    if (systemMidi())
    {
        for (int channel = 0; channel < 16; channel++)
        {
            sendMidi(0xB0 | channel, 123, 0);   // all notes off
            sendMidi(0xB0 | channel, 121, 0);   // controllers as at the start
            sendMidi(0xC0 | channel, 0, 0);
            s_channelVolume[channel] = 100;     // General MIDI's starting volume
            sendChannelVolume(channel);
        }
        s_sentGain = audioVolumeGain(g_settings.audio.musicVolume);
        return;
    }
    if (!s_synth)
        return;
    tsf_reset(s_synth);
    for (int channel = 0; channel < 16; channel++)
        tsf_channel_set_presetnumber(s_synth, channel, 0, channel == 9);
}

// The same message, sent to Windows' MIDI output
static void sendMessage(const tml_message& message, bool notes)
{
    switch (message.type)
    {
    case TML_PROGRAM_CHANGE:
        sendMidi(0xC0 | message.channel, message.program, 0);
        break;
    case TML_NOTE_ON:
        if (notes)
            sendMidi(0x90 | message.channel, message.key, message.velocity);
        break;
    case TML_NOTE_OFF:
        if (notes)
            sendMidi(0x80 | message.channel, message.key, 0);
        break;
    case TML_PITCH_BEND:
        sendMidi(0xE0 | message.channel, message.pitch_bend & 0x7F, (message.pitch_bend >> 7) & 0x7F);
        break;
    case TML_CONTROL_CHANGE:
        if (message.control == 7)
        {
            s_channelVolume[message.channel] = message.control_value;
            sendChannelVolume(message.channel);
        }
        else
            sendMidi(0xB0 | message.channel, message.control, message.control_value);
        break;
    default:
        break;
    }
}

// Plays one message of the song; without its notes, only what it changes
// in the channels (instrument, controls, pitch)
static void playMessage(const tml_message& message, bool notes)
{
    if (systemMidi())
    {
        sendMessage(message, notes);
        return;
    }
    if (!s_synth)
        return;
    switch (message.type)
    {
    case TML_PROGRAM_CHANGE:
        tsf_channel_set_presetnumber(s_synth, message.channel, message.program, message.channel == 9);
        break;
    case TML_NOTE_ON:
        if (notes)
            tsf_channel_note_on(s_synth, message.channel, message.key, message.velocity / 127.0f);
        break;
    case TML_NOTE_OFF:
        if (notes)
            tsf_channel_note_off(s_synth, message.channel, message.key);
        break;
    case TML_PITCH_BEND:
        tsf_channel_set_pitchwheel(s_synth, message.channel, message.pitch_bend);
        break;
    case TML_CONTROL_CHANGE:
        tsf_channel_midi_control(s_synth, message.channel, message.control, message.control_value);
        break;
    default:
        break;
    }
}

// Plays the messages due up to the song time
static void playMessagesDue()
{
    for (; s_nextMessage && s_songTime >= s_nextMessage->time; s_nextMessage = s_nextMessage->next)
        playMessage(*s_nextMessage, true);
}

class MidiInstance : public SoLoud::AudioSourceInstance
{
public:
    unsigned int getAudio(float* buffer, unsigned int samplesToRead, unsigned int bufferSize) override
    {
        m_interleaved.assign(samplesToRead * 2, 0.0f);
        {
            std::lock_guard<std::mutex> lock(s_songMutex);
            const bool system = systemMidi();
            // The music volume changed: the channels' volumes again
            if (system && s_sentGain != audioVolumeGain(g_settings.audio.musicVolume))
            {
                s_sentGain = audioVolumeGain(g_settings.audio.musicVolume);
                for (int channel = 0; channel < 16; channel++)
                    sendChannelVolume(channel);
            }
            if ((s_synth || system) && s_playing)
            {
                const double sampleMs = 1000.0 / mBaseSamplerate;
                for (unsigned int done = 0; done < samplesToRead;)
                {
                    const unsigned int block = (std::min)((unsigned int)TSF_RENDER_EFFECTSAMPLEBLOCK, samplesToRead - done);
                    s_songTime += block * sampleMs;
                    playMessagesDue();
                    if (!system)
                        tsf_render_float(s_synth, &m_interleaved[done * 2], (int)block, 0);
                    done += block;
                    // The end: once more from the start, or silence
                    if (!s_nextMessage)
                    {
                        if (s_loop && s_song)
                        {
                            resetChannels();
                            s_nextMessage = s_song;
                            s_songTime = 0.0;
                        }
                        else if (system || !tsf_active_voice_count(s_synth))
                        {
                            s_playing = false;
                        }
                    }
                }
            }
        }
        for (unsigned int i = 0; i < samplesToRead; i++)
        {
            buffer[i] = m_interleaved[i * 2];
            buffer[bufferSize + i] = m_interleaved[i * 2 + 1];
        }
        return samplesToRead;
    }

    bool hasEnded() override
    {
        return false;   // a stream that lasts the whole session
    }

private:
    std::vector<float> m_interleaved;
};

class MidiSource : public SoLoud::AudioSource
{
public:
    MidiSource()
    {
        mChannels = 2;
        mBaseSamplerate = (float)osystemAL_getSampleRate();
    }

    SoLoud::AudioSourceInstance* createInstance() override
    {
        return new MidiInstance();
    }
};

static MidiSource* s_source = nullptr;
static SoLoud::handle s_handle = 0;

// A synthesizer with soundfont `name` of SoundFonts, or with the one next to
// the program if empty; nullptr if it cannot be read
static tsf* loadSoundFont(const char* name)
{
    std::string path;
    tsf* synth = nullptr;
    if (name && name[0])
    {
        path = std::string(kSoundFontsFolder) + "/" + name;
        synth = tsf_load_filename(path.c_str());
    }
    else
    {
#ifdef __ANDROID__
        // Android: inside the app (its assets, android/app/build.gradle),
        // which SDL reads by its plain name
        path = kSoundFontName;
        size_t size = 0;
        if (void* data = SDL_LoadFile(kSoundFontName, &size))
        {
            synth = tsf_load_memory(data, (int)size);
            SDL_free(data);
        }
#else
        const char* base = SDL_GetBasePath();
        path = std::string(base ? base : "") + kSoundFontName;
        synth = tsf_load_filename(path.c_str());
#endif
    }
    if (!synth)
    {
        printf(MUSIC_WARN "The soundfont %s could not be read" CON_RESET "\n", path.c_str());
        return nullptr;
    }
    tsf_set_output(synth, TSF_STEREO_INTERLEAVED, osystemAL_getSampleRate(), 0.0f);
    printf(MUSIC_OK "MIDI music with the soundfont %s (%d Hz)\n", path.c_str(), osystemAL_getSampleRate());
    return synth;
}

// Puts `synth` in place of the one playing (and starts the stream the first
// time): the song goes on where it was, its channels as the song left them
static void closeSystemMidi();

static void useSynth(tsf* synth)
{
    tsf* old;
    {
        std::lock_guard<std::mutex> lock(s_songMutex);
        closeSystemMidi();
        old = s_synth;
        s_synth = synth;
        resetChannels();
        for (const tml_message* message = s_song; message && message != s_nextMessage; message = message->next)
            playMessage(*message, false);
    }
    if (old)
        tsf_close(old);
    if (!s_source)
    {
        s_source = new MidiSource();
        s_handle = osystemAL_playMusicSource(*s_source);
    }
}

// Windows' MIDI output (its default device, the MIDI mapper) in place of the
// synthesizer, its channels as the song left them; false if Windows has none.
// Called with s_songMutex held
static void closeSystemMidi()
{
#ifdef _WIN32
    if (!s_midiOut)
        return;
    silenceSystemMidi();
    midiOutReset(s_midiOut);
    midiOutClose(s_midiOut);
    s_midiOut = nullptr;
#endif
}

static bool useSystemMidi()
{
#ifdef _WIN32
    HMIDIOUT out = nullptr;
    const MMRESULT result = midiOutOpen(&out, MIDI_MAPPER, 0, 0, CALLBACK_NULL);
    if (result != MMSYSERR_NOERROR)
    {
        printf(MUSIC_WARN "Windows MIDI output could not be opened (error %u)" CON_RESET "\n", (unsigned)result);
        return false;
    }
    tsf* old;
    {
        std::lock_guard<std::mutex> lock(s_songMutex);
        closeSystemMidi();
        s_midiOut = out;
        old = s_synth;
        s_synth = nullptr;
        resetChannels();
        for (const tml_message* message = s_song; message && message != s_nextMessage; message = message->next)
            playMessage(*message, false);
    }
    if (old)
        tsf_close(old);
    if (!s_source)
    {
        s_source = new MidiSource();
        s_handle = osystemAL_playMusicSource(*s_source);
    }
    printf(MUSIC_OK "MIDI music to Windows' MIDI output\n");
    return true;
#else
    return false;
#endif
}

bool osystem_hasSystemMidi()
{
#ifdef _WIN32
    return midiOutGetNumDevs() > 0;
#else
    return false;
#endif
}

void osystem_silenceSystemMidi()
{
    std::lock_guard<std::mutex> lock(s_songMutex);
    silenceSystemMidi();
}

// The synthesizer and its stream, made the first time a song plays: with
// the player's soundfont, or the one that comes with the program if it
// cannot be read
static bool startSynth()
{
    if (s_synth || systemMidi())
        return true;
    if (!gSoloud)
        return false;
    if (strcmp(g_settings.audio.soundFont, kSystemMidiName) == 0 && useSystemMidi())
        return true;
    tsf* synth = strcmp(g_settings.audio.soundFont, kSystemMidiName) == 0 ? nullptr : loadSoundFont(g_settings.audio.soundFont);
    if (!synth && g_settings.audio.soundFont[0])
        synth = loadSoundFont("");
    if (!synth)
    {
        printf(MUSIC_WARN "No General MIDI soundfont: the music is silent" CON_RESET "\n");
        return false;
    }
    useSynth(synth);
    return true;
}

static std::vector<std::string> s_soundFonts;   // the last list read

int osystem_listSoundFonts()
{
    namespace fs = std::filesystem;
    s_soundFonts.clear();
    std::error_code error;
    fs::create_directories(kSoundFontsFolder, error);
    for (fs::directory_iterator it(kSoundFontsFolder, error), end; !error && it != end; it.increment(error))
    {
        std::string extension = it->path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return (char)tolower(c); });
        if (extension == ".sf2" && it->is_regular_file(error))
            s_soundFonts.push_back((const char*)it->path().filename().u8string().c_str());
    }
    std::sort(s_soundFonts.begin(), s_soundFonts.end());
    return (int)s_soundFonts.size();
}

const char* osystem_soundFontName(int index)
{
    return (index >= 0 && index < (int)s_soundFonts.size()) ? s_soundFonts[index].c_str() : "";
}

bool osystem_setSoundFont(const char* name)
{
    if (!gSoloud)
        return false;
    if (strcmp(name, kSystemMidiName) == 0)
        return useSystemMidi();
    tsf* synth = loadSoundFont(name);
    if (!synth)
        return false;
    useSynth(synth);
    return true;
}

bool osystem_playMidiMusic(const u8* midi, int size, bool loop)
{
    if (!startSynth())
        return false;
    tml_message* song = tml_load_memory(midi, size);
    if (!song)
    {
        printf(MUSIC_WARN "MIDI song could not be read (%d bytes)" CON_RESET "\n", size);
        return false;
    }
    tml_message* old;
    {
        std::lock_guard<std::mutex> lock(s_songMutex);
        old = s_song;
        resetChannels();
        s_song = song;
        s_nextMessage = song;
        s_songTime = 0.0;
        s_loop = loop;
        s_playing = true;
    }
    tml_free(old);
    return true;
}

void osystem_stopMidiMusic()
{
    tml_message* old;
    {
        std::lock_guard<std::mutex> lock(s_songMutex);
        old = s_song;
        s_song = nullptr;
        s_nextMessage = nullptr;
        s_playing = false;
        if (s_synth)
            tsf_note_off_all(s_synth);
        silenceSystemMidi();
    }
    tml_free(old);
}

bool osystem_isMidiMusicPlaying()
{
    std::lock_guard<std::mutex> lock(s_songMutex);
    return s_playing;
}

// Before the mixer shuts down (osystemAL.cpp)
void osystemAL_midiStop()
{
    if (gSoloud && s_source)
        gSoloud->stop(s_handle);
    delete s_source;
    s_source = nullptr;
    s_handle = 0;
    std::lock_guard<std::mutex> lock(s_songMutex);
    tml_free(s_song);
    s_song = nullptr;
    s_nextMessage = nullptr;
    s_playing = false;
    closeSystemMidi();
    if (s_synth)
        tsf_close(s_synth);
    s_synth = nullptr;
}
