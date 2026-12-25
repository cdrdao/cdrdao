/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 1998-2001  Andreas Mueller <andreas@daneb.de>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include <config.h>

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <atomic>
#include <filesystem>

#ifndef O_BINARY
#define O_BINARY 0
#endif

#ifdef HAVE_FLAC_SUPPORT
#include <FLAC/metadata.h>
#endif

#include "Msf.h"
#include "TrackData.h"
#include "log.h"
#include "util.h"

// creates an object representing a portion of an audio data file
TrackData::TrackData(const std::string &filename, long offset, unsigned long start,
                     unsigned long length)
{
    init(filename, offset, start, length);
}

TrackData::TrackData(const std::string &filename, unsigned long start, unsigned long length)
{
    init(filename, 0, start, length);
}

void TrackData::init(const std::string &filename, long offset, unsigned long start,
                     unsigned long length)
{
    if (filename.empty())
        return init(length);

    assert(offset >= 0);

    length_ = length;

    // Can't happen, must use other constructor in that case.
    assert(!filename.empty());

    if (filename == "-") {
        type_ = STDIN;
        fileType_ = RAW; // currently only raw data
        filename_ = "STDIN";
    } else {
        type_ = DATAFILE;

        filename_ = filename;
        fileType_ = audioFileType(filename_);
    }

    offset_ = offset;
    startPos_ = start;
    swapSamples_ = 0;
    mode_ = AUDIO;
    subChannelMode_ = SUBCHAN_NONE;
    audioCutMode_ = 1;
}

// creates an AUDIO mode object that contains constant zero data
TrackData::TrackData(unsigned long length)
{
    init(length);
}

void TrackData::init(unsigned long length)
{
    type_ = ZERODATA;
    mode_ = AUDIO;
    subChannelMode_ = SUBCHAN_NONE;
    audioCutMode_ = 1;

    fileType_ = RAW;
    startPos_ = 0;
    offset_ = 0;
    length_ = length;
    swapSamples_ = 0;
}

// creates an object that contains constant data with specified mode
TrackData::TrackData(Mode m, SubChannelMode sm, unsigned long length)
{
    init(m, sm, length);
}

void TrackData::init(Mode m, SubChannelMode sm, unsigned long length)
{
    type_ = ZERODATA;
    mode_ = m;
    subChannelMode_ = sm;
    audioCutMode_ = 0;

    fileType_ = RAW;
    startPos_ = 0;
    offset_ = 0;
    length_ = length;
    swapSamples_ = 0;
}

// creates a file object  with given mode
TrackData::TrackData(Mode m, SubChannelMode sm, const std::string &filename, long offset,
                     unsigned long length)
{
    init(m, sm, filename, offset, length);
}

void TrackData::init(Mode m, SubChannelMode sm, const std::string &filename, long offset,
                     unsigned long length)
{
    if (filename.empty())
        return init(m, sm, length);

    assert(offset >= 0);

    mode_ = m;
    subChannelMode_ = sm;
    audioCutMode_ = 0;

    if (filename == "-") {
        type_ = STDIN;
        fileType_ = RAW; // currently only raw data
        filename_ = "STDIN";
    } else {
        type_ = DATAFILE;
        filename_ = filename;

        if (mode_ == AUDIO)
            fileType_ = audioFileType(filename_);
        else
            fileType_ = RAW; // data files are always raw
    }

    offset_ = offset;
    length_ = length;
    startPos_ = 0;
    swapSamples_ = 0;
}

TrackData::TrackData(Mode m, SubChannelMode sm, const std::string &filename, unsigned long length)
{
    assert(!filename.empty());

    mode_ = m;
    subChannelMode_ = sm;
    audioCutMode_ = 0;

    type_ = FIFO;
    fileType_ = RAW;
    filename_ = filename;
    offset_ = 0;
    length_ = length;

    startPos_ = 0;
    swapSamples_ = 0;
}

// copy constructor
TrackData::TrackData(const TrackData &obj)
{
    type_ = obj.type_;
    mode_ = obj.mode_;
    subChannelMode_ = obj.subChannelMode_;
    audioCutMode_ = obj.audioCutMode_;

    offset_ = obj.offset_;

    switch (type_) {
    case DATAFILE:
    case STDIN:
    case FIFO:
        filename_ = obj.filename_;
        effFilename_ = obj.effFilename_;
        startPos_ = obj.startPos_;
        fileType_ = obj.fileType_;
        break;

    case ZERODATA:
        startPos_ = 0;
        fileType_ = RAW;
        break;
    }

    length_ = obj.length_;

    swapSamples_ = obj.swapSamples_;
}

