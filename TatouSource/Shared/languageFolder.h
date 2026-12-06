///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Other languages of AITD3 (GOG and Steam sell one at a time; Spanish only
// came on the original CD): a folder Languages\<name> in the working folder
// (Shared/userFolder.h), e.g. Languages\Spanish, holds either
// - loose files: the language PAK (ESPAGNOL.PAK) and the data files that go
//   with it (LISTSAMP.PAK, LISTLIFE.PAK and others, missingLanguageFiles; the
//   whole installed folder also works), and the CD tracks as
//   NN.ogg (track - 1, as in a copy of the data) or TrackNN.ogg (as GOG
//   names them), .wav or .mp3;
// - or the CD image: one .bin (or .img) with its .cue of the same name, for
//   the tracks; an .iso or a .bin without .cue has the files but no tracks.
// Time Gate's languages are folders of loose files the same way (UserData\TimeGate\Languages\Spanish...),
// over the installed edition: the files of that edition that are not the
// English ones (missingTimeGateLanguageFiles).
// Used by the game and the launcher. Header-only.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "cdImage.h"
#include "zipArchive.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

// The folder of AITD3's files on its CD
static const char* const kLanguageImageFolder = "INDARK3";
// Time Gate: the folder of the game on its CD (the French CD, BUGS.md G46),
// and where the Brazilian CD keeps it (its videos stay in TIMEGATE, G84)
static const char* const kTimeGateImageFolder = "TIMEGATE";
static const char* const kTimeGateImageFilesFolder = "FILES";

// The folder in Languages of a language, by the name of its PAK (ESPAGNOL:
// Spanish); empty if it is not one of the game's languages
inline const char* languagePackName(const char* languagePak)
{
    static const char* const names[][2] = {
        { "ENGLISH", "English" }, { "FRANCAIS", "French" }, { "ITALIANO", "Italian" },
        { "ESPAGNOL", "Spanish" }, { "DEUTSCH", "German" }, { "PORTUGUES", "Portuguese" },
    };
    for (const auto& name : names)
        if (strcmp(languagePak, name[0]) == 0)
            return name[1];
    return "";
}

// The CD image in a language folder whose INDARK3 folder (imageFolder) has
// the language PAK (e.g. "ESPAGNOL.PAK"), opened with its .cue if there is
// one; false if the folder has none
inline bool openLanguageImage(const std::filesystem::path& folder, const std::string& languagePak, CdImage& image,
                              const char* imageFolder = kLanguageImageFolder)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, ec))
    {
        std::string ext = entry.path().extension().string();
        for (char& c : ext)
            c = (char)tolower((unsigned char)c);
        if (ext != ".bin" && ext != ".img" && ext != ".iso")
            continue;
        fs::path cue = entry.path();
        cue.replace_extension(".cue");
        if (!fs::exists(cue, ec))
        {
            cue.replace_extension(".CUE");
            if (!fs::exists(cue, ec))
                cue.clear();
        }
        if (image.open(entry.path(), cue) && image.hasFile(imageFolder, languagePak))
            return true;
    }
    return false;
}

// A file in a folder, whatever the case of its name (Linux)
inline bool languageFileExists(const std::filesystem::path& folder, const char* name)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, ec))
    {
        const std::string file = entry.path().filename().string();
        if (file.size() != strlen(name))
            continue;
        bool same = true;
        for (size_t i = 0; i < file.size() && same; i++)
            same = toupper((unsigned char)file[i]) == toupper((unsigned char)name[i]);
        if (same)
            return true;
    }
    return false;
}

// AITD3: the language installed in a data folder, from its INDARK3.CFG
// (byte 3, in the order of AITD3.EXE's table of PAKs: 0 French, 1 English,
// 2 Spanish, 3 German, 4 Italian); empty if it cannot be told
inline std::string installedLanguageAITD3(const std::filesystem::path& gameData)
{
    static const char* const languages[] = { "FRANCAIS", "ENGLISH", "ESPAGNOL", "DEUTSCH", "ITALIANO" };
    FILE* file = nullptr;
    std::error_code ec;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(gameData, ec))
    {
        std::string name = entry.path().filename().string();
        for (char& c : name)
            c = (char)toupper((unsigned char)c);
        if (name == "INDARK3.CFG")
        {
#ifdef _WIN32
            file = _wfopen(entry.path().c_str(), L"rb");
#else
            file = fopen(entry.path().c_str(), "rb");
#endif
            break;
        }
    }
    if (!file)
        return std::string();
    unsigned char header[4] = {};
    const size_t read = fread(header, 1, sizeof(header), file);
    fclose(file);
    if (read != sizeof(header) || header[3] >= sizeof(languages) / sizeof(languages[0]))
        return std::string();
    return languages[header[3]];
}

