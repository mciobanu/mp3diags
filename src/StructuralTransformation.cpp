/***************************************************************************
 *   MP3 Diags - diagnosis, repairs and tag editing for MP3 files          *
 *                                                                         *
 *   Copyright (C) 2009 by Marian Ciobanu                                  *
 *   ciobi@inbox.com                                                       *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License version 2 as     *
 *   published by the Free Software Foundation.                            *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/


#include  "StructuralTransformation.h"
#include  "MpegAudioRecovery.h"

#include  <iomanip>
#include  <locale>
#include  <sstream>

#include  "Helpers.h"
#include  "Mp3Manip.h"
#include  "MpegStream.h"
#include  "Id3V230Stream.h"
#include  "Id3V240Stream.h"
#include  "ApeStream.h"


using namespace std;
using namespace pearl;



//===============================================================================================================
//===============================================================================================================
//===============================================================================================================


// locates a frame that starts about 2 seconds before pos and is compatible with pAudio;
// if the stream is too short or such a frame can't be found, it returns pos;
// doesn't change the pointer for "in";
static streampos findNearMpegFrameAtLeft(streampos pos, istream& in, MpegStream* pAudio)
{
    StreamStateRestorer rst (in);

    streampos posRes (pos);
    in.seekg(pos);
    int nSize (pAudio->getBitrate()/8*2); // about 2 seconds
    if (posRes > nSize)
    {
        posRes -= nSize;
    }
    else
    {
        posRes = 0;
    }

    in.seekg(posRes);
    if (pAudio->findNextCompatFrame(in, pos))
    {
        posRes = in.tellg();
        return posRes;
    }
    return pos;
}


// locates a frame that starts about 2 seconds after pos and is compatible with pAudio;
// if the stream is too short or such a frame can't be found, it returns pos;
// doesn't change the pointer for "in";
static streampos findNearMpegFrameAtRight(streampos pos, istream& in, MpegStream* pAudio)
{
    StreamStateRestorer rst (in);

    streampos posRes (pos);
    in.seekg(pos);
    int nSize (pAudio->getBitrate()/8*2); // about 2 seconds
    posRes += nSize;
    if (posRes > getSize(in))
    {
        posRes = pos; // ttt3 perhaps should go a little farther
    }

    in.seekg(posRes);
    streampos posLimit (pos);
    posLimit += nSize*2;
    if (pAudio->findNextCompatFrame(in, posLimit))
    {
        posRes = in.tellg();
        return posRes;
    }
    return pos;
}




//===============================================================================================================
//===============================================================================================================
//===============================================================================================================



/*static*/ bool SingleBitRepairer::isUnknown(const DataStream* p)
{
    // UnknownDataStreamBase covers UnknownDataStream, BrokenDataStream, UnsupportedDataStream and TruncatedMpegDataStream, which is probably OK; doesn't matter much if it returns true for types that it shouldn't - there's just a small performance penalty
    return 0 != dynamic_cast<const UnknownDataStreamBase*>(p);
}

/*override*/ Transformation::Result SingleBitRepairer::apply(const Mp3Handler& h, const TransfConfig& transfConfig, const string& strOrigSrcName, string& strTempName)
{
    //CB_ASSERT(UnknownDataStreamBase::BEGIN_SIZE >= x)
    //if (strOrigSrcName in tmp or proc) throw; //ttt2
    const vector<DataStream*>& vpStreams (h.getStreams());
    for (int i = 0, n = cSize(vpStreams); i < n - 2; ++i)
    {
        DataStream* pDataStream (vpStreams[i]);
        MpegStream* pAudio (dynamic_cast<MpegStream*>(pDataStream));
        if (0 != pAudio)
        {
            UnknownDataStreamBase* pFrameToChange (dynamic_cast<UnknownDataStreamBase*>(vpStreams[i + 1]));
            if (0 != pFrameToChange)
            {
                for (int k = 0; k < 32; ++k)
                {
                    try
                    {
                        NoteColl notes (100);

                        char bfr [4];
                        const char* q (pFrameToChange->getBegin());
                        bfr[0] = q[0]; bfr[1] = q[1]; bfr[2] = q[2]; bfr[3] = q[3];
                        bfr[k / 8] ^= 1 << (k % 8);

                        MpegFrameBase frame (notes, pFrameToChange->getPos(), bfr);

                        if (pAudio->isCompatible(frame))
                        {
                            streampos posNewFrameEnd (frame.getPos());
                            posNewFrameEnd += frame.getSize();

                            int j (i + 1);
                            for (; j < n; ++j)
                            {
                                UnknownDataStreamBase* pLastReplacedFrame (dynamic_cast<UnknownDataStreamBase*>(vpStreams[j]));
                                if (0 == pLastReplacedFrame) { break; }
                                streampos posLastReplacedFrameEnd (pLastReplacedFrame->getPos());
                                posLastReplacedFrameEnd += pLastReplacedFrame->getSize();

                                if (posLastReplacedFrameEnd == posNewFrameEnd)
                                {
                                    //qDebug("found");

                                    ifstream_utf8 in (h.getName().c_str(), ios::binary);

                                    { // comp
                                        switch (transfConfig.getCompAction())
                                        {
                                        case TransfConfig::TRANSF_DONT_CREATE: break;
                                        case TransfConfig::TRANSF_CREATE:
                                            {
                                                streampos posCompBeg (findNearMpegFrameAtLeft(pFrameToChange->getPos(), in, pAudio));

                                                streampos posCompEnd (findNearMpegFrameAtRight(posLastReplacedFrameEnd, in, pAudio));

                                                in.seekg(posCompBeg);

                                                string strCompBefore;
                                                string strCompAfter;
                                                transfConfig.getCompNames(strOrigSrcName, getActionName(), strCompBefore, strCompAfter);
                                                { // tmp before
                                                    ofstream_utf8 out (strCompBefore.c_str(), ios::binary);
                                                    //partialCopy(in, out, 10000);
                                                    //appendFilePart(in, out, pos, 2*nHalfSize);
                                                    appendFilePart(in, out, posCompBeg, posCompEnd - posCompBeg);
                                                }

                                                { // tmp after
                                                    ofstream_utf8 out (strCompAfter.c_str(), ios::binary);
                                                    appendFilePart(in, out, posCompBeg, posCompEnd - posCompBeg);
                                                    out.seekp(pFrameToChange->getPos() - posCompBeg);
                                                    out.write(bfr, 4);
                                                }
                                            }
                                            break;

                                        default: CB_ASSERT (false);
                                        }
                                    }

                                    { // temp
                                        transfConfig.getTempName(strOrigSrcName, getActionName(), strTempName);
                                        ofstream_utf8 out (strTempName.c_str(), ios::binary);
                                        in.seekg(0);

                                        for (int i1 = 0; i1 < n; ++i1)
                                        {
                                            DataStream* q (vpStreams[i1]);
                                            q->copy(in, out);
                                        }

                                        out.seekp(pFrameToChange->getPos());
                                        out.write(bfr, 4);
                                        CB_CHECK (out, WriteError);
                                    }

                                    return CHANGED;
                                }
                                if (posLastReplacedFrameEnd > posNewFrameEnd) { break; }
                            }
                        }

                    }
                    catch (const MpegFrameBase::NotMpegFrame&)
                    {
                    }
                }
            }
        }

        /*BrokenMpegDataStream* pBroken (dynamic_cast<BrokenMpegDataStream*>(pDataStream));
        UnknownDataStream* pUnknown (dynamic_cast<UnknownDataStream*>(pDataStream));
        TruncatedMpegDataStream* pTruncated (dynamic_cast<TruncatedMpegDataStream*>(pDataStream));*/
    }

    return NOT_CHANGED;
}