TrackData::~TrackData() {}

unsigned long TrackData::length() const
{
    return length_;
}

// Determines length of data by inspecting the data file. The available data
// from the specified start point up to the end of file is stored in 'length_'.
// Return: 0: OK
//         1: cannot open or access the file (see 'errno')
//         2: start pos or offset exceeds length of file
//         3: track needs conversion to WAV
//         4: format is not supported

int TrackData::determineLength(const std::string &searchDir)
{
    unsigned long len;

    // Same lookup as Toc::resolveFilenames(). 'filename_' is left alone so
    // that the name is still printed as it was specified.
    std::string fname = filename_;
    if (type_ == DATAFILE && !searchDir.empty() &&
        !Util::resolveFilename(fname, filename_.c_str(), searchDir.c_str()))
        fname = filename_;

    if (type_ == DATAFILE) {
        if (mode_ == AUDIO) {
            switch (audioDataLength(fname, offset_, &len)) {
            case 1:
                log_message(-2, "Cannot open audio file \"%s\": %s", filename_.c_str(),
                            strerror(errno));
                return 1;
                break;

            case 2:
                log_message(-2, "Cannot determine length of audio file \"%s\": %s",
                            filename_.c_str(), strerror(errno));
                return 1;
                break;

            case 3:
                log_message(-2, "Header of audio file \"%s\" is corrupted.", filename_.c_str());
                return 1;
                break;

            case 4:
                log_message(-2, "Invalid offset %ld for audio file \"%s\".", offset_,
                            filename_.c_str());
                return 2;
                break;
            case 5:
#ifndef HAVE_MP3_SUPPORT
                if (audioFileType(filename_) == MP3) {
                    log_message(-2,
                                "Can't read file \"%s\": cdrdao was compiled "
                                "without MP3 support.",
                                filename_.c_str());
                    return 4;
                }
#endif
#ifndef HAVE_OGG_SUPPORT
                if (audioFileType(filename_) == OGG) {
                    log_message(-2,
                                "Can't read file \"%s\": cdrdao was compiled "
                                "without Ogg/Vorbis support.",
                                filename_.c_str());
                    return 4;
                }
#endif
#ifndef HAVE_FLAC_SUPPORT
                if (audioFileType(filename_) == FLAC) {
                    log_message(-2,
                                "Can't read file \"%s\": cdrdao was compiled "
                                "without FLAC support.",
                                filename_.c_str());
                    return 4;
                }
#endif
                return 3;
            }

            if (audioCutMode()) {
                if (startPos_ < len) {
                    length_ = len - startPos_;
                } else {
                    log_message(-2, "Start position %lu exceeds available data of file \"%s\".",
                                startPos_, filename_.c_str());
                    return 2;
                }
            } else {
                length_ = len * sizeof(Sample);
            }
        } else {
            switch (dataFileLength(fname, offset_, &len)) {
            case 1:
                log_message(-2, "Cannot open data file \"%s\": %s", filename_.c_str(),
                            strerror(errno));
                return 1;
                break;
            case 2:
                log_message(-2, "Invalid offset %ld for audio file \"%s\".", offset_,
                            filename_.c_str());
                return 2;
                break;
            }

            length_ = len;
        }
    }

    return 0;
}

