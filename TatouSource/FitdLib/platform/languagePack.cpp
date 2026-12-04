///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// The game's data files and a language from the player's CD (see
// languagePack.h)
///////////////////////////////////////////////////////////////////////////////

#include "languagePack.h"
#include "consoleLog.h"
#include "fileNameCase.h"
#include "gameImage.h"
#include "userFolder.h"
#include "languageFolder.h"
#include "gameFolder.h"
#include "gameDisc.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>

namespace fs = std::filesystem;

extern "C" { extern char homePath[512]; }

static std::string s_folder;
static CdImage s_image;
static bool s_hasImage = false;
static ZipArchive s_pack;        // Time Gate: a language pack (Languages\<name>.language)
static bool s_hasPack = false;
static const char* s_imageFolder = kLanguageImageFolder;   // the language's folder in its image
static std::mutex s_cacheMutex;
static std::map<std::string, std::vector<unsigned char>> s_cache;   // files read from the language's image
static std::map<std::string, std::vector<unsigned char>> s_discCache;   // files read from the game's CD image

const std::string& languagePackFolder() { return s_folder; }

static bool pathExists(const std::string& path)
{
    std::error_code error;
    return fs::exists(fs::u8path(path), error);
}

bool selectLanguagePack(const std::string& language)
{
    s_folder.clear();
    s_hasImage = false;
    s_hasPack = false;
    s_imageFolder = kLanguageImageFolder;
    const char* name = languagePackName(language.c_str());
    if (!*name)
        return false;
    const std::string folder = matchFileCase(std::string(kLanguagesFolder) + "/" + name) + "/";
    const std::string pak = language + ".PAK";
    if (pathExists(matchFileCase(folder + pak)))
    {
        // Loose files: only if none of the ones it needs is missing, else
        // the game would mix its scripts with other objects (BUGS.md T48)
        const std::string missing = missingLanguageFiles(fs::u8path(folder), language, fs::u8path(homePath[0] ? homePath : "."));
        if (!missing.empty())
        {
            printf(MAIN_WARN "Language folder %s not used: it lacks %s\n", folder.c_str(), missing.c_str());
            return false;
        }
        s_folder = folder;
        return true;
    }
    if (!openLanguageImage(fs::u8path(folder), pak, s_image))
        return false;
    s_folder = folder;
    s_hasImage = true;
    int audioTracks = 0;
    for (const CdTrack& track : s_image.tracks())
        audioTracks += track.audio ? 1 : 0;
    printf(MAIN_OK "Language CD image: %s (%d files, %d audio tracks)\n", s_image.path().string().c_str(),
        s_image.fileCount(), audioTracks);
    return true;
}

bool selectTimeGateLanguagePack(const std::string& language)
{
    s_folder.clear();
    s_hasImage = false;
    s_hasPack = false;
    const char* name = timeGateLanguageFolder(language.c_str());
    if (!*name)
        return false;
    const std::string folder = matchFileCase(std::string(kLanguagesFolder) + "/" + name) + "/";
    if (!pathExists(folder))
    {
        // A language pack instead of the folder (languageFolder.h)
        if (openTimeGateLanguagePack(fs::u8path(folder.substr(0, folder.size() - 1)), s_pack))
        {
            s_folder = folder;
            s_hasPack = true;
            printf(MAIN_OK "Language pack: %s (%d files)\n", s_pack.path().string().c_str(), (int)s_pack.entries().size());
            return true;
        }
        printf(MAIN_WARN "Language folder %s not found: the installed language" CON_RESET "\n", folder.c_str());
        return false;
    }
    // Loose files, or the language's CD image as it came (BUGS.md G46)
    const char* inImage = kTimeGateImageFolder;
    if (!pathExists(matchFileCase(folder + "FRANCAIS.PAK")) && openTimeGateLanguageImage(fs::u8path(folder), s_image, &inImage))
    {
        s_folder = folder;
        s_hasImage = true;
        s_imageFolder = inImage;
        printf(MAIN_OK "Language CD image: %s (%d files)\n", s_image.path().string().c_str(), s_image.fileCount());
        return true;
    }
    const std::string missing = missingTimeGateLanguageFiles(fs::u8path(folder));
    if (!missing.empty())
    {
        printf(MAIN_WARN "Language folder %s not used: it lacks %s" CON_RESET "\n", folder.c_str(), missing.c_str());
        return false;
    }
    s_folder = folder;
    return true;
}

