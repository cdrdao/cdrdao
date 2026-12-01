/*  cdrdao - write audio CD-Rs in disc-at-once mode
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

#include "IsoImage.h"

#include <climits>
#include <cstdlib>
#include <cstring>

#include "TempFileManager.h"
#include "Toc.h"

namespace
{

// Limits that guard against loops in damaged images.
const int MAX_DIR_DEPTH = 256;
const int MAX_CE_DEPTH = 32;
const uint32_t MAX_CE_LENGTH = 64 * 1024;

// Shortest track length allowed by the Red Book: 4 seconds.
const long MIN_TRACK_SECTORS = 300;

const long SECTOR = IsoImage::SECTOR_SIZE;

std::string absolutePath(const std::string &path)
{
#ifdef _WIN32
    char buf[_MAX_PATH];
    if (_fullpath(buf, path.c_str(), sizeof(buf)) != NULL)
        return buf;
#else
    char buf[PATH_MAX];
    if (realpath(path.c_str(), buf) != NULL)
        return buf;
#endif
    return path;
}

uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[3] | ((uint32_t)p[2] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[0] << 24);
}

std::string sectorStr(long sector)
{
    return std::to_string(sector);
}

} // namespace

bool IsoImage::probe(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;

    char id[6];
    f.seekg(16 * SECTOR);
    if (!f.read(id, sizeof(id)))
        return false;

    return memcmp(id + 1, "CD001", 5) == 0;
}

IsoImage::IsoImage()
    : sectors_(0), baseLba_(0), suspSkip_(0), suspFound_(false), rootDotOffset_(0), spOffset_(0)
{
}

IsoImage::~IsoImage() {}

bool IsoImage::fail(const std::string &msg)
{
    if (error_.empty())
        error_ = msg;
    return false;
}

bool IsoImage::readBytes(uint64_t offset, uint8_t *buf, size_t len)
{
    if (offset + len > (uint64_t)sectors_ * SECTOR)
        return fail("read past the end of the image at byte " + std::to_string(offset));

    in_.clear();
    in_.seekg((std::streamoff)offset);
    if (!in_.read((char *)buf, len))
        return fail("read error at byte " + std::to_string(offset));

    return true;
}

bool IsoImage::readSector(long sector, uint8_t *buf)
{
    return readBytes((uint64_t)sector * SECTOR, buf, SECTOR);
}

bool IsoImage::open(const std::string &path, std::string &error)
{
    path_ = absolutePath(path);
    error_.clear();
    fields_.clear();
    visitedDirs_.clear();
    visitedContinuations_.clear();
    suspFound_ = false;
    suspSkip_ = 0;

    bool ok = [&]() {
        in_.open(path_, std::ios::binary);
        if (!in_)
            return fail("cannot open file: " + std::string(strerror(errno)));

        in_.seekg(0, std::ios::end);
        std::streamoff size = in_.tellg();

        if (size <= 0 || size % SECTOR != 0)
            return fail("size is not a multiple of 2048 bytes; only plain 2048 byte/sector "
                        "ISO9660 images are supported");

        sectors_ = size / SECTOR;
        if (sectors_ < 18)
            return fail("image is too small");

        if (!checkForeignStructures())
            return false;

        // Read the volume descriptor set.
        std::vector<std::pair<std::vector<uint8_t>, uint64_t>> vds;
        bool havePvd = false;
        bool terminated = false;
        long s;

        for (s = 16; s < sectors_ && s < 16 + 64 && !terminated; s++) {
            std::vector<uint8_t> vd(SECTOR);
            if (!readSector(s, vd.data()))
                return false;

            if (memcmp(vd.data() + 1, "CD001", 5) != 0)
                return fail("invalid volume descriptor at sector " + sectorStr(s));

            switch (vd[0]) {
            case 0:
                if (memcmp(vd.data() + 7, "EL TORITO SPECIFICATION", 23) == 0)
                    return fail("bootable (El Torito) images cannot be relocated");
                return fail("unsupported boot record at sector " + sectorStr(s));
            case 1:
                if (havePvd)
                    return fail("more than one primary volume descriptor");
                havePvd = true;
                vds.insert(vds.begin(), {vd, (uint64_t)s * SECTOR});
                break;
            case 2:
                vds.push_back({vd, (uint64_t)s * SECTOR});
                break;
            case 3:
                return fail("volume partition descriptors are not supported");
            case 255:
                terminated = true;
                break;
            default:
                return fail("unknown volume descriptor type " + std::to_string(vd[0]) +
                            " at sector " + sectorStr(s));
            }
        }

        if (!havePvd)
            return fail("no primary volume descriptor");
        if (!terminated)
            return fail("volume descriptor set is not terminated");

        // A UDF bridge image has its own descriptors after the ISO9660 set.
        for (long u = s; u < s + 16 && u < sectors_; u++) {
            uint8_t buf[SECTOR];
            if (!readSector(u, buf))
                return false;
            if (buf[0] == 0 &&
                (memcmp(buf + 1, "BEA01", 5) == 0 || memcmp(buf + 1, "NSR02", 5) == 0 ||
                 memcmp(buf + 1, "NSR03", 5) == 0))
                return fail("UDF bridge images cannot be relocated");
        }

        const uint8_t *pvd = vds[0].first.data();

        volumeId_.assign((const char *)pvd + 40, 32);
        volumeId_.erase(volumeId_.find_last_not_of(' ') + 1);

        uint32_t rootExtent = le32(pvd + 156 + 2);
        if (be32(pvd + 156 + 6) != rootExtent)
            return fail("inconsistent root directory record");

        if (!findBaseLba(rootExtent, s))
            return false;

        if (!detectSusp(rootExtent))
            return false;

        for (size_t i = 0; i < vds.size(); i++) {
            if (!scanVolumeDescriptor(vds[i].first.data(), vds[i].second, i == 0))
                return false;
        }

        return true;
    }();

    if (!ok)
        error = error_;

    return ok;
}

// Rejects images that carry other file systems or partition tables in the
// system area. They hold addresses that are not relocated.
bool IsoImage::checkForeignStructures()
{
    uint8_t buf[3 * SECTOR];

    if (!readBytes(0, buf, sizeof(buf)))
        return false;

    if (buf[0] == 'E' && buf[1] == 'R' && buf[512] == 'P' && buf[513] == 'M')
        return fail("Apple partition map found (HFS hybrid images cannot be relocated)");

    if ((buf[1024] == 'B' && buf[1025] == 'D') || (buf[1024] == 'H' && buf[1025] == '+') ||
        (buf[1024] == 'H' && buf[1025] == 'X'))
        return fail("HFS volume found (hybrid images cannot be relocated)");

    if (memcmp(buf + 512, "EFI PART", 8) == 0)
        return fail("GPT partition table found (hybrid images cannot be relocated)");

    if (buf[510] == 0x55 && buf[511] == 0xaa) {
        for (int i = 0; i < 4; i++) {
            if (buf[446 + 16 * i + 4] != 0)
                return fail("MBR partition table found (isohybrid images cannot be relocated)");
        }
    }

    return true;
}

// Checks that 'rec' is the first ("." ) record of the root directory at
// 'extent', followed by its ".." record.
bool IsoImage::isRootDotRecord(const uint8_t *rec, uint32_t extent) const
{
    if (rec[0] < 34 || le32(rec + 2) != extent || be32(rec + 6) != extent ||
        (rec[25] & 0x02) == 0 || rec[32] != 1 || rec[33] != 0)
        return false;

    const uint8_t *dotdot = rec + rec[0];
    if (rec[0] + 34 > SECTOR || dotdot[0] < 34 || le32(dotdot + 2) != extent ||
        (dotdot[25] & 0x02) == 0 || dotdot[32] != 1 || dotdot[33] != 1)
        return false;

    return true;
}

// Determines the start address the image was built for by locating the
// root directory in the file.
bool IsoImage::findBaseLba(uint32_t rootExtent, long firstSector)
{
    uint8_t buf[SECTOR];

    if ((long)rootExtent >= firstSector && (long)rootExtent < sectors_) {
        if (!readSector(rootExtent, buf))
            return false;
        if (isRootDotRecord(buf, rootExtent)) {
            baseLba_ = 0;
            return true;
        }
    }

    for (long s = firstSector; s < sectors_ && s <= (long)rootExtent; s++) {
        if (!readSector(s, buf))
            return false;
        if (isRootDotRecord(buf, rootExtent)) {
            baseLba_ = rootExtent - s;
            return true;
        }
    }

    return fail("cannot locate the root directory in the image (damaged image, or not "
                "self-contained)");
}

bool IsoImage::checkExtent(uint32_t extent, uint32_t size, const char *what)
{
    if ((long)extent < baseLba_)
        return fail(std::string(what) + " at sector " + std::to_string(extent) +
                    " lies before the image start " + std::to_string(baseLba_) +
                    " (image refers to a previous session, built with mkisofs -M?)");

    uint64_t end = (uint64_t)(extent - baseLba_) + (size + SECTOR - 1) / SECTOR;

    if (end > (uint64_t)sectors_)
        return fail(std::string(what) + " at sector " + std::to_string(extent) +
                    " extends past the end of the image");

    return true;
}

bool IsoImage::addField(uint64_t offset, FieldType type)
{
    auto it = fields_.find(offset);

    if (it != fields_.end() && it->second != type)
        return fail("conflicting address fields at byte " + std::to_string(offset));

    fields_[offset] = type;
    return true;
}

// Looks for the SUSP "SP" entry in the "." record of the root directory,
// which tells whether Rock Ridge (or other SUSP) entries are present.
bool IsoImage::detectSusp(uint32_t rootExtent)
{
    uint8_t buf[SECTOR];
    long sector = rootExtent - baseLba_;

    if (!readSector(sector, buf))
        return false;

    rootDotOffset_ = (uint64_t)sector * SECTOR;

    // System use area starts after the 1 byte name (no padding needed). Some
    // writers put a 14 byte CD-ROM XA entry first.
    for (int start : {34, 34 + 14}) {
        const uint8_t *p = buf + start;
        if (start + 7 <= buf[0] && p[0] == 'S' && p[1] == 'P' && p[2] == 7 && p[4] == 0xbe &&
            p[5] == 0xef) {
            suspFound_ = true;
            suspSkip_ = p[6];
            spOffset_ = rootDotOffset_ + start;
            break;
        }
    }

    return true;
}

bool IsoImage::scanVolumeDescriptor(const uint8_t *vd, uint64_t vdOffset, bool primary)
{
    // Volume space size, rewritten as start address plus image size.
    if (!addField(vdOffset + 80, VOLUME_SIZE))
        return false;

    uint32_t ptSize = le32(vd + 132);
    struct {
        int offset;
        bool bigEndian;
        bool optional;
    } tables[] = {{140, false, false}, {144, false, true}, {148, true, false}, {152, true, true}};

    for (const auto &t : tables) {
        uint32_t loc = t.bigEndian ? be32(vd + t.offset) : le32(vd + t.offset);

        if (loc == 0 && (t.optional || ptSize == 0))
            continue;

        if (!scanPathTable(loc, ptSize, t.bigEndian) ||
            !addField(vdOffset + t.offset, t.bigEndian ? BE32 : LE32))
            return false;
    }

    const uint8_t *root = vd + 156;
    uint32_t extent = le32(root + 2);
    uint32_t size = le32(root + 10);

    if (be32(root + 6) != extent)
        return fail("inconsistent root directory record in volume descriptor");

    if (!checkExtent(extent, size, "root directory") || !addField(vdOffset + 156 + 2, BOTH32))
        return false;

    return scanDirectory(extent, size, primary && suspFound_, 0);
}

bool IsoImage::scanPathTable(uint32_t location, uint32_t size, bool bigEndian)
{
    if (size == 0)
        return true;

    if (!checkExtent(location, size, "path table"))
        return false;

    uint64_t base = (uint64_t)(location - baseLba_) * SECTOR;
    std::vector<uint8_t> table(size);

    if (!readBytes(base, table.data(), size))
        return false;

    size_t p = 0;
    while (p + 8 <= size) {
        uint8_t nameLen = table[p];
        if (nameLen == 0)
            break;

        uint32_t extent = bigEndian ? be32(&table[p + 2]) : le32(&table[p + 2]);

        if (!checkExtent(extent, 1, "directory in path table") ||
            !addField(base + p + 2, bigEndian ? BE32 : LE32))
            return false;

        p += 8 + nameLen + (nameLen & 1);
    }

    return true;
}

bool IsoImage::scanDirectory(uint32_t extent, uint32_t size, bool susp, int depth)
{
    if (depth > MAX_DIR_DEPTH)
        return fail("directory tree is too deep (loop in damaged image?)");

    if (!visitedDirs_.insert(extent).second)
        return true;

    if (!checkExtent(extent, size, "directory"))
        return false;

    std::vector<std::pair<uint32_t, uint32_t>> subdirs;
    long first = extent - baseLba_;
    long nofSectors = (size + SECTOR - 1) / SECTOR;
    uint8_t buf[SECTOR];

    for (long s = first; s < first + nofSectors; s++) {
        if (!readSector(s, buf))
            return false;

        uint64_t sectorOffset = (uint64_t)s * SECTOR;
        long off = 0;

        while (off < SECTOR) {
            const uint8_t *rec = buf + off;
            int len = rec[0];

            // Records don't cross sector boundaries; a zero length byte
            // means the rest of the sector is padding.
            if (len == 0)
                break;

            if (len < 34 || off + len > SECTOR || 33 + rec[32] > len)
                return fail("malformed directory record at sector " + sectorStr(s + baseLba_));

            uint32_t recExtent = le32(rec + 2);
            uint32_t recSize = le32(rec + 10);
            uint8_t flags = rec[25];
            uint8_t nameLen = rec[32];
            uint64_t recOffset = sectorOffset + off;
            bool dotEntry = nameLen == 1 && (rec[33] == 0 || rec[33] == 1);

            if (be32(rec + 6) != recExtent)
                return fail("inconsistent directory record at sector " + sectorStr(s + baseLba_));

            if (recSize == 0) {
                // Empty files may carry any address. Relocate it only if it
                // points into the image.
                if (recExtent != 0 && (long)recExtent >= baseLba_ &&
                    (long)recExtent - baseLba_ <= sectors_) {
                    if (!addField(recOffset + 2, BOTH32))
                        return false;
                }
            } else {
                if (!checkExtent(recExtent, recSize, (flags & 0x02) ? "directory" : "file") ||
                    !addField(recOffset + 2, BOTH32))
                    return false;
            }

            if (susp) {
                long suStart;
                if (recOffset == rootDotOffset_)
                    suStart = spOffset_ - rootDotOffset_;
                else
                    suStart = 33 + nameLen + ((nameLen & 1) ? 0 : 1) + suspSkip_;

                if (suStart < len) {
                    if (!scanSystemUse(rec + suStart, len - suStart, recOffset + suStart, 0))
                        return false;
                }
            }

            if ((flags & 0x02) && !dotEntry && recSize > 0)
                subdirs.push_back({recExtent, recSize});

            off += len;
        }
    }

    for (const auto &d : subdirs) {
        if (!scanDirectory(d.first, d.second, susp, depth + 1))
            return false;
    }

    return true;
}

// Scans SUSP / Rock Ridge entries for addresses: CE (continuation area), CL
// (child link) and PL (parent link).
bool IsoImage::scanSystemUse(const uint8_t *su, long len, uint64_t suOffset, int depth)
{
    long p = 0;

    while (p + 4 <= len) {
        const uint8_t *e = su + p;
        int elen = e[2];

        if (elen < 4 || p + elen > len)
            break;

        if (e[0] == 'S' && e[1] == 'T')
            break;

        if (e[0] == 'C' && e[1] == 'E' && elen >= 28) {
            uint32_t loc = le32(e + 4);
            uint32_t off = le32(e + 12);
            uint32_t clen = le32(e + 20);

            if (be32(e + 8) != loc)
                return fail("inconsistent Rock Ridge CE entry");

            if (off >= SECTOR || clen > MAX_CE_LENGTH)
                return fail("invalid Rock Ridge continuation area");

            if (!checkExtent(loc, off + clen, "Rock Ridge continuation area") ||
                !addField(suOffset + p + 4, BOTH32))
                return false;

            uint64_t contOffset = (uint64_t)(loc - baseLba_) * SECTOR + off;

            if (clen > 0 && visitedContinuations_.insert(contOffset).second) {
                if (depth >= MAX_CE_DEPTH)
                    return fail("too many chained Rock Ridge continuation areas");

                std::vector<uint8_t> cont(clen);
                if (!readBytes(contOffset, cont.data(), clen) ||
                    !scanSystemUse(cont.data(), clen, contOffset, depth + 1))
                    return false;
            }
        } else if (((e[0] == 'C' && e[1] == 'L') || (e[0] == 'P' && e[1] == 'L')) && elen >= 12) {
            uint32_t loc = le32(e + 4);

            if (be32(e + 8) != loc)
                return fail("inconsistent Rock Ridge directory link");

            if (!checkExtent(loc, 1, "Rock Ridge directory link") ||
                !addField(suOffset + p + 4, BOTH32))
                return false;
        }

        p += elen;
    }

    return true;
}

// Computes the contents of every sector that changes when the image is
// relocated to 'lba'.
bool IsoImage::patchedSectors(long lba, std::map<long, std::vector<uint8_t>> &sectors,
                              std::string &error)
{
    int64_t delta = (int64_t)lba - baseLba_;

    sectors.clear();

    if (delta == 0)
        return true;

    // Returns the byte at image offset 'o' of the patched image. A field can
    // cross a sector boundary (path tables).
    auto byte = [&](uint64_t o) -> uint8_t * {
        long s = o / SECTOR;
        auto &v = sectors[s];
        if (v.empty()) {
            v.resize(SECTOR);
            if (!readSector(s, v.data()))
                return NULL;
        }
        return &v[o % SECTOR];
    };

    for (const auto &f : fields_) {
        uint64_t o = f.first;
        uint8_t b[4];

        for (int i = 0; i < 4; i++) {
            uint8_t *p = byte(o + i);
            if (p == NULL) {
                error = error_;
                return false;
            }
            b[i] = *p;
        }

        int64_t value = f.second == VOLUME_SIZE ? (int64_t)lba + sectors_
                                                : (f.second == BE32 ? be32(b) : le32(b)) + delta;

        if (value < 0 || value > INT32_MAX) {
            error = "address " + std::to_string(value) + " out of range after relocation";
            return false;
        }

        bool both = f.second == BOTH32 || f.second == VOLUME_SIZE;
        uint32_t v = (uint32_t)value;
        uint8_t le[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        uint8_t be[4] = {le[3], le[2], le[1], le[0]};

        for (int i = 0; i < 4; i++) {
            uint8_t *p = byte(o + i);
            uint8_t *q = both ? byte(o + 4 + i) : p;
            if (p == NULL || q == NULL) {
                error = error_;
                return false;
            }
            if (both) {
                *p = le[i];
                *q = be[i];
            } else {
                *p = (f.second == BE32) ? be[i] : le[i];
            }
        }
    }

    return true;
}

std::unique_ptr<Toc> IsoImage::makeToc(long lba, std::string &error)
{
    std::map<long, std::vector<uint8_t>> patched;

    if (!patchedSectors(lba, patched, error))
        return NULL;

    std::string tmpFile;

    if (!patched.empty()) {
        std::string key = path_ + "@" + std::to_string(lba) + ".reloc";

        tempFileManager.removeTempFile(key.c_str());
        if (!tempFileManager.getTempFile(tmpFile, key.c_str(), "iso") && tmpFile.empty()) {
            error = "cannot create temporary file";
            return NULL;
        }

        std::ofstream out(tmpFile, std::ios::binary | std::ios::trunc);
        for (const auto &s : patched)
            out.write((const char *)s.second.data(), SECTOR);

        out.close();
        if (!out) {
            error = "cannot write temporary file \"" + tmpFile + "\": " + strerror(errno);
            return NULL;
        }
    }

    Track track(TrackData::MODE2_FORM1, TrackData::SUBCHAN_NONE);
    auto it = patched.begin();
    long tmpIndex = 0;
    long s = 0;

    while (s < sectors_) {
        if (it != patched.end() && it->first == s) {
            long runStart = s;
            long tmpStart = tmpIndex;

            while (it != patched.end() && it->first == s) {
                ++it, ++s, ++tmpIndex;
            }

            track.append(SubTrack(SubTrack::DATA,
                                  TrackData(TrackData::MODE2_FORM1, TrackData::SUBCHAN_NONE,
                                            tmpFile, tmpStart * SECTOR, (s - runStart) * SECTOR)));
        } else {
            long next = (it != patched.end()) ? it->first : sectors_;

            track.append(
                SubTrack(SubTrack::DATA, TrackData(TrackData::MODE2_FORM1, TrackData::SUBCHAN_NONE,
                                                   path_, s * SECTOR, (next - s) * SECTOR)));
            s = next;
        }
    }

    if (sectors_ < MIN_TRACK_SECTORS) {
        track.append(
            SubTrack(SubTrack::DATA, TrackData(TrackData::MODE2_FORM1, TrackData::SUBCHAN_NONE,
                                               (MIN_TRACK_SECTORS - sectors_) * SECTOR)));
    }

    auto toc = std::make_unique<Toc>();
    toc->tocType(Toc::Type::CD_ROM_XA);
    toc->append(&track);

    return toc;
}

bool IsoImage::writeRelocated(long lba, const std::string &outPath, std::string &error)
{
    std::map<long, std::vector<uint8_t>> patched;

    if (!patchedSectors(lba, patched, error))
        return false;

    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "cannot open \"" + outPath + "\": " + strerror(errno);
        return false;
    }

    uint8_t buf[SECTOR];
    for (long s = 0; s < sectors_; s++) {
        auto it = patched.find(s);
        if (it != patched.end()) {
            out.write((const char *)it->second.data(), SECTOR);
        } else {
            if (!readSector(s, buf)) {
                error = error_;
                return false;
            }
            out.write((const char *)buf, SECTOR);
        }
    }

    out.close();
    if (!out) {
        error = "write error on \"" + outPath + "\"";
        return false;
    }

    return true;
}