// checks the consistency of object
// return: 0: OK
//         1: warning occured
//         2: error occured
int TrackData::check(int trackNr) const
{
    switch (type_) {
    case ZERODATA:
        // always OK
        break;
    case STDIN:
        // cannot do much here...
        break;
    case FIFO:
        if (!std::filesystem::is_regular_file(filename_)) {
            log_message(-2, "Track %d: Cannot access FIFO \"%s\": %s", trackNr, filename_.c_str(),
                        strerror(errno));
            return 2;
        }
        break;
    case DATAFILE:
        if (mode_ == AUDIO) {
            unsigned long len = 0;

            if (fileType_ == WAVE && subChannelMode_ != SUBCHAN_NONE) {
                log_message(-2,
                            "Track %d: WAVE audio files cannot contain sub-channel "
                            "data.",
                            trackNr);
                return 2;
            }

            switch (audioDataLength(filename_, offset_, &len)) {
            case 1:
                log_message(-2, "Track %d: Cannot open audio file \"%s\": %s", trackNr,
                            filename_.c_str(), strerror(errno));
                return 2;
                break;
            case 2:
                log_message(-2, "Track %d: Cannot access audio file \"%s\": %s", trackNr,
                            filename_.c_str(), strerror(errno));
                return 2;
                break;
            case 3:
                log_message(-2, "Track %d: %s: Unacceptable WAVE file.", trackNr,
                            filename_.c_str());
                return 2;
                break;
            case 4:
                log_message(-2, "Track %d: Invalid offset %ld for audio file \"%s\".", trackNr,
                            offset_, filename_.c_str());
                return 2;
                break;
            }

            if (length() == 0) {
                log_message(-2, "Track %d: Requested length for audio file \"%s\" is 0.", trackNr,
                            filename_.c_str());
                return 2;
            }

            if (audioCutMode()) {
                if (startPos_ + length() > len) {
                    // requested part exceeds file size
                    log_message(-2,
                                "Track %d: Requested length (%lu + %lu samples) exceeds "
                                "length of audio file \"%s\" (%lu samples at offset %ld).",
                                trackNr, startPos_, length(), filename_.c_str(), len, offset_);
                    return 2;
                }
            } else {
                if (length() > len * sizeof(Sample)) {
                    log_message(-2,
                                "Track %d: Requested length (%lu bytes) exceeds length of file "
                                "\"%s\" (%lu bytes at offset %ld).",
                                trackNr, length(), filename_.c_str(), len, offset_);
                    return 2;
                }
            }
        } else {
            // data mode
            unsigned long len;

            switch (dataFileLength(filename_, offset_, &len)) {
            case 1:
                log_message(-2, "Track %d: Cannot open data file \"%s\": %s", trackNr,
                            filename_.c_str(), strerror(errno));
                return 2;
                break;
            case 2:
                log_message(-2, "Track %d: Invalid offset %ld for data file \"%s\".", trackNr,
                            offset_, filename_.c_str());
                return 2;
                break;
            }

            if (length() == 0) {
                log_message(-2, "Track %d: Requested length for data file \"%s\" is 0.", trackNr,
                            filename_.c_str());
                return 2;
            }

            if (length() > len) {
                log_message(-2,
                            "Track %d: Requested length (%lu bytes) exceeds length of file \"%s\" "
                            "(%lu bytes at offset %ld).",
                            trackNr, length(), filename_.c_str(), len, offset_);
                return 2;
            }
        }
        break;
    }

    return 0;
}

void TrackData::effectiveFilename(const std::string &name)
{
    effFilename_ = filename_;
    filename_ = name;
    fileType_ = audioFileType(filename_);
}

// writes out contents of object in TOC file syntax
void TrackData::print(std::ostream &out, PrintParams &params) const
{
    unsigned long blen;
    std::string s;

    if (audioCutMode()) {
        // we're calculating in samples and not in bytes for audio data
        blen = SAMPLES_PER_BLOCK;
    } else {
        blen = dataBlockSize(mode(), subChannelMode());
    }

    switch (type()) {
    case STDIN:
    case DATAFILE:
        if (audioCutMode()) {
            if (type() == STDIN)
                out << "FILE \"-\" ";
            else if (!effFilename_.empty() && !params.conversions)
                out << "FILE \"" << effFilename_ << "\" ";
            else
                out << "FILE \"" << filename_ << "\" ";

            if (swapSamples_)
                out << "SWAP ";

            if (offset_ > 0)
                out << "#" << offset_ << " ";

            if (startPos() != 0 && (startPos() % blen) == 0)
                out << Msf(startPos() / blen).str();
            else
                out << startPos();

            out << " ";
        } else {
            // data mode
            if (type() == STDIN)
                out << "DATAFILE \"-\" ";
            else if (!effFilename_.empty() && !params.conversions)
                out << "DATAFILE \"" << effFilename_ << "\" ";
            else
                out << "DATAFILE \"" << filename_ << "\" ";

            // out <<  mode2String(mode()) << " ";

            if (offset_ > 0)
                out << "#" << offset_ << " ";
        }

        if ((length() % blen) == 0)
            out << Msf(length() / blen).str();
        else
            out << length();

        if (!audioCutMode())
            out << " // length in bytes: " << length();

        out << std::endl;
        break;

    case FIFO:
        out << "FIFO \"" << filename_ << "\" ";

        if ((length() % blen) == 0) {
            out << Msf(length() / blen).str();
            out << " // length in bytes: " << length();
        } else {
            out << length();
        }

        out << std::endl;
        break;

    case ZERODATA:
        if (audioCutMode()) {
            out << "SILENCE ";
        } else {
            out << "ZERO " << mode2String(mode()) << " ";
        }

        s = subChannelMode2String(subChannelMode());

        if (!s.empty())
            out << s << " ";

        if ((length() % blen) == 0)
            out << Msf(length() / blen).str();
        else
            out << length();

        out << std::endl;
        break;
    }
}

