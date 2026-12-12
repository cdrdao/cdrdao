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

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <sstream>

#include "DiscHealth.h"
#include "Msf.h"

long DiscHealthReport::audioSectors() const
{
    long n = 0;
    for (const auto &t : tracks) {
        if (t.audio)
            n += t.endLba - t.startLba + 1;
    }
    return n;
}

void DiscHealthCollector::add(long lba, int track, const SectorHealth &s)
{
    DiscHealthSummary &sum = report_.summary;

    sum.scanned++;

    if (s.status == SectorHealth::CLEAN) {
        sum.clean++;
        return;
    }

    DiscHealthRange::Kind kind = s.status == SectorHealth::CORRECTABLE
                                     ? DiscHealthRange::CORRECTABLE
                                     : DiscHealthRange::UNCORRECTABLE;

    if (kind == DiscHealthRange::CORRECTABLE) {
        sum.correctable++;
    } else {
        sum.uncorrectable++;
        if (s.cause == DiscHealthRange::C2)
            sum.c2Sectors++;
        else
            sum.unreadableSectors++;
    }

    if (!report_.ranges.empty()) {
        DiscHealthRange &last = report_.ranges.back();

        if (last.kind == kind && last.cause == s.cause && last.track == track &&
            last.endLba + 1 == lba) {
            last.endLba = lba;
            last.maxC2Bytes = std::max(last.maxC2Bytes, s.c2Bytes);
            return;
        }
    }

    DiscHealthRange r;
    r.kind = kind;
    r.cause = s.cause;
    r.startLba = r.endLba = lba;
    r.track = track;
    r.maxC2Bytes = s.c2Bytes;
    r.senseKey = s.senseKey;
    r.asc = s.asc;
    r.ascq = s.ascq;
    report_.ranges.push_back(r);
}

int discHealthC2Count(const unsigned char *c2, int len)
{
    int n = 0;

    for (int i = 0; i < len; i++)
        n += __builtin_popcount(c2[i]);

    return n;
}

std::string discHealthTimestamp()
{
    time_t now = time(nullptr);
    struct tm tmbuf;
    char buf[32];

#ifdef _WIN32
    gmtime_s(&tmbuf, &now);
#else
    gmtime_r(&now, &tmbuf);
#endif
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmbuf);
    return buf;
}

static std::string jsonString(const std::string &s)
{
    std::string out = "\"";

    for (unsigned char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += (char)c;
            }
        }
    }

    return out + "\"";
}

static std::string msfString(long lba)
{
    return Msf(lba).str();
}

static const char *kindName(DiscHealthRange::Kind k)
{
    return k == DiscHealthRange::CORRECTABLE ? "correctable" : "uncorrectable";
}

static const char *causeName(DiscHealthRange::Cause c)
{
    switch (c) {
    case DiscHealthRange::RECOVERED:
        return "recovered";
    case DiscHealthRange::UNSTABLE:
        return "unstable";
    case DiscHealthRange::C2:
        return "c2";
    case DiscHealthRange::UNREADABLE:
        return "unreadable";
    }
    return "unknown";
}

static std::string fixed(double v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%.3f", v);
    return buf;
}

std::string discHealthToJson(const DiscHealthReport &r)
{
    std::ostringstream o;
    const long span = r.leadOutLba - r.firstLba;
    const long audio = r.audioSectors();

    // Position of a sector along the program area: 0 is the start of the
    // first track (inner edge of the disc), 100 the lead-out (outer edge).
    auto pct = [&](long lba) { return span > 0 ? 100.0 * (lba - r.firstLba) / span : 0.0; };

    o << "{\n";
    o << "  \"version\": 1,\n";
    o << "  \"device\": " << jsonString(r.device) << ",\n";
    o << "  \"driver\": " << jsonString(r.driver) << ",\n";
    o << "  \"scannedAt\": " << jsonString(r.scannedAt) << ",\n";
    o << "  \"readSpeed\": " << r.readSpeed << ",\n";
    o << "  \"retries\": " << r.retries << ",\n";
    o << "  \"verify\": " << (r.verify ? "true" : "false") << ",\n";
    o << "  \"c2Supported\": " << (r.c2Supported ? "true" : "false") << ",\n";
    o << "  \"aborted\": " << (r.aborted ? "true" : "false") << ",\n";
    o << "  \"abortReason\": "
      << (r.aborted && !r.abortReason.empty() ? jsonString(r.abortReason) : "null") << ",\n";

    o << "  \"disc\": {\"firstLba\": " << r.firstLba << ", \"leadOutLba\": " << r.leadOutLba
      << ", \"audioSectors\": " << audio << ", \"totalSeconds\": " << fixed(audio / 75.0) << "},\n";
    o << "  \"scanRange\": {\"startLba\": " << r.scanStartLba << ", \"endLba\": " << r.scanEndLba
      << "},\n";

    o << "  \"tracks\": [";
    for (size_t i = 0; i < r.tracks.size(); i++) {
        const DiscHealthTrack &t = r.tracks[i];
        o << (i ? ",\n    " : "\n    ") << "{\"number\": " << t.number
          << ", \"startLba\": " << t.startLba << ", \"endLba\": " << t.endLba << ", \"kind\": \""
          << (t.audio ? "audio" : "data") << "\""
          << ", \"scanned\": " << (t.scanned ? "true" : "false") << "}";
    }
    o << (r.tracks.empty() ? "" : "\n  ") << "],\n";

    const DiscHealthSummary &s = r.summary;
    double errPct = s.scanned > 0 ? 100.0 * (s.correctable + s.uncorrectable) / s.scanned : 0.0;
    o << "  \"summary\": {\"scanned\": " << s.scanned << ", \"clean\": " << s.clean
      << ", \"correctable\": " << s.correctable << ", \"uncorrectable\": " << s.uncorrectable
      << ", \"c2Sectors\": " << s.c2Sectors << ", \"unreadableSectors\": " << s.unreadableSectors
      << ", \"errorPercent\": " << fixed(errPct) << "},\n";

    o << "  \"errors\": [";
    for (size_t i = 0; i < r.ranges.size(); i++) {
        const DiscHealthRange &e = r.ranges[i];
        o << (i ? ",\n    " : "\n    ") << "{\"startLba\": " << e.startLba
          << ", \"endLba\": " << e.endLba << ", \"sectors\": " << e.sectors() << ", \"start\": \""
          << msfString(e.startLba) << "\", \"end\": \"" << msfString(e.endLba)
          << "\", \"track\": " << e.track << ", \"kind\": \"" << kindName(e.kind)
          << "\", \"cause\": \"" << causeName(e.cause) << "\", \"maxC2Bytes\": " << e.maxC2Bytes
          << ", \"positionPct\": " << fixed(pct(e.startLba))
          << ", \"endPositionPct\": " << fixed(pct(e.endLba + 1));
        if (e.cause == DiscHealthRange::UNREADABLE) {
            o << ", \"sense\": {\"key\": " << e.senseKey << ", \"asc\": " << e.asc
              << ", \"ascq\": " << e.ascq << "}";
        }
        o << "}";
    }
    o << (r.ranges.empty() ? "" : "\n  ") << "]\n";
    o << "}\n";

    return o.str();
}
