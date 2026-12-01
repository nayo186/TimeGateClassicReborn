///////////////////////////////////////////////////////////////////////////////
// Alone in the Dark: Classic Reborn
// Based on FITD by yaz0r and AloneInTheDarkReHaunted, released under GPL
//
// Reader of Smacker videos (see smackerVideo.h)
///////////////////////////////////////////////////////////////////////////////

#include "smackerVideo.h"

#include <cstring>

namespace
{

uint32_t read32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Smacker's bits: the lowest bit of each byte first
struct Bits
{
    const uint8_t* data = nullptr;
    size_t size = 0;      // in bytes
    size_t pos = 0;       // in bits

    Bits(const uint8_t* d, size_t s) : data(d), size(s) {}
    bool left() const { return pos < size * 8; }
    int bit()
    {
        if (!left())
        {
            pos++;   // past the end: zeros, the caller sees overrun()
            return 0;
        }
        const int b = (data[pos >> 3] >> (pos & 7)) & 1;
        pos++;
        return b;
    }
    uint32_t bits(int count)
    {
        uint32_t value = 0;
        for (int i = 0; i < count; i++)
            value |= (uint32_t)bit() << i;
        return value;
    }
    bool overrun() const { return pos > size * 8; }
};

// A small tree: 8-bit values. Nodes in a list; a leaf keeps its value, a node
// the places of its two children (bit 0, bit 1)
struct SmallTree
{
    struct Node { int zero = -1, one = -1; int value = 0; };
    std::vector<Node> nodes;

    // Its form in the bits: 1 = node (then its 0 branch and its 1 branch), 0 = leaf (then 8 bits)
    int build(Bits& bits, int depth)
    {
        const int index = (int)nodes.size();
        nodes.emplace_back();
        if (depth > 32 || bits.overrun())
            return index;
        if (bits.bit())
        {
            const int zero = build(bits, depth + 1);
            const int one = build(bits, depth + 1);
            nodes[index].zero = zero;
            nodes[index].one = one;
        }
        else
            nodes[index].value = (int)bits.bits(8);
        return index;
    }
    // A value: empty tree 0; a tree that is one leaf reads no bit
    int decode(Bits& bits) const
    {
        if (nodes.empty())
            return 0;
        int i = 0;
        while (nodes[i].zero >= 0)
            i = bits.bit() ? nodes[i].one : nodes[i].zero;
        return nodes[i].value;
    }
};

// A tree is in the bits when its first bit is 1; a 0 bit closes it
SmallTree readSmallTree(Bits& bits)
{
    SmallTree tree;
    if (bits.bit())
    {
        tree.build(bits, 0);
        bits.bit();
    }
    return tree;
}

const int kBlockRuns[64] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
    17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32,
    33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48,
    49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 128, 256, 512, 1024, 2048,
};

// A 6-bit colour level to 8 bits
uint8_t colourLevel(int v)
{
    v &= 0x3F;
    return (uint8_t)((v << 2) | (v >> 4));
}

} // namespace

// A tree of the pictures: 16-bit values made of a low and a high byte tree.
// Three of its leaves (the "escapes") are not values but the last three
// values decoded, which the frame keeps (all 0 at its start)
struct SmackerVideo::Tree
{
    struct Node { int zero = -1, one = -1; int value = 0; int recent = -1; };
    std::vector<Node> nodes;
    int recent[3] = { 0, 0, 0 };

    int build(Bits& bits, const SmallTree& low, const SmallTree& high, const int escapes[3], int depth)
    {
        const int index = (int)nodes.size();
        nodes.emplace_back();
        if (depth > 64 || bits.overrun())
            return index;
        if (bits.bit())
        {
            const int zero = build(bits, low, high, escapes, depth + 1);
            const int one = build(bits, low, high, escapes, depth + 1);
            nodes[index].zero = zero;
            nodes[index].one = one;
        }
        else
        {
            const int value = low.decode(bits) | (high.decode(bits) << 8);
            for (int k = 0; k < 3; k++)
                if (value == escapes[k])
                {
                    nodes[index].recent = k;
                    break;
                }
            nodes[index].value = value;
        }
        return index;
    }

    void reset()
    {
        recent[0] = recent[1] = recent[2] = 0;
    }

    int decode(Bits& bits)
    {
        if (nodes.empty())
            return 0;
        int i = 0;
        while (nodes[i].zero >= 0)
            i = bits.bit() ? nodes[i].one : nodes[i].zero;
        const int value = nodes[i].recent >= 0 ? recent[nodes[i].recent] : nodes[i].value;
        if (recent[0] != value)
        {
            recent[2] = recent[1];
            recent[1] = recent[0];
            recent[0] = value;
        }
        return value;
    }
};