void TrackData::split(unsigned long pos, TrackData **part1, TrackData **part2)
{
    assert(mode_ == AUDIO);
    assert(pos > 0 && pos < length_);

    *part1 = new TrackData(*this);
    *part2 = new TrackData(*this);

    (*part1)->length_ = pos;

    (*part2)->length_ = length_ - pos;

    if (type_ == DATAFILE)
        (*part2)->startPos_ = startPos_ + pos;
}

TrackData *TrackData::merge(const TrackData *obj) const
{

    if (mode_ != AUDIO || type_ != obj->type_ || mode_ != obj->mode_ ||
        subChannelMode_ != obj->subChannelMode_ || offset_ != obj->offset_ ||
        audioCutMode_ != obj->audioCutMode_)
        return NULL;

    TrackData *data = NULL;

    switch (type_) {
    case ZERODATA:
        data = new TrackData(*this);
        data->length_ += obj->length_;
        break;

    case DATAFILE:
        if (filename_ == obj->filename_ && startPos_ + length_ == obj->startPos_) {
            data = new TrackData(*this);
            data->length_ += obj->length_;
        }
        break;

    case STDIN:
    case FIFO:
        // can't merge this type at all
        break;
    }

    return data;
}

// Checks if given audio file is suitable for cdrdao. 'length' is filled
// with number of samples in audio file on success.
// return: 0: file is suitable
//         1: cannot open or access file
//         2: file has wrong format

int TrackData::checkAudioFile(const std::string &fn, unsigned long *length)
{
    int fd;
    int ret;
    struct stat buf;
    long headerLength = 0;

    enum FileType ft = audioFileType(fn);
    if (ft != WAVE && ft != RAW) {
        log_message(-2, "Checking audio file \"%s\": format not supported", fn.c_str());
        return 1;
    }

    if ((fd = open(fn.c_str(), O_RDONLY | O_BINARY)) < 0)
        return 1;

    ret = fstat(fd, &buf);

    close(fd);

    if (ret != 0)
        return 1;

    if (ft == WAVE) {
        if (waveLength(fn, 0, &headerLength, length) != 0)
            return 2;
    } else {
        if (buf.st_size % sizeof(Sample) != 0) {
            log_message(-1, "%s: Length is not a multiple of sample size (4).", fn.c_str());
        }

        *length = buf.st_size / sizeof(Sample);
    }

    return 0;
}