//================================================================================================================================
//================================================================================================================================
//================================================================================================================================


namespace
{
unsigned audioBits(const string& data, size_t byte, int bit, int count)
{
    unsigned result (0);
    for (int i = 0; i < count; ++i)
    {
        result = (result << 1) | ((static_cast<unsigned char>(data[byte + (bit + i)/8]) >> (7 - (bit + i)%8)) & 1);
    }
    return result;
}

void setAudioBits(string& data, size_t bit, int count, unsigned value)
{
    for (int i = 0; i < count; ++i)
    {
        const unsigned mask (1u << (7 - (bit + i)%8));
        char& byte (data[(bit + i)/8]);
        byte = (static_cast<unsigned char>(byte) & ~mask) | (((value >> (count - i - 1)) & 1) ? mask : 0);
    }
}

// Header fields which must remain constant in this CBR repair. Padding, mode
// extension, copyright, original and emphasis need not be constant.
bool matchesAudioGrid(const string& data, size_t pos, const MpegFrame& model, int padding)
{
    const unsigned char* h (reinterpret_cast<const unsigned char*>(model.getHeader()));
    const unsigned char* p (reinterpret_cast<const unsigned char*>(data.data() + pos));
    return p[0] == h[0] && p[1] == h[1] && (p[2] & 0xfc) == (h[2] & 0xfc)
        && ((p[2] >> 1) & 1) == padding && (p[3] & 0xc0) == (h[3] & 0xc0);
}

bool invalidAudioHeader(const string& data, size_t pos)
{
    try
    {
        NoteColl notes (10);
        MpegFrameBase frame (notes, static_cast<streampos>(pos), data.data() + pos);
    }
    catch (const MpegFrameBase::NotMpegFrame&) { return true; }
    return false;
}
}