namespace
{

// One of the four trees of the header: absent (a 0 bit: every value is 0) or
// its low byte tree, its high byte tree, the three escapes, the tree itself
// and a closing bit
std::unique_ptr<SmackerVideo::Tree> readBigTree(Bits& bits)
{
    std::unique_ptr<SmackerVideo::Tree> tree(new SmackerVideo::Tree());
    if (!bits.bit())
        return tree;
    const SmallTree low = readSmallTree(bits);
    const SmallTree high = readSmallTree(bits);
    int escapes[3];
    for (int& escape : escapes)
        escape = (int)bits.bits(16);
    tree->build(bits, low, high, escapes, 0);
    bits.bit();
    return tree;
}

} // namespace

SmackerVideo::SmackerVideo() = default;
SmackerVideo::~SmackerVideo() = default;

bool SmackerVideo::open(std::vector<uint8_t> file)
{
    m_file = std::move(file);
    const std::vector<uint8_t>& f = m_file;
    const size_t kHeader = 104;
    if (f.size() < kHeader || memcmp(f.data(), "SMK2", 4) != 0)
        return false;
    m_width = (int)read32(&f[4]);
    m_height = (int)read32(&f[8]);
    m_frameCount = (int)read32(&f[12]);
    const int32_t rate = (int32_t)read32(&f[16]);
    const uint32_t flags = read32(&f[20]);
    // Above 0: milliseconds a frame; below 0: hundredths of a millisecond
    m_frameRate = rate > 0 ? 1000.0 / rate : rate < 0 ? 100000.0 / -rate : 10.0;
    const uint32_t treesSize = read32(&f[52]);
    const uint32_t audio0 = read32(&f[72]);
    if ((audio0 & 0x40000000u) != 0 && (audio0 & 0x30000000u) == 0)   // data, 8-bit, mono
    {
        m_soundRate = (int)(audio0 & 0xFFFFFF);
        m_soundCompressed = (audio0 & 0x80000000u) != 0;
    }
    if (m_width <= 0 || m_height <= 0 || m_width > 4096 || m_height > 4096 || (m_width & 3) || (m_height & 3)
        || m_frameCount <= 0 || (flags & 6) != 0)   // interlaced or doubled lines: not these videos
        return false;
    // A "ring" video keeps one more frame (the first again) at the end
    const int stored = m_frameCount + ((flags & 1) ? 1 : 0);
    size_t at = kHeader;
    if (f.size() < at + (size_t)stored * 5 + treesSize)
        return false;
    m_frameSizes.resize(stored);
    for (int i = 0; i < stored; i++, at += 4)
        m_frameSizes[i] = read32(&f[at]) & ~3u;
    m_frameKinds.assign(f.begin() + at, f.begin() + at + stored);
    at += stored;

    Bits bits(&f[at], treesSize);
    m_map = readBigTree(bits);
    m_colours = readBigTree(bits);
    m_full = readBigTree(bits);
    m_type = readBigTree(bits);
    if (bits.overrun())
        return false;
    at += treesSize;

    m_firstFrameAt = at;
    rewind();
    return true;
}

void SmackerVideo::rewind()
{
    m_nextFrameAt = m_firstFrameAt;
    m_nextFrame = 0;
    m_pixels.assign((size_t)m_width * m_height, 0);
    memset(m_palette, 0, sizeof(m_palette));
}

// A palette change: the new colours from the frame's, kept (a run of them),
// copied from other places of the frame's palette or given (6 bits each)
void SmackerVideo::readPalette(const uint8_t* data, size_t size)
{
    uint8_t old[768];
    memcpy(old, m_palette, sizeof(old));
    size_t p = 0;
    int entry = 0;
    while (entry < 256 && p < size)
    {
        const int t = data[p++];
        if (t & 0x80)
            entry += (t & 0x7F) + 1;
        else if (t & 0x40)
        {
            if (p >= size)
                break;
            int from = data[p++];
            for (int n = (t & 0x3F) + 1; n > 0 && entry < 256 && from < 256; n--, entry++, from++)
                memcpy(&m_palette[entry * 3], &old[from * 3], 3);
        }
        else
        {
            if (p + 2 > size)
                break;
            m_palette[entry * 3 + 0] = colourLevel(t);
            m_palette[entry * 3 + 1] = colourLevel(data[p++]);
            m_palette[entry * 3 + 2] = colourLevel(data[p++]);
            entry++;
        }
    }
}