// Determines length of header and audio data for WAVE files. 'hdrlen' is
// filled with length of WAVE header in bytes. 'datalen' is filled with
// length of audio data in samples (if != NULL).
// return: 0: OK
//         1: error occured
//         2: illegal WAVE file
int TrackData::waveLength(const std::string &filename, long offset, long *hdrlen,
                          unsigned long *datalen)
{
    FILE *fp;
    char magic[4];
    long headerLen = 0;
    long len;
    short waveFormat;
    short waveChannels;
    long waveRate;
    short waveBits;
    struct stat sbuf;

    if ((fp = fopen(filename.c_str(), "rb")) == NULL) {
        log_message(-2, "Cannot open audio file \"%s\" for reading: %s", filename.c_str(),
                    strerror(errno));
        return 1;
    }

    if (offset != 0) {
        if (fseek(fp, offset, SEEK_SET) != 0) {
            log_message(-2, "Cannot seek to offset %ld in file \"%s\": %s", offset,
                        filename.c_str(), strerror(errno));
            return 1;
        }
    }

    if (fread(magic, sizeof(char), 4, fp) != 4 || strncmp("RIFF", magic, 4) != 0) {
        log_message(-2, "%s: not a WAVE file.", filename.c_str());
        fclose(fp);
        return 2;
    }

    readLong(fp);

    if (fread(magic, sizeof(char), 4, fp) != 4 || strncmp("WAVE", magic, 4) != 0) {
        log_message(-2, "%s: not a WAVE file.", filename.c_str());
        fclose(fp);
        return 2;
    }

    // search for format chunk
    for (;;) {
        if (fread(magic, sizeof(char), 4, fp) != 4) {
            log_message(-2, "%s: corrupted WAVE file.", filename.c_str());
            fclose(fp);
            return 1;
        }

        len = readLong(fp);
        len += len & 1; // round to multiple of 2

        if (strncmp("fmt ", magic, 4) == 0) {
            // format chunk found
            break;
        }

        // skip chunk data
        if (fseek(fp, len, SEEK_CUR) != 0) {
            log_message(-2, "%s: corrupted WAVE file.", filename.c_str());
            fclose(fp);
            return 1;
        }
    }

    if (len < 16) {
        log_message(-2, "%s: corrupted WAVE file.", filename.c_str());
        fclose(fp);
        return 1;
    }

    waveFormat = readShort(fp);

    if (waveFormat != 1 && waveFormat != -2) {
        // not PCM format
        log_message(-2, "%s: not in PCM format.", filename.c_str());
        fclose(fp);
        return 2;
    }

    waveChannels = readShort(fp);
    if (waveChannels != 2) {
        log_message(-2, "%s: found %d channel(s), require 2 channels.", filename.c_str(),
                    waveChannels);
        fclose(fp);
        return 2;
    }

    waveRate = readLong(fp);
    if (waveRate != 44100) {
        log_message(-2, "%s: found sampling rate %ld, require 44100.", filename.c_str(), waveRate);
        fclose(fp);
        return 2;
    }

    readLong(fp);  // average bytes/second
    readShort(fp); // block align

    waveBits = readShort(fp);
    if (waveBits != 16) {
        log_message(-2, "%s: found %d bits per sample, require 16.", filename.c_str(), waveBits);
        fclose(fp);
        return 2;
    }

    len -= 16;

    // skip chunk data
    if (fseek(fp, len, SEEK_CUR) != 0) {
        log_message(-2, "%s: corrupted WAVE file.", filename.c_str());
        fclose(fp);
        return 1;
    }

    // search wave data chunk
    for (;;) {
        if (fread(magic, sizeof(char), 4, fp) != 4) {
            log_message(-2, "%s: corrupted WAVE file.", filename.c_str());
            fclose(fp);
            return 1;
        }

        len = readLong(fp);

        if (strncmp("data", magic, 4) == 0) {
            // found data chunk
            break;
        }

        len += len & 1; // round to multiple of 2

        // skip chunk data
        if (fseek(fp, len, SEEK_CUR) != 0) {
            log_message(-2, "%s: corrupted WAVE file.", filename.c_str());
            fclose(fp);
            return 1;
        }
    }

    if ((headerLen = ftell(fp)) < 0) {
        log_message(-2, "%s: cannot determine file position: %s", filename.c_str(),
                    strerror(errno));
        fclose(fp);
        return 1;
    }

    headerLen -= offset;

    if (fstat(fileno(fp), &sbuf) != 0) {
        log_message(-2, "Cannot fstat audio file \"%s\": %s", filename.c_str(), strerror(errno));
        fclose(fp);
        return 1;
    }

    fclose(fp);

    if (len + headerLen + offset > sbuf.st_size) {
        log_message(-1,
                    "%s: file length does not match length from WAVE header - using actual length.",
                    filename.c_str());
        len = sbuf.st_size - offset - headerLen;
    }

    if (len % sizeof(Sample) != 0) {
        log_message(-1, "%s: length of data chunk is not a multiple of sample size (4).",
                    filename.c_str());
    }

    *hdrlen = headerLen;

    if (datalen != NULL) {
        *datalen = len / sizeof(Sample);
    }

    return 0;
}

// Returns length in samples for given audio file.
// return: 1: file cannot be opened
//         2: 'fstat' failed
//         3: file header corruption
//         4: invalid offset
//         5: file need conversion
//         0: OK
int TrackData::audioDataLength(const std::string &fname, long offset, unsigned long *length)
{
    int fd;
    struct stat buf;
    long headerLength = 0;
    int ret;

    *length = 0;

    if ((fd = open(fname.c_str(), O_RDONLY | O_BINARY)) < 0)
        return 1;

    ret = fstat(fd, &buf);
    close(fd);

    if (ret != 0)
        return 2;

    if (offset > buf.st_size)
        return 4;

    FileType ftype = audioFileType(fname);
    if (ftype == WAVE) {
        if (waveLength(fname, offset, &headerLength, length) != 0)
            return 3;
    } else if (ftype == FLAC) {
        // 'offset' applies to the decoded file, can't be used here.
        if (offset != 0 || !flacLength(fname, length))
            return 5;
    } else if (ftype == MP3 || ftype == OGG) {
        return 5;
    } else {
        if (((buf.st_size - offset) % sizeof(Sample)) != 0) {
            log_message(-1, "Length of file \"%s\" is not a multiple of sample size (4).",
                        fname.c_str());
        }

        *length = (buf.st_size - offset) / sizeof(Sample);
    }

    return 0;
}