/*override*/ Transformation::Result UnreadableAudioFrameRecoverer::apply(const Mp3Handler& h, const TransfConfig& cfg, const string& strOrigSrcName, string& strTempName)
{
    m_strLogDetails.clear();
    const vector<DataStream*>& streams (h.getStreams());
    const MpegFrame* model (0);
    streamoff audioStart (-1);
    for (size_t i = 0; i < streams.size(); ++i)
    {
        MpegStream* audio (dynamic_cast<MpegStream*>(streams[i]));
        if (audio || dynamic_cast<UnknownDataStreamBase*>(streams[i]))
        {
            if (audioStart < 0) { audioStart = streams[i]->getPos(); }
        }
        if (audio) { model = &audio->getFirstFrame(); break; }
    }
    if (!model || model->getLayer() != MpegFrame::LAYER3 || model->getCrcUsage()) { return NOT_CHANGED; }

    ifstream_utf8 in (h.getName().c_str(), ios::binary);
    const streamoff fileSize (getSize(in));
    CB_CHECK (in && fileSize > 0, InvalidInputFile);
    string data(static_cast<size_t>(fileSize), '\0');
    in.seekg(0);
    in.read(&data[0], data.size());
    CB_CHECK (in, InvalidInputFile);
    size_t audioEnd (data.size());
    if (audioEnd >= 128 && data.compare(audioEnd - 128, 3, "TAG") == 0) { audioEnd -= 128; }
    // Keep recognized trailing tags outside the frame grid, even when they are
    // not ID3v1. An unreadable/unknown remainder is still part of the analysis.
    for (size_t i = streams.size(); i > 0; --i)
    {
        DataStream* tail (streams[i - 1]);
        if (tail->getEnd() > static_cast<streampos>(audioEnd)) { continue; }
        if (tail->getEnd() != static_cast<streampos>(audioEnd) || dynamic_cast<MpegStreamBase*>(tail)
            || dynamic_cast<UnknownDataStreamBase*>(tail) || dynamic_cast<NullDataStream*>(tail)
            || dynamic_cast<UnreadableDataStream*>(tail)) { break; }
        audioEnd = static_cast<streamoff>(tail->getPos());
    }

    // DataBack substitutes exactly 512 bytes: a 32-byte message followed by
    // 480 bytes of EE. Require the complete pattern before declaring data lost.
    vector<unsigned char> erased(data.size(), 0);
    for (size_t pos = audioStart; (pos = data.find("***DataBack Read Error ", pos)) != string::npos; ++pos)
    {
        if (pos + 512 > audioEnd || data[pos + 31] != '\0') { continue; }
        bool valid (true), digit (false);
        for (size_t j = pos + 22; j < pos + 31; ++j)
        {
            if (data[j] >= '0' && data[j] <= '9') { digit = true; }
            else if (data[j] != ' ') { valid = false; }
        }
        for (size_t j = pos + 32; j < pos + 512; ++j)
        {
            if (static_cast<unsigned char>(data[j]) != 0xee) { valid = false; break; }
        }
        if (!valid || !digit) { continue; }
        fill(erased.begin() + pos, erased.begin() + pos + 512, 1);
    }

    // Recover the CBR padding phase using *all* surviving headers, including
    // isolated frames that the stream parser cannot classify as MPEG streams.
    const bool mpeg1 (model->getVersion() == MpegFrame::MPEG1);
    const int backBits (mpeg1 ? 9 : 8);
    const int descriptorSize (mpeg1 ? 59 : 63);
    const int granules (mpeg1 ? 2 : 1);
    const int numerator ((mpeg1 ? 144 : 72) * model->getBitrate());
    const int frequency (model->getFrequency());
    const int base (numerator / frequency);
    int a (numerator % frequency), b (frequency);
    while (a) { const int r (b % a); b = a; a = r; }
    const int period (frequency / b), step ((numerator % frequency) / b);
    vector<size_t> positions;
    vector<int> lengths;
    int matches (0);
    for (int phase = 0; phase < period; ++phase)
    {
        vector<size_t> trialPositions;
        vector<int> trialLengths;
        vector<size_t> invalidHeaders;
        size_t pos (audioStart);
        int accumulator (phase), confirmed (0);
        bool valid (true);
        while (pos < audioEnd)
        {
            accumulator += step;
            const int padding (accumulator / period);
            accumulator %= period;
            const int length (base + padding);
            if (audioEnd - pos < 4) { valid = false; break; }
            bool lostHeader (false);
            for (int j = 0; j < 4; ++j) { lostHeader |= erased[pos + j] != 0; }
            if (!lostHeader)
            {
                if (!matchesAudioGrid(data, pos, *model, padding))
                {
                    // A different VALID header can indicate VBR or a splice.
                    // Only syntactically invalid headers can be inferred here.
                    if (!invalidAudioHeader(data, pos)
                        || (data[pos + 3] & 0xc0) != (model->getHeader()[3] & 0xc0)) { valid = false; break; }
                    invalidHeaders.push_back(trialPositions.size());
                }
                else if (audioEnd - pos >= static_cast<size_t>(length)) { ++confirmed; }
            }
            trialPositions.push_back(pos);
            trialLengths.push_back(length);
            // A final incomplete frame can be replaced, but cannot establish a grid.
            if (audioEnd - pos < static_cast<size_t>(length)) { break; }
            pos += length;
        }
        if (!valid || confirmed < 10) { continue; }
        for (size_t j = 0; j < invalidHeaders.size(); ++j)
        {
            const size_t index (invalidHeaders[j]);
            // An unmarked invalid header needs intact neighboring anchors.
            // This also prevents wrong padding phases from passing by treating
            // long stretches of ordinary payload as damaged headers.
            if (index + 1 >= trialPositions.size()) { valid = false; break; }
            const size_t right (trialPositions[index + 1]);
            if (!matchesAudioGrid(data, right, *model, trialLengths[index + 1] - base)) { valid = false; break; }
            if (index > 0)
            {
                const size_t left (trialPositions[index - 1]);
                if (!matchesAudioGrid(data, left, *model, trialLengths[index - 1] - base)) { valid = false; break; }
            }
        }
        if (!valid) { continue; }
        ++matches;
        positions.swap(trialPositions);
        lengths.swap(trialLengths);
    }
    // Ambiguous or non-CBR boundaries must not be guessed.
    if (matches != 1) { return NOT_CHANGED; }

    const int channels (model->getChannelMode() == MpegFrame::SINGLE_CHANNEL ? 1 : 2);
    const int sideSize (model->getSideInfoSize());
    const int overhead (4 + sideSize);
    // Keep an immutable copy of the logical Layer III reservoir. A frame's
    // compressed audio can live in earlier frames' main-data slots.
    string payload;
    vector<size_t> payloadOffsets;
    vector<size_t> lostPayload(1, 0);
    string result (data);
    for (size_t i = 0; i < positions.size(); ++i)
    {
        const size_t pos (positions[i]);
        const size_t available (min(static_cast<size_t>(lengths[i]), audioEnd - pos));
        payloadOffsets.push_back(payload.size());
        for (int j = overhead; j < lengths[i]; ++j)
        {
            const bool lost (static_cast<size_t>(j) >= available || erased[pos + j]);
            payload += static_cast<size_t>(j) < available ? data[pos + j] : '\0';
            lostPayload.push_back(lostPayload.back() + (lost ? 1 : 0));
        }
        if (available < static_cast<size_t>(lengths[i])) { result.insert(audioEnd, lengths[i] - available, '\0'); }
    }
    string recoveredPayload (payload);
    for (size_t j = 0; j < payload.size(); ++j)
    {
        if (lostPayload[j + 1] != lostPayload[j]) { recoveredPayload[j] = '\0'; }
    }

    size_t recoveredFrames (0), partlyRecoveredFrames (0), silencedFrames (0);
    for (size_t i = 0; i < positions.size(); ++i)
    {
        const size_t pos (positions[i]);
        const int length (lengths[i]);
        const size_t available (min(static_cast<size_t>(length), audioEnd - pos));
        bool affected (available < static_cast<size_t>(length));
        for (size_t j = pos; j < pos + available; ++j) { affected |= erased[j] != 0; }
        const bool inferredHeader (!matchesAudioGrid(data, pos, *model, length - base));
        affected |= inferredHeader;
        const auto knownSideBits = [&](int bit, int count) {
            const size_t first (pos + 4 + bit/8), end (pos + 4 + (bit + count + 7)/8);
            if (end > pos + available) { return false; }
            for (size_t byte = first; byte < end; ++byte) { if (erased[byte]) { return false; } }
            return true;
        };
        const int firstGranule (mpeg1 ? 9 + (channels == 1 ? 5 : 3) + 4 * channels : 8 + channels);
        const auto restoreSilentWindow = [&](int unit) {
            const int switchBit (mpeg1 ? 33 : 38);
            int profile (firstGranule + descriptorSize*unit + switchBit);
            const auto validProfile = [&](int bit) {
                return knownSideBits(bit, 4) && (!audioBits(data, pos + 4, bit, 1)
                    || audioBits(data, pos + 4, bit + 1, 2) != 0);
            };
            if (!validProfile(profile) && channels == 2 && model->getChannelMode() == MpegFrame::JOINT_STEREO)
            {
                profile = firstGranule + descriptorSize*(unit ^ 1) + switchBit;
            }
            if (validProfile(profile) && audioBits(data, pos + 4, profile, 1))
            {
                // Zero spectral data still needs the original window shape.
                // In particular, libmad rejects mismatched joint-stereo block
                // types when only one channel was made silent.
                setAudioBits(result, (pos + 4)*8 + firstGranule + descriptorSize*unit + switchBit,
                    4, audioBits(data, pos + 4, profile, 4));
            }
        };
        bool lostHeader (false);
        for (int j = 0; j < 4; ++j) { lostHeader |= erased[pos + j] != 0; }
        if (lostHeader || inferredHeader)
        {
            result.replace(pos, 3, model->getHeader(), 3);
            result[pos + 2] = (result[pos + 2] & ~3) | ((length - base) << 1)
                | (erased[pos + 2] ? model->getHeader()[2] & 1 : data[pos + 2] & 1);
            // Mode extension selects MS/intensity coding and may vary per
            // frame. Preserve it whenever its byte survived.
            if (erased[pos + 3]) { result[pos + 3] = model->getHeader()[3]; }
        }
        if (!knownSideBits(0, backBits))
        {
            // Without the back-pointer there is no proven main-data boundary.
            fill(result.begin() + pos + 4, result.begin() + pos + overhead, '\0');
            for (int unit = 0; unit < granules*channels; ++unit) { restoreSilentWindow(unit); }
            ++silencedFrames;
            continue;
        }
        for (int bit = backBits; bit < sideSize*8; ++bit)
        {
            if (!knownSideBits(bit, 1)) { setAudioBits(result, (pos + 4)*8 + bit, 1, 0); }
        }

        const size_t payloadStart (payloadOffsets[i]);
        const size_t payloadEnd (payloadStart + length - overhead);
        const unsigned back (audioBits(data, pos + 4, 0, backBits));
        const long long begin ((static_cast<long long>(payloadStart) - back)*8);
        size_t dataLimit (payloadEnd);
        if (i + 1 < positions.size())
        {
            const size_t nextSide (positions[i + 1] + 4);
            const size_t backBytes ((backBits + 7)/8);
            bool nextKnown (nextSide + backBytes <= audioEnd);
            for (size_t byte = nextSide; nextKnown && byte < nextSide + backBytes; ++byte) { nextKnown &= erased[byte] == 0; }
            if (nextKnown)
            {
                const unsigned nextBack (audioBits(data, nextSide, 0, backBits));
                if (nextBack <= payloadOffsets[i + 1])
                {
                    const size_t nextStart (payloadOffsets[i + 1] - nextBack);
                    // A corrupt data length must not consume or overwrite
                    // reservoir bytes claimed by the following frame.
                    if (static_cast<long long>(nextStart)*8 >= max(0LL, begin)) { dataLimit = min(dataLimit, nextStart); }
                }
            }
        }
        long long cursor (begin);
        bool cursorKnown (true);
        const int unitCount (granules * channels);
        long long starts[4];
        unsigned sizes[4], keptSizes[4], keptPairs[4];
        bool readable[4], reduced[4];
        bool allReadable (true);
        for (int j = 0; j < unitCount; ++j)
        {
            starts[j] = cursor;
            const int descriptor (firstGranule + descriptorSize*j);
            const bool knownLength (knownSideBits(descriptor, 12));
            sizes[j] = knownLength ? audioBits(data, pos + 4, descriptor, 12) : 0;
            keptSizes[j] = sizes[j];
            keptPairs[j] = 0;
            reduced[j] = false;
            const int scfsiBit (9 + (channels == 1 ? 5 : 3) + (j%channels)*4);
            const bool shortBlock (mpeg1 && knownSideBits(descriptor, descriptorSize) && audioBits(data, pos + 4, descriptor + 33, 1)
                && audioBits(data, pos + 4, descriptor + 34, 2) == 2);
            const bool knownScfsi (!mpeg1 || j < channels || shortBlock || knownSideBits(scfsiBit, 4));
            string descriptorBits;
            if (knownSideBits(descriptor, descriptorSize))
            {
                for (int bit = 0; bit < descriptorSize; ++bit) { descriptorBits += audioBits(data, pos + 4, descriptor + bit, 1) ? '1' : '0'; }
            }
            const bool intensityRight (!mpeg1 && channels == 2 && j == 1
                && model->getChannelMode() == MpegFrame::JOINT_STEREO && (result[pos + 3] & 0x10));
            const unsigned scfsi (mpeg1 && knownSideBits(scfsiBit, 4) ? audioBits(data, pos + 4, scfsiBit, 4) : 0);
            const bool knownDescriptor (cursorKnown && knownScfsi && !descriptorBits.empty()
                && MpegAudioRecovery::validCodingParameters(descriptorBits, frequency, j/channels, scfsi, intensityRight));
            const long long end (cursor + sizes[j]);
            readable[j] = knownDescriptor && (sizes[j] == 0 || (cursor >= 0 && end <= static_cast<long long>(dataLimit)*8
                && lostPayload[(end + 7)/8] == lostPayload[cursor/8]));
            if (knownDescriptor && !readable[j] && cursor >= 0 && cursor < static_cast<long long>(dataLimit)*8)
            {
                // A Huffman stream can be safely shortened only at a complete
                // codeword (including its linbits and signs), after scalefactors.
                unsigned prefix (0);
                const unsigned limit (min(static_cast<unsigned long long>(sizes[j]), static_cast<unsigned long long>(dataLimit)*8 - cursor));
                while (prefix < limit)
                {
                    const size_t byte ((cursor + prefix)/8);
                    if (lostPayload[byte + 1] != lostPayload[byte]) { break; }
                    ++prefix;
                }
                const MpegAudioRecovery::PrefixResult recovered (MpegAudioRecovery::recoverPrefix(payload, cursor, descriptorBits,
                    prefix, model->getFrequency(), j/channels, scfsi, intensityRight));
                if (recovered.possible)
                {
                    readable[j] = true;
                    reduced[j] = true;
                    keptSizes[j] = recovered.usedBits;
                    keptPairs[j] = recovered.bigValues;
                }
            }
            if (knownLength && cursorKnown) { cursor = end; }
            else { cursorKnown = false; }
        }
        // Propagate dependencies twice: dropping an intensity-stereo component
        // can also invalidate scalefactor reuse in the second granule.
        for (int pass = 0; pass < 2; ++pass)
        {
            for (int ch = 0; mpeg1 && ch < channels; ++ch)
            {
                const int scfsi (9 + (channels == 1 ? 5 : 3) + ch*4);
                if (!readable[ch] && knownSideBits(scfsi, 4) && audioBits(data, pos + 4, scfsi, 4)) { readable[ch + channels] = false; }
            }
            if (channels == 2 && model->getChannelMode() == MpegFrame::JOINT_STEREO && (result[pos + 3] & 0x10))
            {
                for (int gr = 0; gr < granules; ++gr)
                {
                    // The unchanged right spectrum fixes the original intensity
                    // band boundary. A reduced right spectrum cannot prove it.
                    if (!readable[gr*2] || !readable[gr*2 + 1] || reduced[gr*2 + 1])
                    { readable[gr*2] = readable[gr*2 + 1] = false; }
                }
            }
        }
        for (int j = 0; j < unitCount; ++j) { allReadable &= readable[j] && !reduced[j]; }
        if (allReadable)
        {
            if (affected) { ++recoveredFrames; }
            if (back > payloadStart) { setAudioBits(result, (pos + 4)*8, backBits, 0); }
            continue;
        }

        bool retainedAudio (false);
        for (int j = 0; j < unitCount; ++j) { retainedAudio |= readable[j] && keptSizes[j] > 0; }
        if (retainedAudio) { ++partlyRecoveredFrames; }
        else { ++silencedFrames; }

        // Repack only inside the original known data interval. This keeps the
        // positions of audio owned by every following frame unchanged.
        const size_t destBegin (static_cast<size_t>(max(0LL, begin)));
        const size_t destEnd (static_cast<size_t>(max(0LL, min(cursor, static_cast<long long>(dataLimit)*8))));
        size_t dest (destBegin);
        for (size_t bit = destBegin; bit < destEnd; ++bit) { setAudioBits(recoveredPayload, bit, 1, 0); }
        for (int j = 0; j < unitCount; ++j)
        {
            if (readable[j])
            {
                CB_CHECK (dest + keptSizes[j] <= destEnd, InvalidInputFile);
                for (unsigned bit = 0; bit < keptSizes[j]; ++bit)
                {
                    const size_t src (static_cast<size_t>(starts[j] + bit));
                    setAudioBits(recoveredPayload, dest++, 1, audioBits(payload, src/8, src%8, 1));
                }
                if (reduced[j])
                {
                    setAudioBits(result, (pos + 4)*8 + firstGranule + descriptorSize*j, 12, keptSizes[j]);
                    setAudioBits(result, (pos + 4)*8 + firstGranule + descriptorSize*j + 12, 9, keptPairs[j]);
                }
            }
            else
            {
                for (int bit = 0; bit < descriptorSize; ++bit) { setAudioBits(result, (pos + 4)*8 + firstGranule + descriptorSize*j + bit, 1, 0); }
                restoreSilentWindow(j);
            }
        }
        for (int ch = 0; mpeg1 && ch < channels; ++ch)
        {
            if (!readable[ch]) { setAudioBits(result, (pos + 4)*8 + 9 + (channels == 1 ? 5 : 3) + ch*4, 4, 0); }
        }
        const size_t newBack (dest == destBegin ? 0 : payloadStart - destBegin/8);
        CB_CHECK (newBack < (1u << backBits), InvalidInputFile);
        setAudioBits(result, (pos + 4)*8, backBits, newBack);
    }
    for (size_t i = 0; i < positions.size(); ++i)
    {
        result.replace(positions[i] + overhead, lengths[i] - overhead, recoveredPayload, payloadOffsets[i], lengths[i] - overhead);
    }

    if (result == data) { return NOT_CHANGED; }
    cfg.getTempName(strOrigSrcName, getActionName(), strTempName);
    ofstream_utf8 out (strTempName.c_str(), ios::binary);
    out.write(result.data(), result.size());
    CB_CHECK (out, WriteError);
    const double frameSeconds ((mpeg1 ? 1152.0 : 576.0) / frequency);
    ostringstream details;
    details.imbue(locale::classic());
    details << fixed << setprecision(3)
        << "recovered: " << recoveredFrames << " frames (" << recoveredFrames*frameSeconds << " s); "
        << "partly recovered: " << partlyRecoveredFrames << " frames (" << partlyRecoveredFrames*frameSeconds << " s); "
        << "silenced: " << silencedFrames << " frames (" << silencedFrames*frameSeconds << " s)";
    m_strLogDetails = details.str();
    return CHANGED_NO_RECALL;
}

