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

#ifndef __ISOIMAGE_H__
#define __ISOIMAGE_H__

#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class Toc;

// An ISO9660 image file that is written as the data session of a
// multi-session disc (Blue Book / Enhanced CD).
//
// ISO9660 stores absolute sector addresses, so an image only mounts from
// the address it was built for (mkisofs -C x,N). IsoImage finds every
// address field of the image (volume descriptors, path tables, directory
// records and Rock Ridge CE/CL/PL entries) and can relocate the image to any
// start address. Only the sectors holding such fields are rewritten; file
// data is read unchanged from the original image.
//
// Images that cannot be relocated safely (El Torito boot images, UDF
// bridge, HFS hybrid, partition tables, references outside of the image)
// are rejected by open().
class IsoImage
{
  public:
    static const long SECTOR_SIZE = 2048;

    // Returns true if 'path' looks like an ISO9660 image ("CD001" at
    // sector 16).
    static bool probe(const std::string &path);

    IsoImage();
    ~IsoImage();

    // Reads and analyzes the image. Returns false and sets 'error' if the
    // image is malformed or cannot be relocated.
    bool open(const std::string &path, std::string &error);

    const std::string &path() const { return path_; }
    const std::string &volumeId() const { return volumeId_; }

    // Image size in 2048 byte sectors.
    long sectors() const { return sectors_; }

    // Start address the image was built for (0, or N of mkisofs -C x,N).
    long baseLba() const { return baseLba_; }

    // Number of address fields found in the image metadata.
    size_t nofAddressFields() const { return fields_.size(); }

    // Builds a one-track CD_ROM_XA toc with a MODE2_FORM1 track that
    // records the image at 'lba'. If 'lba' differs from baseLba(), the
    // relocated metadata sectors are written to a temporary file. Returns
    // NULL and sets 'error' on failure.
    std::unique_ptr<Toc> makeToc(long lba, std::string &error);

    // Writes a complete relocated copy of the image to 'outPath'.
    bool writeRelocated(long lba, const std::string &outPath, std::string &error);

  private:
    enum FieldType {
        BOTH32, // 32 bit little endian followed by 32 bit big endian
        LE32,
        BE32,
        // Volume space size (BOTH32). Not an address: mkisofs/genisoimage and
        // xorriso store the image size here, even with -C x,N. Relocation
        // sets it to the new start address plus the image size, so that the
        // volume covers every sector its addresses refer to.
        VOLUME_SIZE
    };

    std::string path_;
    std::ifstream in_;
    long sectors_;
    long baseLba_;
    std::string volumeId_;
    int suspSkip_;
    bool suspFound_;
    uint64_t rootDotOffset_; // byte offset of the root "." record of the primary tree
    uint64_t spOffset_;      // byte offset of the SUSP "SP" entry in that record
    std::string error_;

    // byte offset in image -> field type
    std::map<uint64_t, FieldType> fields_;
    std::set<uint32_t> visitedDirs_;
    std::set<uint64_t> visitedContinuations_;

    bool fail(const std::string &msg);
    bool readBytes(uint64_t offset, uint8_t *buf, size_t len);
    bool readSector(long sector, uint8_t *buf);

    bool checkForeignStructures();
    bool isRootDotRecord(const uint8_t *rec, uint32_t extent) const;
    bool findBaseLba(uint32_t rootExtent, long firstSector);
    bool checkExtent(uint32_t extent, uint32_t size, const char *what);
    bool addField(uint64_t offset, FieldType type);
    bool scanVolumeDescriptor(const uint8_t *vd, uint64_t vdOffset, bool primary);
    bool scanPathTable(uint32_t location, uint32_t size, bool bigEndian);
    bool scanDirectory(uint32_t extent, uint32_t size, bool susp, int depth);
    bool scanSystemUse(const uint8_t *su, long len, uint64_t suOffset, int depth);
    bool detectSusp(uint32_t rootExtent);

    bool patchedSectors(long lba, std::map<long, std::vector<uint8_t>> &sectors,
                        std::string &error);
};

#endif