// Reads length in samples from the header of a FLAC file, without decoding it.
// return: true:  OK
//         false: length unknown until the file is decoded: no FLAC support, no
//                sample count in the header, or not 44.1 kHz stereo
bool TrackData::flacLength(const std::string &filename, unsigned long *length)
{
#ifdef HAVE_FLAC_SUPPORT
    FLAC__StreamMetadata info;

    if (!FLAC__metadata_get_streaminfo(filename.c_str(), &info)) {
        log_message(-2, "Cannot read FLAC header of file \"%s\".", filename.c_str());
        return false;
    }

    const FLAC__StreamMetadata_StreamInfo &si = info.data.stream_info;
    if (si.total_samples == 0 || si.sample_rate != 44100 || si.channels != 2)
        return false;

    *length = si.total_samples;
    return true;
#else
    return false;
#endif
}

// Sets 'length' to length of given data file.
// return: 0: OK
//         1: file cannot be opened or accessed
//         2: invalid offset
int TrackData::dataFileLength(const std::string &fname, long offset, unsigned long *length)
{
    int fd;
    struct stat buf;
    int ret;
    *length = 0;

    if ((fd = open(fname.c_str(), O_RDONLY | O_BINARY)) < 0)
        return 1;

    ret = fstat(fd, &buf);
    close(fd);

    if (ret != 0)
        return 1;

    if (offset > buf.st_size)
        return 2;

    *length = buf.st_size - offset;

    return 0;
}

// determines type of audio file
// return: RAW: raw samples
//         WAVE: wave file
TrackData::FileType TrackData::audioFileType(const std::string &filename)
{
    Util::FileExtension p = Util::fileExtension(filename);

    if (p == Util::FileExtension::WAV)
        return WAVE;
    if (p == Util::FileExtension::MP3)
        return MP3;
    if (p == Util::FileExtension::OGG)
        return OGG;
    if (p == Util::FileExtension::FLAC)
        return FLAC;

    return RAW;
}

unsigned long TrackData::subChannelSize(SubChannelMode sm)
{
    unsigned long b = 0;

    switch (sm) {
    case SUBCHAN_NONE:
        b = 0;
        break;

    case SUBCHAN_RW:
    case SUBCHAN_RW_RAW:
        b = PW_SUBCHANNEL_LEN;
        break;
    }

    return b;
}

unsigned long TrackData::dataBlockSize(Mode m, SubChannelMode sm)
{
    unsigned long b = 0;

    switch (m) {
    case AUDIO:
    case MODE1_RAW:
    case MODE2_RAW:
        b = AUDIO_BLOCK_LEN;
        break;

    case MODE0:
        b = MODE0_BLOCK_LEN;
        break;

    case MODE1:
        b = MODE1_BLOCK_LEN;
        break;

    case MODE2:
    case MODE2_FORM_MIX:
        b = MODE2_BLOCK_LEN;
        break;

    case MODE2_FORM1:
        b = MODE2_FORM1_DATA_LEN;
        break;

    case MODE2_FORM2:
        b = MODE2_FORM2_DATA_LEN;
        break;
    }

    b += subChannelSize(sm);

    return b;
}

const std::string TrackData::mode2String(Mode m)
{
    switch (m) {
    case AUDIO:
        return ("AUDIO");
        break;
    case MODE0:
        return ("MODE0");
        break;

    case MODE1:
        return ("MODE1");
        break;

    case MODE1_RAW:
        return ("MODE1_RAW");
        break;

    case MODE2:
        return ("MODE2");
        break;

    case MODE2_RAW:
        return ("MODE2_RAW");
        break;

    case MODE2_FORM1:
        return ("MODE2_FORM1");
        break;

    case MODE2_FORM2:
        return ("MODE2_FORM2");
        break;

    case MODE2_FORM_MIX:
        return ("MODE2_FORM_MIX");
        break;
    default:
        return "";
    }
}