// Time Gate's videos are asked for as cd/TIMEGATE/ANn.MUX (the CD's folder
// copied): on the CD image they are in its TIMEGATE folder; the name in it,
// else nullptr
static const char* imageVideoName(const char* name)
{
    static const char prefix[] = "cd/TIMEGATE/";
    const size_t length = sizeof(prefix) - 1;
    for (size_t i = 0; i < length; i++)
        if (!name[i] || toupper((unsigned char)name[i]) != toupper((unsigned char)prefix[i]))
            return nullptr;
    return name + length;
}

// A file of the language's CD image or language pack, read once and kept;
// null if not there
static const std::vector<unsigned char>* imageFile(const char* name)
{
    if (s_hasPack ? s_pack.find(name) == nullptr : (!s_hasImage || !s_image.hasFile(s_imageFolder, name)))
        return nullptr;
    std::lock_guard<std::mutex> lock(s_cacheMutex);
    auto found = s_cache.find(name);
    if (found == s_cache.end())
    {
        std::vector<unsigned char> data;
        if (s_hasPack ? !s_pack.read(name, data) : !s_image.readFile(s_imageFolder, name, data))
            return nullptr;
        found = s_cache.emplace(name, std::move(data)).first;
    }
    return &found->second;
}

// Where a file the game asks for is on its CD image (the player's CD:
// gameFolder.h): the folder and the name in it; false if not there. Time
// Gate's videos are asked for as cd/TIMEGATE/ANn.MUX (the French CD keeps
// them with the game, in TIMEGATE) or as ANIM2D/ANn.SMK and
// ../ANIM2D/ANn.SMK (the Windows SVGA CD: ANIM2D next to KNIGHTS), and that
// CD has ITD_RESS.PAK and LISTHYB.PAK only in KNIGHTS/320 (BUGS.md G81).
// video: it is a video (read each time, not kept)
static bool discPlace(const char* name, std::string& folder, std::string& file, bool* video = nullptr)
{
    folder = gameImageFolder();
    if (folder.empty())
        return false;
    file = name;
    auto startsWith = [&](const char* prefix) {
        const size_t length = strlen(prefix);
        if (file.size() < length)
            return false;
        for (size_t i = 0; i < length; i++)
            if (toupper((unsigned char)file[i]) != toupper((unsigned char)prefix[i]))
                return false;
        return true;
    };
    bool isVideo = false;
    if (const char* inFolder = imageVideoName(name))
    {
        // In TIMEGATE, also on the Brazilian CD (its game in FILES, BUGS.md G84)
        file = inFolder;
        folder = kTimeGateImageFolder;
        isVideo = true;
    }
    else
    {
        for (const char* prefix : { "../ANIM2D/", "ANIM2D/" })
            if (startsWith(prefix))
            {
                file = file.substr(strlen(prefix));
                folder = kTimeGateDiscVideos;
                isVideo = true;
                break;
            }
    }
    if (video)
        *video = isVideo;
    if (gameImageHasFile(folder.c_str(), file.c_str()))
        return true;
    if (!isVideo && gameImageHasFile(folder.c_str(), ("320/" + file).c_str()))
    {
        file = "320/" + file;
        return true;
    }
    return false;
}

// A file of the game's CD image, read once and kept; null if not there
static const std::vector<unsigned char>* discFile(const char* name)
{
    std::string folder, file;
    if (!discPlace(name, folder, file))
        return nullptr;
    std::lock_guard<std::mutex> lock(s_cacheMutex);
    auto found = s_discCache.find(name);
    if (found == s_discCache.end())
    {
        std::vector<unsigned char> data;
        if (!gameImageReadFile(folder.c_str(), file.c_str(), data))
            return nullptr;
        found = s_discCache.emplace(name, std::move(data)).first;
    }
    return &found->second;
}