/*override*/ Transformation::Result InnerNonAudioRemover::apply(const Mp3Handler& h, const TransfConfig& cfg, const std::string& strOrigSrcName, std::string& strTempName)
{
    setupDiscarded(h);
    Result eRes (GenericRemover::apply(h, cfg, strOrigSrcName, strTempName));
    return NOT_CHANGED == eRes ? NOT_CHANGED : CHANGED_NO_RECALL;
}


void InnerNonAudioRemover::setupDiscarded(const Mp3Handler& h)
{
    m_spStreamsToDiscard.clear();

    const vector<DataStream*>& vpStreams (h.getStreams());
    int nFirstAudioPos (-1);
    int nLastAudioPos (-1);

    for (int i = 0, n = cSize(vpStreams); i < n; ++i)
    {
        DataStream* pDataStream (vpStreams[i]);
//qDebug("%s", pDataStream->getDisplayName());
//?? probably want to remove garbage between vbri and audio, but definitely not the 16 bytes between xing and audio
        if (0 != dynamic_cast<MpegStream*>(pDataStream) || 0 != dynamic_cast<VbriStream*>(pDataStream))// ttt2 should consider these? : || 0 != dynamic_cast<XingStreamBase*>(pDataStream) || 0 != dynamic_cast<VbriStream*>(pDataStream)) // with them, there's a risk of destroying Xing headers created by Mp3Fixer
        {
            if (-1 == nFirstAudioPos)
            {
                nFirstAudioPos = i;
            }
            nLastAudioPos = i;
        }
    }

    if (nFirstAudioPos == nLastAudioPos) { return; }

    for (int i = nFirstAudioPos + 1; i < nLastAudioPos; ++i)
    {
        if (0 == dynamic_cast<MpegStream*>(vpStreams[i]) && 0 == dynamic_cast<VbriStream*>(vpStreams[i]))
        {
            m_spStreamsToDiscard.insert(vpStreams[i]);
        }
    }
}
/*
ttt2 see about unsynch audio (when some frames use data from other frames - bit reservoirs)

diagram at http://www.hydrogenaudio.org/forums/index.php?showtopic=36445&pid=321867&mode=threaded&start=#entry321867

http://www.hydrogenaudio.org/forums/index.php?showtopic=35654&st=25&p=354991&#entry354991
http://www.hydrogenaudio.org/forums/lofiversion/index.php/t42194.html http://www.hydrogenaudio.org/forums/index.php?showtopic=38510&pid=347136&mode=threaded&start=0#entry347136

the issue is that this is stored in the "side info" area, which is poorly documented, the main way to figure out what's going on being to look at working code;

so it's probably not worth the bother; something that could probably be done is to remove some/most of the "truncated audio" notes, where the last frame only uses the beginning of the area; still, padding with 0 is probably better, as most stand-alone taggers shoudln't care about side info, and probably just expect a full frame;

note that inserting a blank frame before a cut duesn't really solve the warning in mplayer about being unable to rewind, because the side info needs to be modified in the affected frames
*/



