///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Time Gate's Windows edition (see timeGateWindows.h)
///////////////////////////////////////////////////////////////////////////////

#include "common.h"
#include "consoleLog.h"
#include "timeGateWindows.h"

#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace
{
    const int kPictureSize = 64000;
    const int kTableEntrySize = 12;   // three 32-bit numbers a camera

    // Each PAK read once: its cameras' entries, empty for GOG's edition
    std::mutex s_mutex;
    std::map<std::string, std::vector<TimeGateCameraEntries>> s_tables;

    const std::vector<TimeGateCameraEntries>& table(const char* pakName)
    {
        auto found = s_tables.find(pakName);
        if (found != s_tables.end())
            return found->second;
        std::vector<TimeGateCameraEntries>& cameras = s_tables[pakName];
        if (g_gameId != TIMEGATE)
            return cameras;
        // GOG's edition starts with a picture; the Windows one with its table
        const int size = getPakSize(pakName, 0);
        if (size <= 0 || size >= kPictureSize || size % kTableEntrySize != 0)
            return cameras;
        char* data = loadPak(pakName, 0);
        if (!data)
            return cameras;
        const int entries = PAK_getNumFiles(pakName);
        for (int camera = 0; camera < size / kTableEntrySize; camera++)
        {
            u8* row = (u8*)data + camera * kTableEntrySize;
            const int picture = (int)READ_LE_U32(row);
            const int masks = (int)READ_LE_U32(row + 4);
            const int animation = (int)READ_LE_U32(row + 8);
            TimeGateCameraEntries pieces;
            if (picture > 0 && picture + 1 < entries)
            {
                pieces.picture = picture;
                pieces.light = picture + 1;
                pieces.firstMask = picture + 2;
                pieces.masks = (masks > 0 && picture + 2 + masks <= entries) ? masks : 0;
                pieces.animation = (animation > 0 && animation < entries) ? animation : -1;
            }
            cameras.push_back(pieces);
        }
        free(data);
        printf(MAIN_TAG "%s: Windows edition, %d cameras with their light and masks\n", pakName, (int)cameras.size());
        return cameras;
    }
}

bool timeGateCameraEntries(const char* pakName, int camera, TimeGateCameraEntries& entries)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    const std::vector<TimeGateCameraEntries>& cameras = table(pakName);
    if (camera < 0 || camera >= (int)cameras.size() || cameras[camera].picture < 0)
        return false;
    entries = cameras[camera];
    return true;
}

bool timeGateWindowsData()
{
    TimeGateCameraEntries entries;
    return timeGateCameraEntries("CAMERA00", 0, entries);
}

int timeGateCameraPictureEntry(const char* pakName, int camera)
{
    TimeGateCameraEntries entries;
    return timeGateCameraEntries(pakName, camera, entries) ? entries.picture : camera;
}

int timeGateCameraCount(const char* pakName)
{
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const std::vector<TimeGateCameraEntries>& cameras = table(pakName);
        if (!cameras.empty())
            return (int)cameras.size();
    }
    return (int)PAK_getNumFiles(pakName);
}
