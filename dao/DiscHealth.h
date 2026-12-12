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

// Data model of the 'disc-health' command: a read error scan of the audio
// area of a CD. Sectors are classified as
//
//  - clean:         read without error,
//  - correctable:   the first read was bad (SCSI error or C2 error pointers),
//                   but a re-read returned clean data. (The drive recovered
//                   the data, but it is not reliable.)
//  - uncorrectable: still bad after all re-reads: either C2 error pointers
//                   are set (the CIRC decoder could not correct the data) or
//                   the drive cannot read the sector at all.

#ifndef __DISC_HEALTH_H__
#define __DISC_HEALTH_H__

#include <atomic>
#include <string>
#include <vector>

struct DiscHealthOptions {
    int retries = 3;     // re-reads of a suspicious sector
    bool verify = false; // read every sector twice and compare
    long startLba = -1;  // first LBA to scan, < 0: start of the audio area
    long endLba = -1;    // last LBA to scan, < 0: end of the audio area
    int readSpeed = 0;   // for the report only, 0: maximum
    long maxErrors = 0;  // stop after this many uncorrectable sectors, 0: no limit
    // Set (e.g. from a signal handler) to stop the scan. The report then
    // contains the sectors scanned so far.
    const std::atomic<bool> *cancel = nullptr;
};

struct DiscHealthTrack {
    int number = 0;
    long startLba = 0;
    long endLba = 0; // inclusive
    bool audio = true;
    bool scanned = false; // (at least partly) covered by the scan
};

struct DiscHealthRange {
    enum Kind {
        CORRECTABLE,
        UNCORRECTABLE
    };
    enum Cause {
        RECOVERED, // CORRECTABLE: a bad read was recovered by re-reading
        UNSTABLE,  // CORRECTABLE: two reads returned different data (--verify)
        C2,        // UNCORRECTABLE: C2 error pointers are set
        UNREADABLE // UNCORRECTABLE: the drive reports a read error
    };

    Kind kind = CORRECTABLE;
    Cause cause = RECOVERED;
    long startLba = 0;
    long endLba = 0;    // inclusive
    int track = 0;      // track number the range is in
    int maxC2Bytes = 0; // largest number of C2 flagged bytes in a sector
    // Sense data of the (first) failed read, only for UNREADABLE.
    int senseKey = 0;
    int asc = 0;
    int ascq = 0;

    long sectors() const { return endLba - startLba + 1; }
};

struct DiscHealthSummary {
    long scanned = 0;
    long clean = 0;
    long correctable = 0;
    long uncorrectable = 0;
    long c2Sectors = 0;         // uncorrectable because of C2 error pointers
    long unreadableSectors = 0; // uncorrectable because of read errors
};

struct DiscHealthReport {
    std::string device;
    std::string driver;
    std::string scannedAt; // ISO 8601, UTC
    int readSpeed = 0;
    bool c2Supported = true; // false: the drive could not report C2 errors
    bool aborted = false;    // scan was stopped before it was finished
    std::string abortReason; // "cancelled", "drive" or "max-errors" if aborted
    bool verify = false;
    int retries = 0;

    long firstLba = 0;   // start of the first track
    long leadOutLba = 0; // start of the lead-out
    long scanStartLba = 0;
    long scanEndLba = -1; // inclusive; < scanStartLba if nothing was scanned

    std::vector<DiscHealthTrack> tracks;
    std::vector<DiscHealthRange> ranges;
    DiscHealthSummary summary;

    long audioSectors() const;
    bool hasErrors() const { return !ranges.empty(); }
};

// Outcome of examining one sector.
struct SectorHealth {
    enum Status {
        CLEAN,
        CORRECTABLE,
        UNCORRECTABLE
    };

    Status status = CLEAN;
    DiscHealthRange::Cause cause = DiscHealthRange::RECOVERED; // if not CLEAN
    int c2Bytes = 0;
    int senseKey = 0;
    int asc = 0;
    int ascq = 0;
};

// Accumulates per sector results into the summary and into coalesced ranges
// of adjacent sectors with the same kind and cause. Sectors must be added in
// ascending order.
class DiscHealthCollector
{
  public:
    explicit DiscHealthCollector(DiscHealthReport &report) : report_(report) {}

    void add(long lba, int track, const SectorHealth &s);

  private:
    DiscHealthReport &report_;
};

// Number of bits set in the C2 error pointer bytes of one sector (one bit per
// byte of audio data).
int discHealthC2Count(const unsigned char *c2, int len);

// Writes the report as JSON.
std::string discHealthToJson(const DiscHealthReport &report);

// Current time as ISO 8601 UTC string.
std::string discHealthTimestamp();

#endif