/*override*/ bool InnerNonAudioRemover::matches(DataStream* p) const
{
    bool b (m_spStreamsToDiscard.count(p) > 0);
    CB_ASSERT (!b || (0 == dynamic_cast<MpegStream*>(p) && 0 == dynamic_cast<VbriStream*>(p)));
    return b;
}



//================================================================================================================================
//================================================================================================================================
//================================================================================================================================




/*override*/ Transformation::Result GenericRemover::apply(const Mp3Handler& h, const TransfConfig& transfConfig, const std::string& strOrigSrcName, std::string& strTempName)
{
    const vector<DataStream*>& vpStreams (h.getStreams());
    bool bFoundMatch (false);

    for (int i = 0, n = cSize(vpStreams); i < n; ++i)
    {
        if (matches(vpStreams[i]))
        {
            bFoundMatch = true;
            break;
        }
    }

    if (!bFoundMatch)
    {
        return NOT_CHANGED;
    }

//ttt2 see InnerNonAudioRemover: Lambo has an error in mplayer, because of bit reservoir

    ifstream_utf8 in (h.getName().c_str(), ios::binary);

    { // comp
        switch (transfConfig.getCompAction())
        {
        case TransfConfig::TRANSF_DONT_CREATE: break;
        case TransfConfig::TRANSF_CREATE:
            {
                in.seekg(0);

                for (int i = 0, n = cSize(vpStreams); i < n; ++i)
                {
                    DataStream* p (vpStreams[i]);

                    if (matches(p))
                    {
                        MpegStream* pPrevAudio (i > 0 ? dynamic_cast<MpegStream*>(vpStreams[i - 1]) : 0);
                        MpegStream* pNextAudio (i < n - 1 ? dynamic_cast<MpegStream*>(vpStreams[i + 1]) : 0);

                        string strCompBefore;
                        string strCompAfter;
                        transfConfig.getCompNames(strOrigSrcName, getActionName(), strCompBefore, strCompAfter);

                        streampos posCompBeg (0 != pPrevAudio ? findNearMpegFrameAtLeft(pPrevAudio->getEnd(), in, pPrevAudio) : p->getPos());
                        streampos posCompEnd (0 != pNextAudio ? findNearMpegFrameAtRight(pNextAudio->getPos(), in, pNextAudio) : p->getEnd());

                        { // comp before
                            ofstream_utf8 out (strCompBefore.c_str(), ios::binary);
                            appendFilePart(in, out, posCompBeg, posCompEnd - posCompBeg);
                        }

                        { // comp after
                            if (0 != pPrevAudio || 0 != pNextAudio)
                            {
                                ofstream_utf8 out (strCompAfter.c_str(), ios::binary);
                                appendFilePart(in, out, posCompBeg, p->getPos() - posCompBeg);
                                appendFilePart(in, out, p->getEnd(), posCompEnd - p->getEnd());
                            }
                        }
                    }
                }
            }
            break;

        default: CB_ASSERT (false);
        }
    }

    { // temp
        transfConfig.getTempName(strOrigSrcName, getActionName(), strTempName);
        ofstream_utf8 out (strTempName.c_str(), ios::binary);
        in.seekg(0);

        for (int i = 0, n = cSize(vpStreams); i < n; ++i)
        {
            DataStream* pDataStream (vpStreams[i]);
            if (!matches(pDataStream))
            {
                //qDebug("copying %d for %s", (int)pDataStream->getSize(), pDataStream->getDisplayName());
                pDataStream->copy(in, out);
            }
            /*else
            {
                qDebug("skipping %d for %s", (int)pDataStream->getSize(), pDataStream->getDisplayName());
            }*/
        }
    }

    return CHANGED; // CHANGED_NO_RECALL would be ok in some cases but it's hard to tell when
}


