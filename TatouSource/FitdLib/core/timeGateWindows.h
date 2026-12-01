///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Time Gate's Windows edition (the "SVGA" CD, Knight's Chase, 1996; BUGS.md
// G73) keeps in each CAMERAnn.PAK and CYMERAnn.PAK, camera by camera, what
// GOG's DOS edition has in other files. Entry 0 is a table (LSTCAMnn.INF):
// for each camera three numbers, the entry of its picture, how many masks
// follow it and the entry of its 2D animation (0 none). After each picture
// (CAMnnnnn.MCG, the same as GOG's) come its light (GRD\LGHTnnnn.GRD, GOG's
// LGHTffcc.GRD) and its masks (MSK\...\Mnnnnnnn.MSK, GOG's MKffcc00.PAK or
// NKffcc00.PAK: 10 for each room the camera sees). The game keeps calling
// each camera by its number; only reading the file uses these entries.
///////////////////////////////////////////////////////////////////////////////

#pragma once

struct TimeGateCameraEntries
{
    int picture = -1;     // the camera's picture
    int light = -1;       // its light (24 bytes for each room it sees)
    int firstMask = -1;   // its first mask
    int masks = 0;        // how many masks
    int animation = -1;   // its 2D animation (the parts of the picture that move), -1 none
};

// Where the pieces of a camera are in CAMERAnn or CYMERAnn of the Windows
// edition; false in GOG's edition (one picture per entry) or for a camera
// the file does not have
bool timeGateCameraEntries(const char* pakName, int camera, TimeGateCameraEntries& entries);

// The entry of a camera's picture in CAMERAnn or CYMERAnn: the camera
// itself, or where the Windows edition keeps it
int timeGateCameraPictureEntry(const char* pakName, int camera);

// How many cameras CAMERAnn or CYMERAnn has: its entries, or the cameras of
// the Windows edition's table
int timeGateCameraCount(const char* pakName);

// The game is Time Gate's Windows edition (its CAMERA00 has the table)
bool timeGateWindowsData();