// AITD3: what a folder of loose files of a language (its PAK's name, e.g.
// "FRANCAIS") lacks to be used over the data in gameData; empty if nothing.
// It needs its text PAK, the voices and sounds (LISTSAMP.PAK) and the
// scripts (LISTLIFE.PAK). The French version numbers its scripts otherwise
// than the others (its objects call them by number): between French and
// another language, the objects (OBJETS.ITD) go with the scripts (BUGS.md T48)
inline std::string missingLanguageFiles(const std::filesystem::path& folder, const std::string& languagePak,
    const std::filesystem::path& gameData)
{
    std::string installed = installedLanguageAITD3(gameData);
    if (installed.empty())
        installed = "ENGLISH";
    std::vector<std::string> needed = { languagePak + ".PAK", "LISTSAMP.PAK", "LISTLIFE.PAK" };
    if ((installed == "FRANCAIS") != (languagePak == "FRANCAIS"))
        needed.push_back("OBJETS.ITD");
    std::string missing;
    for (const std::string& name : needed)
    {
        if (languageFileExists(folder, name.c_str()))
            continue;
        if (!missing.empty())
            missing += ", ";
        missing += name;
    }
    return missing;
}

// Time Gate: its texts are FRANCAIS.PAK in every edition, so a language is
// told by the folder it comes from. The language the launcher gives for the
// installed one, with no language folder
static const char* const kTimeGateInstalledLanguage = "INSTALLED";

// Time Gate: the folder in Languages of a language, from the name the
// launcher gives it (the folder's name in capitals, e.g. "SPANISH": its
// texts are FRANCAIS.PAK in every language, so the PAK's names cannot tell
// them); empty if it is not one of the game's languages
inline const char* timeGateLanguageFolder(const char* language)
{
    static const char* const folders[] = { "English", "French", "Italian", "Spanish", "German", "Portuguese" };
    for (const char* folder : folders)
    {
        bool same = strlen(folder) == strlen(language);
        for (size_t i = 0; same && folder[i]; i++)
            same = toupper((unsigned char)folder[i]) == toupper((unsigned char)language[i]);
        if (same)
            return folder;
    }
    return "";
}

// Time Gate: the language of the edition in a data folder (its PAK's name,
// e.g. "ESPAGNOL"), from the size of its FRANCAIS.PAK (each GOG edition and
// the French CD have their own, Shared/knownEditions.h); empty if unknown
// The language of a FRANCAIS.PAK of this size; empty if unknown
inline std::string timeGateLanguageOfSize(uintmax_t size)
{
    static const struct { uintmax_t size; const char* language; } editions[] = {
        { 7278, "ENGLISH" }, { 7644, "ESPAGNOL" }, { 8328, "DEUTSCH" }, { 7548, "ITALIANO" }, { 7890, "FRANCAIS" },
        { 8499, "ESPAGNOL" },   // the Spanish Windows edition (timeGateWindowsEdition)
        { 8522, "ENGLISH" },    // the English Windows edition (BUGS.md G85)
        { 7359, "PORTUGUES" },  // the Brazilian CD (BUGS.md G84)
    };
    for (const auto& edition : editions)
        if (edition.size == size)
            return edition.language;
    return std::string();
}

// The same, for the game's CD image (its folder on the CD, Shared/gameDisc.h)
inline std::string installedLanguageTimeGate(const CdImage& image, const std::string& folder)
{
    const long long size = image.fileSize(folder, "FRANCAIS.PAK");
    return size < 0 ? std::string() : timeGateLanguageOfSize((uintmax_t)size);
}

inline std::string installedLanguageTimeGate(const std::filesystem::path& gameData)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(gameData, ec))
    {
        std::string name = entry.path().filename().string();
        for (char& c : name)
            c = (char)toupper((unsigned char)c);
        if (name != "FRANCAIS.PAK")
            continue;
        return timeGateLanguageOfSize(entry.file_size(ec));
    }
    return std::string();
}