// Track 0's sound: unpacked size, then (packed) a flag of data, stereo,
// 16-bit, the tree of the steps, the first sample and a step for each of the
// others; or the samples as they are
bool SmackerVideo::decodeSound(const uint8_t* data, size_t size, std::vector<uint8_t>& sound)
{
    if (!m_soundCompressed)
    {
        sound.insert(sound.end(), data, data + size);
        return true;
    }
    if (size < 4)
        return false;
    const uint32_t samples = read32(data);
    Bits bits(data + 4, size - 4);
    if (!bits.bit())
        return true;   // no sound in this frame
    const bool stereo = bits.bit() != 0;
    const bool sixteen = bits.bit() != 0;
    if (stereo || sixteen || samples == 0 || samples > 1u << 24)
        return false;
    const SmallTree steps = readSmallTree(bits);
    int sample = (int)bits.bits(8);
    sound.push_back((uint8_t)sample);
    for (uint32_t i = 1; i < samples; i++)
    {
        sample += (int8_t)steps.decode(bits);
        sound.push_back((uint8_t)sample);
    }
    return !bits.overrun();
}

// The picture: blocks of 4x4 pixels, left to right and top to bottom; each
// kind of block (the type tree) comes with how many in a row
void SmackerVideo::decodePicture(const uint8_t* data, size_t size)
{
    Bits bits(data, size);
    m_map->reset();
    m_colours->reset();
    m_full->reset();
    m_type->reset();
    const int across = m_width / 4;
    const int blocks = across * (m_height / 4);
    const int stride = m_width;
    int block = 0;
    while (block < blocks && !bits.overrun())
    {
        const int type = m_type->decode(bits);
        int run = kBlockRuns[(type >> 2) & 0x3F];
        for (; run > 0 && block < blocks; run--, block++)
        {
            uint8_t* out = &m_pixels[(size_t)(block / across) * 4 * stride + (block % across) * 4];
            switch (type & 3)
            {
            case 2:   // stays as in the frame before
                break;
            case 1:   // sixteen colours: two at a time, the right pair of a row first
                for (int row = 0; row < 4; row++, out += stride)
                {
                    const int right = m_full->decode(bits);
                    out[2] = (uint8_t)right;
                    out[3] = (uint8_t)(right >> 8);
                    const int left = m_full->decode(bits);
                    out[0] = (uint8_t)left;
                    out[1] = (uint8_t)(left >> 8);
                }
                break;
            case 0:   // two colours and a map of which pixel has which
            {
                const int colours = m_colours->decode(bits);
                int map = m_map->decode(bits);
                const uint8_t high = (uint8_t)(colours >> 8), low = (uint8_t)colours;
                for (int row = 0; row < 4; row++, out += stride, map >>= 4)
                    for (int x = 0; x < 4; x++)
                        out[x] = (map & (1 << x)) ? high : low;
                break;
            }
            default:  // one colour, given with the type
                for (int row = 0; row < 4; row++, out += stride)
                    memset(out, type >> 8, 4);
                break;
            }
        }
    }
}

bool SmackerVideo::nextFrame(std::vector<uint8_t>& sound, bool picture)
{
    if (m_nextFrame >= m_frameCount)
        return false;
    const uint32_t frameSize = m_frameSizes[m_nextFrame];
    const uint8_t kind = m_frameKinds[m_nextFrame];
    if (m_nextFrameAt + frameSize > m_file.size())
        return false;
    const uint8_t* data = &m_file[m_nextFrameAt];
    size_t p = 0;
    // The palette change: its size in 4-byte units, that byte included
    if (kind & 1)
    {
        const size_t paletteSize = (size_t)data[0] * 4;
        if (paletteSize == 0 || paletteSize > frameSize)
            return false;
        readPalette(data + 1, paletteSize - 1);
        p = paletteSize;
    }
    // The sound of each of the 7 tracks it has: its size (these 4 bytes
    // included) and its data; only track 0 is kept
    for (int track = 0; track < 7; track++)
    {
        if (!(kind & (2 << track)))
            continue;
        if (p + 4 > frameSize)
            return false;
        const uint32_t length = read32(data + p);
        if (length < 4 || p + length > frameSize)
            return false;
        if (track == 0 && m_soundRate > 0)
            decodeSound(data + p + 4, length - 4, sound);
        p += length;
    }
    if (picture)
        decodePicture(data + p, frameSize - p);
    m_nextFrameAt += frameSize;
    m_nextFrame++;
    return true;
}