/*override*/ bool UnknownDataStreamRemover::matches(DataStream* p) const { return 0 != dynamic_cast<UnknownDataStream*>(p); }
/*override*/ bool BrokenDataStreamRemover::matches(DataStream* p) const { return 0 != dynamic_cast<BrokenDataStream*>(p); }
/*override*/ bool UnsupportedDataStreamRemover::matches(DataStream* p) const { return 0 != dynamic_cast<UnsupportedDataStream*>(p); }
/*override*/ bool TruncatedMpegDataStreamRemover::matches(DataStream* p) const { return 0 != dynamic_cast<TruncatedMpegDataStream*>(p); }
/*override*/ bool NullStreamRemover::matches(DataStream* p) const { return 0 != dynamic_cast<NullDataStream*>(p); }

/*override*/ bool BrokenId3V2Remover::matches(DataStream* pDataStream) const
{
    BrokenDataStream* p (dynamic_cast<BrokenDataStream*>(pDataStream));
    if (0 == p) { return false; }
    string strBaseName (p->getBaseName());
    return strBaseName == Id3V230Stream::getClassDisplayName() || strBaseName == Id3V240Stream::getClassDisplayName();
}

/*override*/ bool UnsupportedId3V2Remover::matches(DataStream* pDataStream) const
{
    UnsupportedDataStream* p (dynamic_cast<UnsupportedDataStream*>(pDataStream));
    if (0 == p) { return false; }
    string strBaseName (p->getBaseName());
    return strBaseName == Id3V2StreamBase::getClassDisplayName();
}


/*override*/ bool MultipleId3StreamRemover::matches(DataStream* p) const
{
    return m_spStreamsToDiscard.count(p) > 0;
}

void MultipleId3StreamRemover::setupDiscarded(const Mp3Handler& h)
{
    m_spStreamsToDiscard.clear();
    vector<DataStream*> v1, v2;

    const vector<DataStream*>& vpStreams (h.getStreams());
    for (int i = 0, n = cSize(vpStreams); i < n; ++i)
    {
        DataStream* p (vpStreams[i]);
        if (0 != dynamic_cast<Id3V2StreamBase*>(p))
        {
            v2.push_back(p);
        }

        if (0 != dynamic_cast<Id3V1Stream*>(p))
        {
            v1.push_back(p);
        }
    }

    if (cSize(v1) > 1)
    {
        m_spStreamsToDiscard.insert(v1.begin(), v1.end() - 1);
    }

    if (cSize(v2) > 1)
    {
        m_spStreamsToDiscard.insert(v2.begin() + 1, v2.end());
    }
}



