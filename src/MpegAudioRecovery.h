/*
 * MP3 Diags MPEG-1/2/2.5 Layer III readable-prefix recovery.
 *
 * Huffman tables and decoding conventions are from the mpg123 project,
 * initially written by Michael Hipp, copyright 1995-2026 mpg123 contributors.
 * https://github.com/libsdl-org/mpg123/blob/master/src/libmpg123/layer3.c
 * https://github.com/libsdl-org/mpg123/blob/master/src/libmpg123/huffman.h
 * https://github.com/libsdl-org/mpg123/blob/master/src/libmpg123/init_layer3.h
 * https://github.com/libsdl-org/mpg123/blob/master/src/libmpg123/l3bandgain.h
 *
 * This file is free software under the GNU LGPL version 2.1, without warranty.
 * License: https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html
 * A copy is included in src/licences/lgpl-2.1.txt.
 * The containing MP3 Diags application remains subject to its GPL license.
 */
#ifndef MP3DIAGS_MPEGAUDIORECOVERY_H
#define MP3DIAGS_MPEGAUDIORECOVERY_H

#include <algorithm>
#include <cstddef>
#include <string>
#include "MpegHuffmanTables.h"

namespace MpegAudioRecovery
{
struct PrefixResult
{
    bool possible;
    unsigned usedBits;
    unsigned bigValues;
    unsigned spectralLines;
    unsigned nonzeroLines;
    unsigned scalefactorBits;
    bool complete;
    PrefixResult() : possible(false), usedBits(0), bigValues(0), spectralLines(0), nonzeroLines(0), scalefactorBits(0), complete(false) {}
};

namespace detail
{
inline unsigned descriptorValue(const std::string& bits, unsigned pos, unsigned count)
{
    unsigned result = 0;
    for (unsigned i = 0; i < count; ++i) { result = result*2 + (bits[pos + i] == '1' ? 1 : 0); }
    return result;
}

class PrefixBits
{
    const std::string& m_data;
    std::size_t m_start;
    unsigned m_limit;
public:
    unsigned pos;
    PrefixBits(const std::string& data, std::size_t start, unsigned limit) : m_data(data), m_start(start), m_limit(limit), pos(0) {}
    bool read(unsigned count, unsigned& result)
    {
        if (count > m_limit - pos) { return false; }
        result = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            const std::size_t bit = m_start + pos++;
            result = result*2 + ((static_cast<unsigned char>(m_data[bit/8]) >> (7 - bit%8)) & 1);
        }
        return true;
    }
    bool symbol(const short* tree, unsigned& value)
    {
        unsigned index = 0, bit;
        // Static ISO Huffman trees have fewer than 512 nodes. Every read is
        // bounded by the first erased bit, including escape/sign bits below.
        for (unsigned depth = 0; depth < 32; ++depth)
        {
            const int node = tree[index++];
            if (node >= 0) { value = static_cast<unsigned>(node); return true; }
            if (!read(1, bit)) { return false; }
            if (bit) { index += static_cast<unsigned>(-node); }
        }
        return false;
    }
};

inline unsigned scaleFactorBits(const std::string& descriptor, unsigned granule, unsigned scfsi)
{
    static const unsigned slen[2][16] = {
        {0,0,0,0,3,1,1,1,2,2,2,3,3,3,4,4},
        {0,1,2,3,0,1,2,3,1,2,3,1,2,3,2,3}
    };
    const unsigned compress = descriptorValue(descriptor, 29, 4);
    const unsigned a = slen[0][compress], b = slen[1][compress];
    const bool switched = descriptorValue(descriptor, 33, 1) != 0;
    const unsigned type = switched ? descriptorValue(descriptor, 34, 2) : 0;
    if (type == 2) { return 18*(a + b) - (descriptorValue(descriptor, 36, 1) ? a : 0); }
    if (!granule) { return 11*a + 10*b; }
    return ((scfsi & 8) ? 0 : 6*a) + ((scfsi & 4) ? 0 : 5*a)
        + ((scfsi & 2) ? 0 : 5*b) + ((scfsi & 1) ? 0 : 5*b);
}

// MPEG-2/2.5 encodes four scalefactor bit widths in a nine-bit value.
// Intensity stereo's right channel uses three different partitions and ignores
// the low bit here (that bit selects its intensity scale).
inline unsigned lsfScaleFactorBits(const std::string& descriptor, bool intensityStereo)
{
    unsigned value = descriptorValue(descriptor, 29, 9);
    unsigned widths[4] = {0, 0, 0, 0}, partition;
    if (intensityStereo)
    {
        value >>= 1;
        if (value < 180)
        {
            widths[0] = value/36; widths[1] = (value/6)%6; widths[2] = value%6;
            partition = 3;
        }
        else if (value < 244)
        {
            value -= 180;
            widths[0] = value/16; widths[1] = (value/4)%4; widths[2] = value%4;
            partition = 4;
        }
        else
        {
            value -= 244;
            widths[0] = value/3; widths[1] = value%3;
            partition = 5;
        }
    }
    else if (value < 400)
    {
        widths[0] = value/80; widths[1] = (value/16)%5; widths[2] = (value/4)%4; widths[3] = value%4;
        partition = 0;
    }
    else if (value < 500)
    {
        value -= 400;
        widths[0] = value/20; widths[1] = (value/4)%5; widths[2] = value%4;
        partition = 1;
    }
    else
    {
        value -= 500;
        widths[0] = value/3; widths[1] = value%3;
        partition = 2;
    }
    static const unsigned counts[3][6][4] = {
        {{6,5,5,5}, {6,5,7,3}, {11,10,0,0}, {7,7,7,0}, {6,6,6,3}, {8,8,5,0}},
        {{9,9,9,9}, {9,9,12,6}, {18,18,0,0}, {12,12,12,0}, {12,9,9,6}, {15,12,9,0}},
        {{6,9,9,9}, {6,9,12,6}, {15,18,0,0}, {6,15,12,0}, {6,12,9,6}, {6,18,9,0}}
    };
    const bool shortBlock = descriptorValue(descriptor, 38, 1) && descriptorValue(descriptor, 39, 2) == 2;
    const unsigned block = shortBlock ? (descriptorValue(descriptor, 41, 1) ? 2 : 1) : 0;
    unsigned result = 0;
    for (unsigned group = 0; group < 4; ++group) { result += widths[group]*counts[block][partition][group]; }
    return result;
}

inline bool validDescriptorInput(const std::string& descriptor, int granuleIndex, unsigned scfsi)
{
    const bool mpeg1 = descriptor.size() == 59;
    return (mpeg1 || descriptor.size() == 63) && descriptor.find_first_not_of("01") == std::string::npos
        && (granuleIndex == 0 || (mpeg1 && granuleIndex == 1)) && scfsi <= 15;
}

struct CodingRegions
{
    unsigned tables[3];
    unsigned region1, region2, ambiguousBoundary;
    CodingRegions() : region1(0), region2(0), ambiguousBoundary(576) {}
};

inline bool codingRegions(const std::string& descriptorBits, int frequency, CodingRegions& layout)
{
    const bool mpeg1 = descriptorBits.size() == 59;
    static const unsigned bands[9][23] = {
        {0,4,8,12,16,20,24,30,36,44,52,62,74,90,110,134,162,196,238,288,342,418,576},
        {0,4,8,12,16,20,24,30,36,42,50,60,72,88,106,128,156,190,230,276,330,384,576},
        {0,4,8,12,16,20,24,30,36,44,54,66,82,102,126,156,194,240,296,364,448,550,576},
        {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
        {0,6,12,18,24,30,36,44,54,66,80,96,114,136,162,194,232,278,332,394,464,540,576},
        {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
        {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
        {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
        {0,12,24,36,48,60,72,88,108,132,160,192,232,280,336,400,476,566,568,570,572,574,576}
    };
    const int rateIndex = mpeg1 ? (frequency == 44100 ? 0 : frequency == 48000 ? 1 : frequency == 32000 ? 2 : -1)
        : (frequency == 22050 ? 3 : frequency == 24000 ? 4 : frequency == 16000 ? 5
            : frequency == 11025 ? 6 : frequency == 12000 ? 7 : frequency == 8000 ? 8 : -1);
    if (rateIndex < 0) { return false; }
    const unsigned switchBit = mpeg1 ? 33 : 38;
    const bool switched = descriptorValue(descriptorBits, switchBit, 1) != 0;
    const bool mpeg25 = !mpeg1 && frequency <= 12000;
    if (switched)
    {
        if (descriptorValue(descriptorBits, switchBit + 1, 2) == 0) { return false; }
        layout.tables[0] = descriptorValue(descriptorBits, switchBit + 4, 5);
        layout.tables[1] = descriptorValue(descriptorBits, switchBit + 9, 5);
        layout.tables[2] = 0;
        const unsigned blockType = descriptorValue(descriptorBits, switchBit + 1, 2);
        const bool mixed = descriptorValue(descriptorBits, switchBit + 3, 1) != 0;
        if (mpeg25)
        {
            layout.region1 = bands[rateIndex][blockType == 2 && !mixed ? 6 : 8];
            // MPEG-2.5 is an extension with differing mixed-short splits in
            // deployed decoders (mpg123 versus FFmpeg). Retain only coefficients
            // decoded with the same codebook by both when their splits differ.
            if (blockType == 2 && mixed && layout.tables[0] != layout.tables[1])
                layout.ambiguousBoundary = std::min(layout.region1, frequency == 8000 ? 72u : 36u);
        }
        else { layout.region1 = mpeg1 || blockType == 2 ? 36 : 54; }
        layout.region2 = 576;
    }
    else
    {
        for (int i = 0; i < 3; ++i) { layout.tables[i] = descriptorValue(descriptorBits, switchBit + 1 + i*5, 5); }
        const unsigned r0 = descriptorValue(descriptorBits, switchBit + 16, 4);
        const unsigned r1 = descriptorValue(descriptorBits, switchBit + 20, 3);
        layout.region1 = bands[rateIndex][r0 + 1];
        layout.region2 = bands[rateIndex][std::min(22u, r0 + r1 + 2)];
    }

    return true;
}

inline bool parametersValid(const std::string& descriptor, const CodingRegions& layout,
    int granuleIndex, unsigned scfsi, bool intensityRight)
{
    const unsigned pairs = descriptorValue(descriptor, 12, 9);
    if (pairs > 288) { return false; }
    const unsigned coefficients = pairs*2;
    const unsigned starts[3] = {0, layout.region1, layout.region2};
    const unsigned ends[3] = {layout.region1, layout.region2, 576};
    for (unsigned region = 0; region < 3; ++region)
    {
        // Unused regions have no codes to decode. A reserved codebook in one
        // of those fields does not invalidate a readable earlier region.
        if (std::min(coefficients, ends[region]) > starts[region]
            && (layout.tables[region] == 4 || layout.tables[region] == 14)) { return false; }
    }
    const unsigned length = descriptorValue(descriptor, 0, 12);
    // mpg123 treats length zero as a silent unit and ignores scalefac_compress.
    if (length == 0) { return true; }
    const unsigned scaleBits = descriptor.size() == 59 ? scaleFactorBits(descriptor, granuleIndex, scfsi)
        : lsfScaleFactorBits(descriptor, intensityRight);
    return scaleBits <= length;
}

}

// Checks coding fields without inspecting Huffman payload values. Passing this
// check proves neither payload integrity nor the availability of reservoir data.
inline bool validCodingParameters(const std::string& descriptorBits, int frequency,
    int granuleIndex, unsigned scfsi, bool intensityRight = false)
{
    if (!detail::validDescriptorInput(descriptorBits, granuleIndex, scfsi)) { return false; }
    detail::CodingRegions layout;
    return detail::codingRegions(descriptorBits, frequency, layout)
        && detail::parametersValid(descriptorBits, layout, granuleIndex, scfsi, intensityRight);
}

// descriptorBits contains the original 59 (MPEG-1) or 63 (MPEG-2/2.5) bits for ONE channel
// granule, as characters '0'/'1'. readablePrefixBits ends before the first erased
// payload bit. Caller must verify descriptor/scalefactor-sharing dependencies.
// intensityStereo is true ONLY for an intensity-stereo frame's right channel;
// its MPEG-2/2.5 scalefactor partitions differ from the ordinary channel rules.
// A successful result retains only original, completely readable Huffman
// symbols. No suffix resynchronization or inferred spectral values are used.
// Copy usedBits from the original start, set part2_3_length=usedBits and
// big_values=bigValues. All other coding parameters must remain unchanged.
inline PrefixResult recoverPrefix(const std::string& payload, std::size_t startBit,
    const std::string& descriptorBits, unsigned readablePrefixBits, int frequency,
    int granuleIndex, unsigned scfsi, bool intensityStereo = false)
{
    PrefixResult result;
    const bool mpeg1 = descriptorBits.size() == 59;
    if (!detail::validDescriptorInput(descriptorBits, granuleIndex, scfsi)
        || startBit > payload.size()*8) { return result; }
    const unsigned originalBits = detail::descriptorValue(descriptorBits, 0, 12);
    const unsigned originalPairs = detail::descriptorValue(descriptorBits, 12, 9);
    if (originalPairs > 288) { return result; }
    const unsigned limit = static_cast<unsigned>(std::min<std::size_t>(
        std::min(originalBits, readablePrefixBits), payload.size()*8 - startBit));
    result.scalefactorBits = mpeg1 ? detail::scaleFactorBits(descriptorBits, granuleIndex, scfsi)
        : detail::lsfScaleFactorBits(descriptorBits, intensityStereo);
    if (result.scalefactorBits > limit) { return result; }

    detail::CodingRegions layout;
    if (!detail::codingRegions(descriptorBits, frequency, layout)
        || !detail::parametersValid(descriptorBits, layout, granuleIndex, scfsi, intensityStereo)) { return result; }
    detail::PrefixBits reader(payload, startBit, limit);
    reader.pos = result.scalefactorBits;
    result.usedBits = reader.pos;
    for (unsigned pair = 0; pair < originalPairs; ++pair)
    {
        const unsigned coefficient = pair*2;
        if (coefficient >= layout.ambiguousBoundary) { break; }
        const unsigned table = layout.tables[coefficient < layout.region1 ? 0 : coefficient < layout.region2 ? 1 : 2];
        unsigned symbol, dummy, nonzero = 0;
        if (!reader.symbol(detail::ht[table].table, symbol)) { break; }
        bool completeSymbol = true;
        for (int ch = 0; ch < 2; ++ch)
        {
            unsigned value = ch == 0 ? symbol >> 4 : symbol & 15;
            if (value == 15 && detail::ht[table].linbits)
            {
                unsigned extra;
                if (!reader.read(detail::ht[table].linbits, extra)) { completeSymbol = false; break; }
                value += extra;
            }
            if (value)
            {
                if (!reader.read(1, dummy)) { completeSymbol = false; break; }
                ++nonzero;
            }
        }
        if (!completeSymbol) { break; }
        result.bigValues = pair + 1;
        result.spectralLines = 2*(pair + 1);
        result.nonzeroLines += nonzero;
        result.usedBits = reader.pos;
    }
    if (result.bigValues == originalPairs)
    {
        const unsigned countTable = detail::descriptorValue(descriptorBits, mpeg1 ? 58 : 62, 1);
        while (result.spectralLines + 4 <= 576 && reader.pos < limit)
        {
            unsigned symbol, dummy, nonzero = 0;
            if (!reader.symbol(detail::htc[countTable].table, symbol)) { break; }
            bool completeSymbol = true;
            for (int i = 0; i < 4; ++i)
            {
                if ((symbol >> i) & 1)
                {
                    if (!reader.read(1, dummy)) { completeSymbol = false; break; }
                    ++nonzero;
                }
            }
            if (!completeSymbol) { break; }
            result.spectralLines += 4;
            result.nonzeroLines += nonzero;
            result.usedBits = reader.pos;
        }
    }
    result.possible = result.nonzeroLines != 0;
    // Reaching coefficient576 proves any missing suffix can only be stuffing.
    // Otherwise an erased Huffman suffix is still a loss of original spectrum.
    result.complete = result.possible && (result.spectralLines == 576
        || (limit == originalBits && result.usedBits == originalBits));
    return result;
}
}
#endif