const std::string TrackData::subChannelMode2String(SubChannelMode m)
{
    switch (m) {
    case SUBCHAN_NONE:
        return ("");
        break;

    case SUBCHAN_RW:
        return ("RW");
        break;

    case SUBCHAN_RW_RAW:
        return ("RW_RAW");
        break;
    default:
        return "";
    }
}

TrackDataReader::TrackDataReader(const TrackData *d)
{
    trackData_ = d;

    open_ = 0;
    fd_ = -1;
    readPos_ = 0;
    headerLength_ = 0;
    readUnderRunMsgGiven_ = 0;
}

TrackDataReader::~TrackDataReader()
{
    if (open_) {
        closeData();
    }

    trackData_ = NULL;
}

void TrackDataReader::init(const TrackData *d)
{
    if (open_) {
        closeData();
    }

    trackData_ = d;
}

// initiates reading audio data, an audio data file is opened
// return: 0: OK
//         1: file could not be opened
//         2: could not seek to start position
int TrackDataReader::openData()
{
    assert(open_ == 0);
    assert(trackData_ != NULL);

    if (trackData_->type_ == TrackData::DATAFILE) {
        if (trackData_->mode_ == TrackData::AUDIO) {
            long headerLength = 0;

            if (trackData_->fileType_ != TrackData::WAVE &&
                trackData_->fileType_ != TrackData::RAW) {
                log_message(-2, "Cannot open audio file \"%s\": unsupported format",
                            trackData_->filename_.c_str());
                return 1;
            }

            if ((fd_ = open(trackData_->filename_.c_str(), O_RDONLY | O_BINARY)) < 0) {
                log_message(-2, "Cannot open audio file \"%s\": %s", trackData_->filename_.c_str(),
                            strerror(errno));
                return 1;
            }

            if (trackData_->fileType_ == TrackData::WAVE) {
                if (TrackData::waveLength(trackData_->filename_, trackData_->offset_,
                                          &headerLength) != 0) {
                    log_message(-2, "%s: Unacceptable WAVE file.", trackData_->filename_.c_str());
                    return 1;
                }
            }

            if (lseek(fd_,
                      trackData_->offset_ + headerLength + (trackData_->startPos_ * sizeof(Sample)),
                      SEEK_SET) < 0) {
                log_message(-2, "Cannot seek in audio file \"%s\": %s",
                            trackData_->filename_.c_str(), strerror(errno));
                return 2;
            }

            headerLength_ = headerLength;
        } else {
            // data mode
            headerLength_ = 0;

            if ((fd_ = open(trackData_->filename_.c_str(), O_RDONLY | O_BINARY)) < 0) {
                log_message(-2, "Cannot open data file \"%s\": %s", trackData_->filename_.c_str(),
                            strerror(errno));
                return 1;
            }

            if (trackData_->offset_ > 0) {
                if (lseek(fd_, trackData_->offset_, SEEK_SET) < 0) {
                    log_message(-2, "Cannot seek to offset %ld in file \"%s\": %s",
                                trackData_->offset_, trackData_->filename_.c_str(),
                                strerror(errno));
                    return 2;
                }
            }
        }
    } else if (trackData_->type_ == TrackData::FIFO) {
        if ((fd_ = open(trackData_->filename_.c_str(), O_RDONLY | O_BINARY)) < 0) {
            log_message(-2, "Cannot open FIFO \"%s\": %s", trackData_->filename_.c_str(),
                        strerror(errno));
            return 1;
        }
        headerLength_ = 0;
    } else if (trackData_->type_ == TrackData::STDIN) {
        headerLength_ = 0;
        fd_ = fileno(stdin);
    }

    readPos_ = 0;
    open_ = 1;
    readUnderRunMsgGiven_ = 0;

    return 0;
}

// ends reading audio data, an audio data file is closed
void TrackDataReader::closeData()
{
    if (open_ != 0) {
        if (trackData_->type_ == TrackData::DATAFILE || trackData_->type_ == TrackData::FIFO) {
            close(fd_);
        }

        fd_ = -1;
        open_ = 0;
        readPos_ = 0;
    }
}

// fills 'buffer' with 'len' samples (in case of audio mode) or with 'len'
// bytes of data (for all other modes)
static std::atomic<bool> STDIN_SHORT_READ_IS_ERROR{false};