// Time Gate's Windows edition (the "SVGA" CD, Knight's Chase, 1996; BUGS.md
// G72, G73): its CAMERA00.PAK starts with a table of its cameras
// (LSTCAM00.INF, 180 bytes), GOG's with a picture (64768 bytes). Its scripts
// are numbered otherwise than those of GOG's DOS edition, so the language
// packs, made from that one, cannot go over it (they mixed GOG's scripts with
// its objects and a new game went to a floor that does not exist): it plays
// in its own language, and keeps its own saves (BUGS.md G75)
inline bool timeGateWindowsEdition(const std::filesystem::path& gameData)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(gameData, ec))
    {
        std::string name = entry.path().filename().string();
        for (char& c : name)
            c = (char)toupper((unsigned char)c);
        if (name != "CAMERA00.PAK")
            continue;
        // A PAK: the place of each entry from byte 4; an entry: the size of
        // a block to skip, then its packed and its unpacked size
        std::ifstream file(entry.path(), std::ios::binary);
        auto read32 = [&](std::streamoff at) {
            unsigned char b[4] = {};
            file.seekg(at);
            file.read((char*)b, 4);
            return file ? (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24) : 0u;
        };
        const uint32_t first = read32(4);
        const uint32_t skip = first ? read32(first) : 0;
        const uint32_t unpacked = first ? read32(first + (skip ? skip : 4) + 4) : 0;
        return unpacked > 0 && unpacked < 64000;
    }
    return false;
}

// Time Gate: a language's CD image in its folder (the French CD as it came,
// .iso or .bin/.cue: the whole game in its TIMEGATE folder; the Brazilian CD,
// in FILES), with the texts, voices and scripts; false if there is none.
// gameFolder: where the game's files are on it
inline bool openTimeGateLanguageImage(const std::filesystem::path& folder, CdImage& image, const char** gameFolder = nullptr)
{
    for (const char* inImage : { kTimeGateImageFolder, kTimeGateImageFilesFolder })
        if (openLanguageImage(folder, "FRANCAIS.PAK", image, inImage)
            && image.hasFile(inImage, "SAMPLES.PAK") && image.hasFile(inImage, "LISTLIFE.PAK"))
        {
            if (gameFolder)
                *gameFolder = inImage;
            return true;
        }
    return false;
}

// Time Gate: a language in one file, a language pack: Languages\
// Spanish.language next to where its folder would be (a ZIP without
// compression, zipArchive.h; tools/makeTimeGateLanguagePack.py) with the
// files of a language folder: its texts, voices and scripts, its other data
// files, and its videos as cd/TIMEGATE/ANn.MUX, or only their voice as
// cd/TIMEGATE/ANn.ogg when the picture is the installed game's. Opened if
// it has the texts, the voices and the scripts; a folder comes first
inline bool openTimeGateLanguagePack(const std::filesystem::path& folder, ZipArchive& pack)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string wanted = folder.filename().string();
    for (const fs::directory_entry& entry : fs::directory_iterator(folder.parent_path(), ec))
    {
        std::string ext = entry.path().extension().string();
        for (char& c : ext)
            c = (char)tolower((unsigned char)c);
        if (ext != ".language" || entry.path().stem().string() != wanted || !entry.is_regular_file(ec))
            continue;
        if (!pack.open(entry.path()))
            return false;
        for (const char* name : { "FRANCAIS.PAK", "SAMPLES.PAK", "LISTLIFE.PAK" })
        {
            const ZipArchive::Entry* file = pack.find(name);
            if (!file || file->method != 0)
                return false;
        }
        return true;
    }
    return false;
}

// Time Gate: what a language folder lacks to be used over the installed
// data; empty if nothing. Its texts, its voices and its scripts (they call
// the voices and texts by number, which change from one language to another);
// the rest it has (fonts, objects, cameras, videos) is read over the data too.
// A CD image of the language counts as all of them (openTimeGateLanguageImage)
inline std::string missingTimeGateLanguageFiles(const std::filesystem::path& folder)
{
    std::string missing;
    if (!languageFileExists(folder, "FRANCAIS.PAK"))
    {
        CdImage image;
        if (openTimeGateLanguageImage(folder, image))
            return missing;
    }
    for (const char* name : { "FRANCAIS.PAK", "SAMPLES.PAK", "LISTLIFE.PAK" })
    {
        if (languageFileExists(folder, name))
            continue;
        if (!missing.empty())
            missing += ", ";
        missing += name;
    }
    return missing;
}