// A file of the game folder. Time Gate's Windows edition, from its CD as it
// is, has ITD_RESS.PAK and LISTHYB.PAK only in KNIGHTS\320 and \640 (its
// installer copies one pair): without them at the top, the 320 ones (the
// game draws in 320x200; the 640 pictures are shown over it, BUGS.md G76)
static std::string homeFile(const char* name)
{
    const std::string path = matchFileCase(std::string(homePath) + name);
    if (pathExists(path))
        return path;
    for (const char* lowResolution : { "ITD_RESS.PAK", "LISTHYB.PAK" })
    {
        bool same = strlen(name) == strlen(lowResolution);
        for (size_t i = 0; same && name[i]; i++)
            same = toupper((unsigned char)name[i]) == lowResolution[i];
        if (!same)
            continue;
        const std::string inFolder = matchFileCase(std::string(homePath) + "320/" + lowResolution);
        if (pathExists(inFolder))
            return inFolder;
    }
    return path;
}

bool dataFileExists(const char* name)
{
    if (!s_folder.empty() && (pathExists(matchFileCase(s_folder + name)) || imageFile(name)))
        return true;
    if (pathExists(homeFile(name)))
        return true;
    std::string folder, file;
    return discPlace(name, folder, file);
}

SoLoud::AudioSource* languagePackCreateTrack(int track)
{
    return s_hasImage ? createCdTrack(s_image, track) : nullptr;
}

bool DataFile::open(const char* name)
{
    close();
    // Loose in the language folder, else in its image, else in homePath, else
    // in the game's CD image
    if (!s_folder.empty())
    {
        const std::string loose = matchFileCase(s_folder + name);
        if (pathExists(loose))
        {
            m_file = fopen(loose.c_str(), "rb");
            return m_file != nullptr;
        }
        // A video of the image: read for this time only (they are big and
        // each plays once; kept, they would fill the phone's memory)
        const char* video = s_hasImage ? imageVideoName(name) : nullptr;
        // The videos are in TIMEGATE, also on the Brazilian CD (its game in FILES)
        if (video && s_image.hasFile(kTimeGateImageFolder, video) && s_image.readFile(kTimeGateImageFolder, video, m_own))
        {
            m_memory = &m_own;
            return true;
        }
        // A video (or its voice) of the language pack: the same, for this time only
        if (s_hasPack && imageVideoName(name) && s_pack.read(name, m_own))
        {
            m_memory = &m_own;
            return true;
        }
        if ((m_memory = imageFile(name)))
            return true;
    }
    m_file = fopen(homeFile(name).c_str(), "rb");
    if (m_file)
        return true;
    // A video of the game's CD: for this time only, as those of a language's
    std::string folder, file;
    bool video = false;
    if (discPlace(name, folder, file, &video) && video)
    {
        if (!gameImageReadFile(folder.c_str(), file.c_str(), m_own))
            return false;
        m_memory = &m_own;
        return true;
    }
    m_memory = discFile(name);
    return m_memory != nullptr;
}

void DataFile::seek(long offset, int origin)
{
    if (m_file)
    {
        fseek(m_file, offset, origin);
        return;
    }
    if (!m_memory)
        return;
    const long base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? m_position : (long)m_memory->size();
    m_position = base + offset;
}

size_t DataFile::read(void* buffer, size_t size)
{
    if (m_file)
        return fread(buffer, 1, size, m_file);
    if (!m_memory || m_position < 0 || (size_t)m_position >= m_memory->size())
        return 0;
    const size_t count = (std::min)(size, m_memory->size() - (size_t)m_position);
    memcpy(buffer, m_memory->data() + m_position, count);
    m_position += (long)count;
    return count;
}

long DataFile::size()
{
    if (m_memory)
        return (long)m_memory->size();
    if (!m_file)
        return 0;
    const long position = ftell(m_file);
    fseek(m_file, 0, SEEK_END);
    const long end = ftell(m_file);
    fseek(m_file, position, SEEK_SET);
    return end;
}

void DataFile::close()
{
    if (m_file)
        fclose(m_file);
    m_file = nullptr;
    m_memory = nullptr;
    m_position = 0;
    std::vector<unsigned char>().swap(m_own);
}