void TrackData::stdinShortReadIsError(bool b)
{
    STDIN_SHORT_READ_IS_ERROR = b;
}

// return: number of samples written to buffer
long TrackDataReader::readData(Sample *buffer, long len)
{
    long readLen = 0;

    assert(open_ != 0);

    if (len == 0) {
        return 0;
    }

    if (readPos_ + len > trackData_->length()) {
        if ((len = trackData_->length() - readPos_) <= 0) {
            return 0;
        }
    }

    switch (trackData_->type_) {
    case TrackData::ZERODATA:
        if (trackData_->audioCutMode())
            memset(buffer, 0, len * sizeof(Sample));
        else
            memset(buffer, 0, len);

        readLen = len;
        break;

    case TrackData::STDIN:
    case TrackData::DATAFILE:
    case TrackData::FIFO:
        if (trackData_->audioCutMode()) {
            readLen = fullRead(fd_, buffer, len * sizeof(Sample));

            if (readLen < 0) {
                log_message(-2, "Read error while reading audio data from file \"%s\": %s",
                            trackData_->filename_.c_str(), strerror(errno));
            } else if (readLen != (long)(len * sizeof(Sample)) &&
                       trackData_->type_ == TrackData::STDIN && STDIN_SHORT_READ_IS_ERROR) {
                log_message(-2, "Could not read expected amount of audio data from \"%s\".",
                            trackData_->filename_.c_str());
                readLen = -1;
            } else if (readLen != (long)(len * sizeof(Sample))) {
                long pad = len * sizeof(Sample) - readLen;

                if (readUnderRunMsgGiven_ == 0) {
                    log_message(-1,
                                "Could not read expected amount of audio data from file \"%s\".",
                                trackData_->filename_.c_str());
                    log_message(-1, "Padding with zeros.");

                    readUnderRunMsgGiven_ = 1;
                }

                // Adding zeros to the 'buffer'
                memset(buffer + readLen, 0, pad);
                readLen = len;
            } else {
                readLen = len;
            }
        } else {
            readLen = fullRead(fd_, buffer, len);
            if (readLen < 0) {
                log_message(-2, "Read error while reading data from file \"%s\": %s",
                            trackData_->filename_.c_str(), strerror(errno));
            } else if (readLen != len) {
                log_message(-2, "Could not read expected amount of data from file \"%s\".",
                            trackData_->filename_.c_str());
                readLen = -1;
            }
        }
        break;
    }

    if (readLen > 0) {
        if (trackData_->mode_ == TrackData::AUDIO &&
            trackData_->subChannelMode_ == TrackData::SUBCHAN_NONE) {
            int swap = 0;

            if (trackData_->fileType_ == TrackData::WAVE) {
                // WAVE files contain little endian samples
                swap = 1;
            }

            if (trackData_->swapSamples_)
                swap = !swap;

            if (swap) {
                // swap samples
                if (trackData_->audioCutMode())
                    swapSamples(buffer, readLen);
                else
                    swapSamples(buffer, readLen / sizeof(Sample));
            }
        }

        readPos_ += readLen;
    }

    return readLen;
}

// Seeks to specified sample.
// return: 0: OK
//        10: sample out of range
int TrackDataReader::seekSample(unsigned long sample)
{
    assert(open_ != 0);

    if (sample >= trackData_->length())
        return 10;

    if (trackData_->type_ == TrackData::DATAFILE) {
        if (trackData_->audioCutMode()) {
            // 'sample' has samples as unit
            if (lseek(fd_,
                      trackData_->offset_ + headerLength_ + (sample * sizeof(Sample)) +
                          (trackData_->startPos_ * sizeof(Sample)),
                      SEEK_SET) < 0) {
                log_message(-2, "Cannot seek in audio file \"%s\": %s",
                            trackData_->filename_.c_str(), strerror(errno));
                return 10;
            }
        } else {
            // 'sample' has byte as unit
            if (lseek(fd_, trackData_->offset_ + headerLength_ + sample, SEEK_SET) < 0) {
                log_message(-2, "Cannot seek in audio file \"%s\": %s",
                            trackData_->filename_.c_str(), strerror(errno));
                return 10;
            }
        }
    }

    readPos_ = sample;

    return 0;
}

// Returns number of bytes that are still available for reading.
unsigned long TrackDataReader::readLeft() const
{
    assert(open_ != 0);
    assert(trackData_ != NULL);

    return trackData_->length() - readPos_;
}
