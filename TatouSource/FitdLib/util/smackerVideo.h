///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Reader of Smacker videos (.SMK, RAD Game Tools, 1994), written from the
// format's public description (MultimediaWiki, "Smacker"): the videos of
// Time Gate's Windows edition (ANIM2D\ANn.SMK, BUGS.md G72). A header, the
// size and kind of each frame, four Huffman trees for the pictures, then each
// frame: an optional palette change, the sound of each track and the picture
// as 4x4 blocks (skip, one colour, two colours, sixteen colours). Only
// version 2 (SMK2) pictures and 8-bit sound, the kinds these videos use.
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class SmackerVideo
{
public:
    SmackerVideo();
    ~SmackerVideo();

    // Reads the header of a whole .SMK file (kept by the reader). False if it
    // is not a Smacker video this reader knows
    bool open(std::vector<uint8_t> file);

    int width() const { return m_width; }
    int height() const { return m_height; }
    int frameCount() const { return m_frameCount; }
    // Frames per second
    double frameRate() const { return m_frameRate; }
    // Sound of track 0: samples per second (0 if none), unsigned 8-bit mono
    int soundRate() const { return m_soundRate; }

    // Decodes the next frame: its picture (pixels(), palette()) and its sound
    // of track 0, added to sound; without picture only the sound (much
    // faster). False after the last frame or on damaged data
    bool nextFrame(std::vector<uint8_t>& sound, bool picture = true);

    // Back to the first frame (the picture and the colours start black again)
    void rewind();

    // width x height colour numbers of the frame decoded last
    const uint8_t* pixels() const { return m_pixels.data(); }
    // Its 256 colours, 3 bytes each (red, green, blue, 0-255)
    const uint8_t* palette() const { return m_palette; }

    struct Tree;   // a Huffman tree of the pictures (smackerVideo.cpp)

private:
    std::vector<uint8_t> m_file;
    int m_width = 0, m_height = 0, m_frameCount = 0;
    double m_frameRate = 10.0;
    int m_soundRate = 0;
    bool m_soundCompressed = false;
    std::vector<uint32_t> m_frameSizes;
    std::vector<uint8_t> m_frameKinds;
    size_t m_firstFrameAt = 0;
    size_t m_nextFrameAt = 0;
    int m_nextFrame = 0;
    std::unique_ptr<Tree> m_map, m_colours, m_full, m_type;
    std::vector<uint8_t> m_pixels;
    uint8_t m_palette[768] = {};

    void readPalette(const uint8_t* data, size_t size);
    bool decodeSound(const uint8_t* data, size_t size, std::vector<uint8_t>& sound);
    void decodePicture(const uint8_t* data, size_t size);
};