/*override*/ bool MismatchedXingRemover::matches(DataStream* p) const
{
    return m_spStreamsToDiscard.count(p) > 0;
}

void MismatchedXingRemover::setupDiscarded(const Mp3Handler& h)
{
    m_spStreamsToDiscard.clear();

    const vector<DataStream*>& vpStreams (h.getStreams());
    for (int i = 0, n = cSize(vpStreams); i < n - 1; ++i)
    {
        XingStreamBase* pXing (dynamic_cast<XingStreamBase*>(vpStreams[i]));
        if (0 != pXing)
        {
            MpegStream* pAudio (dynamic_cast<MpegStream*>(vpStreams[i + 1]));
            if (0 != pAudio && pXing->getFrameCount() != pAudio->getFrameCount() && pXing->getFrameCount() != pAudio->getFrameCount() + 1)
            {
                m_spStreamsToDiscard.insert(pXing);
            }
        }
    }
}



/*override*/ bool XingLameCbrRemover::matches(DataStream* p) const
{
    return m_spStreamsToDiscard.count(p) > 0;
}

void XingLameCbrRemover::setupDiscarded(const Mp3Handler& h)
{
    m_spStreamsToDiscard.clear();
    XingStreamBase* pXing (0);
    MpegStream* pMpegStream (0);

    const vector<DataStream*>& vpStreams (h.getStreams());
    for (int i = 0, n = cSize(vpStreams); i < n; ++i)
    {
        DataStream* p (vpStreams[i]);
        if (0 != dynamic_cast<XingStreamBase*>(p))
        {
            if (pXing != 0)
            { // 2 Xing headers; won't make any change
                return;
            }
            pXing = dynamic_cast<XingStreamBase*>(p);
        }

        if (0 != dynamic_cast<MpegStream*>(p))
        {
            if (pMpegStream != 0)
            { // 2 audio streams; won't make any change
                return;
            }
            pMpegStream = dynamic_cast<MpegStream*>(p);
        }
    }

    if (pXing != 0 && pMpegStream != 0 && !pMpegStream->isVbr())
    {
        m_spStreamsToDiscard.insert(pXing);
    }
}




/*override*/ bool Id3V1Remover::matches(DataStream* pDataStream) const
{
    Id3V1Stream* p (dynamic_cast<Id3V1Stream*>(pDataStream));
    return 0 != p;
}


/*override*/ bool ApeRemover::matches(DataStream* pDataStream) const
{
    ApeStream* p (dynamic_cast<ApeStream*>(pDataStream));
    return 0 != p;
}


/*override*/ bool NonAudioRemover::matches(DataStream* pDataStream) const
{
    MpegStream* p (dynamic_cast<MpegStream*>(pDataStream));
    return 0 == p;
}


/*override*/ bool XingRemover::matches(DataStream* pDataStream) const
{
    XingStream* p (dynamic_cast<XingStream*>(pDataStream));
    return 0 != p;
}


/*override*/ bool LameRemover::matches(DataStream* pDataStream) const
{
    LameStream* p (dynamic_cast<LameStream*>(pDataStream));
    return 0 != p;
}


//================================================================================================================================
//================================================================================================================================
//================================================================================================================================



/*override*/ Transformation::Result TruncatedAudioPadder::apply(const Mp3Handler& h, const TransfConfig& transfConfig, const string& strOrigSrcName, string& strTempName)
{
    const vector<DataStream*>& vpStreams (h.getStreams());
    ifstream_utf8 in (h.getName().c_str(), ios::binary);
    for (int i = 0, n = cSize(vpStreams); i < n; ++i)
    {
        TruncatedMpegDataStream* pTruncStream (dynamic_cast<TruncatedMpegDataStream*>(vpStreams[i]));
        if (0 != pTruncStream)
        {
            int nPaddingSize (pTruncStream->getExpectedSize() - pTruncStream->getSize());

            { // comp
                CB_ASSERT (i > 0); // !!! a stream can be "truncated audio" only if it follows another audio; even if the user is allowed to erase streams at will, after removing an audio stream and rescanning what was "truncated audio" will become something else (perhaps "broken audio")
                MpegStream* pAudio (dynamic_cast<MpegStream*>(vpStreams[i - 1]));

                CB_ASSERT (0 != pAudio);
                switch (transfConfig.getCompAction())
                {
                case TransfConfig::TRANSF_DONT_CREATE: break;
                case TransfConfig::TRANSF_CREATE:
                    {
                        streampos posCompBeg (findNearMpegFrameAtLeft(pTruncStream->getPos(), in, pAudio));

                        streampos posCompEnd (findNearMpegFrameAtRight(pTruncStream->getPos(), in, pAudio));
                        CB_ASSERT(posCompEnd >= pTruncStream->getPos());

                        in.seekg(posCompBeg);

                        string strCompBefore;
                        string strCompAfter;
                        transfConfig.getCompNames(strOrigSrcName, getActionName(), strCompBefore, strCompAfter);
                        { // tmp before
                            ofstream_utf8 out (strCompBefore.c_str(), ios::binary);
                            //partialCopy(in, out, 10000);
                            //appendFilePart(in, out, pos, 2*nHalfSize);
                            appendFilePart(in, out, posCompBeg, posCompEnd - posCompBeg);
                        }

                        { // tmp after
                            ofstream_utf8 out (strCompAfter.c_str(), ios::binary);
                            appendFilePart(in, out, posCompBeg, pTruncStream->getPos() - posCompBeg);
                            writeZeros(out, nPaddingSize);
                            appendFilePart(in, out, pTruncStream->getEnd(), posCompEnd - pTruncStream->getEnd());
                        }
                    }
                    break;

                default: CB_ASSERT (false);
                }
            }

            { // temp
                transfConfig.getTempName(strOrigSrcName, getActionName(), strTempName);
                ofstream_utf8 out (strTempName.c_str(), ios::binary);
                in.seekg(0);

                for (int i1 = 0; i1 < n; ++i1)
                {
                    DataStream* q (vpStreams[i1]);
                    q->copy(in, out);
                    if (q == pTruncStream)
                    {
                        writeZeros(out, nPaddingSize);
                    }
                }
            }

            return CHANGED;
        }
    }

    return NOT_CHANGED;
}


//================================================================================================================================
//================================================================================================================================
//================================================================================================================================

//ttt2 see how adding a Xing header affects gapless playing. split a VBR file


//ttt2 in a way this could take care of Xing headers for CBR streams as well, but it doesn't seem the best place to do it, especially as we ignore most of the data in the Lame header and "restoring a header" means just putting back byte count and frame count
Transformation::Result VbrRepairerBase::repair(const Mp3Handler& h, const TransfConfig& transfConfig, const std::string& strOrigSrcName, std::string& strTempName, bool bForceRebuild, bool bAcceptSelfInCount)
{
    const vector<DataStream*>& vpStreams (h.getStreams());
    ifstream_utf8 in (h.getName().c_str(), ios::binary);
    set<int> sVbriPos;
    int nAudioPos (-1);
    set<int> sXingPos;
    int n (cSize(vpStreams));
    int nXingPos (-1);
    XingStreamBase* pXingStreamBase (0);
    for (int i = 0; i < n; ++i)
    {
        MpegStream* pAudio (dynamic_cast<MpegStream*>(vpStreams[i]));
        if (0 != pAudio)
        {
            nAudioPos = i;
            break;
        }

        VbriStream* pVbriStream (dynamic_cast<VbriStream*>(vpStreams[i]));
        if (0 != pVbriStream)
        {
            sVbriPos.insert(i);
        }

        XingStreamBase* q (dynamic_cast<XingStreamBase*>(vpStreams[i]));
        if (0 != q)
        {
            sXingPos.insert(i);
            nXingPos = i;
            pXingStreamBase = q;
        }
    }

    if (-1 == nAudioPos) { return NOT_CHANGED; } // no audio
    MpegStream* pAudio (dynamic_cast<MpegStream*>(vpStreams[nAudioPos]));
    if (!pAudio->isVbr()) { return NOT_CHANGED; } // CBR audio

    bool bXingOk (1 == cSize(sXingPos) && 1 == sXingPos.count(nAudioPos - 1) && pXingStreamBase->matches(pAudio, bAcceptSelfInCount));
    if (!bForceRebuild && sVbriPos.empty() && bXingOk) { return NOT_CHANGED; } // exit if there's no VBRI and there's one matching Xing right before the audio


    bool bRepairMp3Fixer (false);
    bool bRemoveXing (true); // if true, existing headers are removed
    bool bAddXing (true); // if true, a header is added before the first Audio

    if (1 == cSize(sXingPos) && nXingPos < n - 2 && pXingStreamBase->isBrokenByMp3Fixer(vpStreams[nXingPos + 1], vpStreams[nXingPos + 2]))
    {
        // ttt2 see also http://www.kde-apps.org/content/show.php/Mp3Fixer?content=31539 for a bug that makes mp3fix.rb write its fix at a wrong address for mono files, but that's not going to be fixed now; at least don't try to fix this on mono files (or better: fix only stereo mpeg1 L III)

        bRemoveXing = bAddXing = false;
        bRepairMp3Fixer = true;
    }

    { // temp
        transfConfig.getTempName(strOrigSrcName, getActionName(), strTempName);
        ofstream_utf8 out (strTempName.c_str(), ios::binary);
        in.seekg(0);

        int i (0);
        for (; i < n; ++i)
        {
            DataStream* p (vpStreams[i]);
            if (0 != dynamic_cast<VbriStream*>(p))
            { // nothing to do; this gets discarded
            }
            else if (0 != dynamic_cast<XingStreamBase*>(p))
            {
                if (bRepairMp3Fixer)
                {
                    XingStreamBase* pXing (dynamic_cast<XingStreamBase*>(p));
                    MpegStream* pAudio (dynamic_cast<MpegStream*>(vpStreams[i + 2]));
                    CB_ASSERT(0 != pXing && 0 != pAudio); // that's what isBrokenByMp3Fixer() is about

                    int nOffs (pXing->getFirstFrame().getSideInfoSize() + MpegFrame::MPEG_FRAME_HDR_SIZE);

                    createXing(strOrigSrcName, pXing->getPos(), out, pXing->getFirstFrame(), pAudio->getFrameCount() + 1, pAudio->getSize() + pXing->getSize());

                    appendFilePart(in, out, p->getPos(), nOffs);
                    streampos pos (p->getPos());

/*#ifdef GENERATE_TOC //!!! Doesn't matter whether GENERATE_TOC is defined or not. Mp3Fixer broke the first audio frame by adding length info and no TOC (although it claims to add TOC as well). What we do here is create a new Xing header (by calling createXing()) and remove the 16 bytes Mp3Fixer added, to restore the first frame to an audio frame, the way it was before Mp3Fixer messed it up. It's up to createXing() to add TOC or not.
                    //const int nXingSize (16 + 100);
#else
                    const int nXingSize (16);
#endif*/

                    const int nMp3FixXingSize (16); // Mp3Fix always adds 16 bytes, because it doesn't use a TOC
                    pos += nMp3FixXingSize + nOffs;
                    appendFilePart(in, out, pos, p->getSize() - nOffs - nMp3FixXingSize);
                }
                else if (!bRemoveXing)
                {
                    p->copy(in, out);
                }
            }
            else if (0 != dynamic_cast<MpegStream*>(p))
            {
                if (bAddXing)
                {
                    dynamic_cast<MpegStream*>(p)->createXing(h.getName(), p->getPos(), out);
                }
                break;
            }
            else
            { // any other stream
                p->copy(in, out);
            }
        }

        for (; i < n; ++i)
        {
            DataStream* p (vpStreams[i]);
            p->copy(in, out);
        }
    }

    return CHANGED_NO_RECALL;
}



//================================================================================================================================
//================================================================================================================================
//================================================================================================================================

/*override*/ Transformation::Result VbrRepairer::apply(const Mp3Handler& h, const TransfConfig& transfConfig, const std::string& strOrigSrcName, std::string& strTempName)
{
    return repair(h, transfConfig, strOrigSrcName, strTempName, DONT_FORCE_REBUILD, true);
}

/*override*/ Transformation::Result VbrRebuilder::apply(const Mp3Handler& h, const TransfConfig& transfConfig, const std::string& strOrigSrcName, std::string& strTempName)
{
    return repair(h, transfConfig, strOrigSrcName, strTempName, FORCE_REBUILD, false);
}



//================================================================================================================================
//================================================================================================================================
//================================================================================================================================


//ttt2 https://sourceforge.net/projects/mp3diags/forums/forum/947206/topic/3389395?message=8033754  - remove Ape, Lyrics, ...

// email on Mon, 15 Mar 2010 - remove short audio streams
