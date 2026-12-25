#include <algorithm>
#include <cstring>
#include <unistd.h>
#include <sys/types.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/utsname.h>
#include <sys/wait.h>
#include <pwd.h>
#endif
#include <signal.h>
#include <fstream>
#include <functional>
#include <limits>
#include <unordered_map>
#include <sstream>
#include <vector>
#include <cassert>
#include <atomic>
#include <thread>

#include "cdrdao.h"
#include "dao.h"
#include "GenericMMC.h"
#include "trackdb/log.h"
#include "trackdb/TempFileManager.h"
#include "trackdb/Toc.h"
#include "trackdb/Cddb.h"
#include "trackdb/FormatConverter.h"
#include "Settings.h"
#include "port.h"

std::vector<cmdStruct> cmdInfo = {{BLANK, "blank", NEED_CDRW_W, 0, 0, 1, 0},
                                  {CDTEXT, "cdtext", NEED_CDR_R, 0, 0, 0, 0},
                                  {COPY_CD, "copy", NEED_CDR_W, 0, 0, 1, 0},
                                  {DISCID, "discid", NEED_CDR_R, 0, 0, 1, 0},
                                  {DISCID, "disc-id", NEED_CDR_R, 0, 0, 1, 0},
                                  {DISK_INFO, "disc-info", NEED_CDR_R, 0, 0, 1, 0},
                                  {DISK_INFO, "disk-info", NEED_CDR_R, 0, 0, 1, 0},
                                  {DISC_HEALTH, "disc-health", NEED_CDR_R, 0, 0, 1, 0},
                                  {EJECT, "eject", NEED_CDR_R, 0, 0, 0, 0},
                                  {DRIVE_INFO, "drive-info", NEED_CDR_R, 0, 0, 1, 0},
                                  {MSINFO, "msinfo", NEED_CDR_R, 0, 0, 1, 1, 1},
                                  {READ_CD, "read-cd", NEED_CDR_R, 1, 0, 1, 0},
                                  {READ_CDDB, "read-cddb", NO_DEVICE, 1, 1, 0, 0},
                                  {READ_TEST, "read-test", NO_DEVICE, 1, 1, 1, 0},
                                  {READ_TOC, "read-toc", NEED_CDR_R, 0, 0, 1, 1},
                                  {SIMULATE, "simulate", NEED_CDR_W, 1, 1, 1, 0, 1},
                                  {SHOW_DATA, "show-data", NO_DEVICE, 1, 1, 1, 0},
                                  {SHOW_TOC, "show-toc", NO_DEVICE, 1, 1, 0, 0, 1},
                                  {SCAN_BUS, "scanbus", NO_DEVICE, 0, 0, 1, 0},
                                  {TOC_INFO, "toc-info", NO_DEVICE, 1, 1, 1, 0, 1},
                                  {TOC_SIZE, "toc-size", NO_DEVICE, 1, 1, 1, 0, 1},
                                  {UNLOCK, "unlock", NEED_CDR_R, 0, 0, 1, 0},
                                  {SHOW_VERSION, "version", NO_DEVICE, 0, 0, 0, 0},
                                  {WRITE, "write", NEED_CDR_W, 1, 1, 1, 0, 1}};

DaoCommandLine::DaoCommandLine()
    : eject(false), swap(false), multiSession(false), fastToc(false), pause(false), readRaw(false),
      mode2Mixed(false), remoteMode(false), reload(false), force(false),
      continueOnReadErrors(false), onTheFly(false),
      writeSimulate(false), saveSettings(false), fullBurn(false), withCddb(false), taoSource(false),
      keepImage(false), overburn(false), writeSpeedControl(false), keep(false), printQuery(false),
      no_utf8(false)
{
    dataFilename = NULL;
    sourceScsiDevice = NULL;
    readingSpeed = -1;
    writingSpeed = -1;
    verbose = 2;
    session = 1;
    sessionGiven = false;
    allSessions = false;
    pause = true;
    mode2Mixed = true;
    remoteFd = -1;
    paranoiaMode = 3;
    cddbTimeout = 60;
    userCapacity = 0;
    taoSourceAdjust = -1;
    bufferUnderrunProtection = 1;
    writeSpeedControl = true;
    scsiDevice.clear();
#if defined(__FreeBSD__)
    fifoBuffers = 20;
#else
    fifoBuffers = 32;
#endif
    cddbServerList = {"gnudb.gnudb.org:80:/~cddb/cddb.cgi"};

    healthRetries = 3;
    healthVerify = false;
    healthStartLba = -1;
    healthEndLba = -1;
    healthMaxErrors = 2000;

    blankingMode = CdrDriver::BLANK_MINIMAL;
    readSubchanMode = TrackData::SUBCHAN_NONE;
}

void DaoCommandLine::printUsage()
{
    if (!command.has_value()) {
        log_message(0, "\nUsage: %s <command> [options] [toc-file...]", progName);
        log_message(0, "command:\n"
                       "  show-toc   - prints out toc and exits\n"
                       "  toc-info   - prints out short toc-file summary\n"
                       "  toc-size   - prints total number of blocks for toc\n"
                       "  read-toc   - create toc file from audio CD\n"
                       "  read-cd    - create toc and rip audio data from CD\n"
                       "  read-cddb  - contact CDDB server and add data as CD-TEXT to toc-file\n"
                       "  show-data  - prints out audio data and exits\n"
                       "  read-test  - reads all audio files and exits\n"
                       "  disc-info  - shows information about inserted medium\n"
                       "  disc-health - scans an audio CD and reports read errors as JSON\n"
                       "  disc-id    - prints out CDDB information\n"
                       "  msinfo     - shows multi session info, output is suited for scripts\n"
                       "  drive-info - shows drive information\n"
                       "  cdtext     - shows CD CD-TEXT content\n"
                       "  unlock     - unlock drive after failed writing\n"
                       "  blank      - blank a CD-RW\n"
                       "  scanbus    - scan for devices\n"
                       "  simulate   - shortcut for 'write --simulate'\n"
                       "  write      - writes CD\n"
                       "  copy       - copies CD\n"
                       "  eject      - ejects the medium\n"
                       "  version    - prints version\n");

        log_message(0,
                    "\n Try '%s <command> -h' to get a list of available "
                    "options\n",
                    progName);
        return;
    }

    switch (command.value()) {

    case SHOW_TOC:
        log_message(0, "\nUsage: %s show-toc [options] toc-file|iso-image...", progName);
        log_message(0, "options:\n"
                       "  -v #                    - sets verbose level\n"
                       "  --no-utf8               - don't show CD-TEXT as UTF-8\n");
        break;

    case SHOW_DATA:
        log_message(0, "\nUsage: %s show-data [--swap] [-v #] toc-file\n", progName);
        break;

    case READ_TEST:
        log_message(0, "\nUsage: %s read-test [-v #] toc-file\n", progName);
        break;

    case CDTEXT:
        log_message(0, "\nUsage: %s cdtext [options]\n", progName);
        log_message(
            0, "options:\n"
               "  -v #                    - sets verbose level\n"
               "  --no-utf8               - don't show CD-TEXT as UTF-8\n"
               "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-ROM reader\n"
               "  --driver <id>           - force usage of specified driver for source device\n");
        break;

    case EJECT:
        log_message(0, "\nUsage: %s eject [options]\n", progName);
        log_message(
            0, "options:\n"
               "  -v #                    - sets verbose level\n"
               "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-ROM reader\n"
               "  --driver <id>           - force usage of specified driver for source device\n");
        break;

    case SIMULATE:
        log_message(0, "\nUsage: %s simulate [options] toc-file|iso-image...", progName);
        log_message(0,
                    "options:\n"
                    "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                    "  --driver <id>           - force usage of specified driver\n"
                    "  --speed <writing-speed> - selects writing speed\n"
                    "  --multi                 - session will not be closed\n"
                    "  --overburn              - allow one to overburn a medium\n"
                    "  --full-burn             - force burning to the outer disk edge\n"
                    "                            with '--driver generic-mmc-raw'\n"
                    "  --capacity <minutes>    - sets disk capacity for '--full-burn'\n"
                    "                            you must specify this when using blanks bigger\n"
                    "                            than 80 min. (90,99,etc.)\n"
                    "                            because they seems like 80 min. blanks\n"
                    "  --eject                 - ejects cd after simulation\n"
                    "  --swap                  - swap byte order of audio files\n"
                    "  --buffers #             - sets fifo buffer size (min. 10)\n"
                    "  --reload                - reload the disk if necessary for writing\n"
                    "  --force                 - force execution of operation\n"
                    "  --tmpdir <path>         - sets directory for temporary wav files\n"
                    "  --keep                  - keep generated temp wav files after exit\n"
                    "  -v #                    - sets verbose level\n"
                    "  -n                      - no pause before writing\n");
        break;

    case WRITE:
        log_message(0, "\nUsage: %s write [options] toc-file|iso-image...", progName);
        log_message(0,
                    "options:\n"
                    "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                    "  --driver <id>           - force usage of specified driver\n"
                    "  --simulate              - just perform a write simulation\n"
                    "  --speed <writing-speed> - selects writing speed\n"
                    "  --multi                 - session will not be closed\n"
                    "  --buffer-under-run-protection #\n"
                    "                          - 0: disable buffer under run protection\n"
                    "                            1: enable buffer under run protection (default)\n"
                    "  --write-speed-control # - 0: disable writing speed control by the drive\n"
                    "                            1: enable writing speed control (default)\n"
                    "  --overburn              - allow one to overburn a medium\n"
                    "  --full-burn             - force burning to the outer disk edge\n"
                    "                            with '--driver generic-mmc-raw'\n"
                    "  --capacity <minutes>    - sets disk capacity for '--full-burn'\n"
                    "                            you must specify this when using blanks bigger\n"
                    "                            than 80 min. (90,99,etc.)\n"
                    "                            because they seems like 80 min. blanks\n"
                    "  --eject                 - ejects cd after writing or simulation\n"
                    "  --swap                  - swap byte order of audio files\n"
                    "  --buffers #             - sets fifo buffer size (min. 10)\n"
                    "  --reload                - reload the disk if necessary for writing\n"
                    "  --force                 - force execution of operation\n"
                    "  --tmpdir <path>         - sets directory for temporary wav files\n"
                    "  --keep                  - keep generated temp wav files after exit\n"
                    "  -v #                    - sets verbose level\n"
                    "  -n                      - no pause before writing\n");
        break;

    case READ_TOC:
        log_message(0, "\nUsage: %s read-toc [options] [toc-file]", progName);
        log_message(0,
                    "options:\n"
                    "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-ROM reader\n"
                    "  --driver <id>    - force usage of specified driver for source device\n"
                    "  --datafile <filename>   - name of data file placed in toc-file\n"
                    "  --session #             - select session\n"
                    "  --all-sessions          - read all sessions, session N to <name>.sN.toc\n"
                    "  --fast-toc              - do not extract pre-gaps and index marks\n"
                    "  --read-raw              - select raw sectors modes for data tracks\n"
                    "  --no-mode2-mixed        - don't switch to mode2_mixed\n"
                    "  --rspeed <read-speed>   - selects reading speed\n"
                    "  --read-subchan <mode>   - defines sub-channel reading mode\n"
                    "                            <mode> = rw | rw_raw\n"
                    "  --tao-source            - indicate that source CD was written in TAO mode\n"
                    "  --tao-source-adjust #   - # of link blocks for TAO source CDs (def. 2)\n"
                    "  --with-cddb             - retrieve CDDB CD-TEXT data while copying\n"
                    "  --cddb-servers <list>   - sets space separated list of CDDB servers\n"
                    "  --cddb-timeout #        - timeout in seconds for CDDB server communication\n"
                    "  --cddb-directory <path> - path to local CDDB directory where fetched\n"
                    "                            CDDB records will be stored\n"
                    "  --force                 - force execution of operation\n"
                    "  --no-utf8               - don't show CD-TEXT as UTF-8\n"
                    "  -v #                    - sets verbose level\n");
        break;

    case DISK_INFO:
        log_message(0, "\nUsage: %s disc-info [options]", progName);
        log_message(0, "options:\n"
                       "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                       "  --driver <id>           - force usage of specified driver\n"
                       "  -v #                    - sets verbose level\n");
        break;

    case DISC_HEALTH:
        log_message(0, "\nUsage: %s disc-health [options]", progName);
        log_message(0,
                    "options:\n"
                    "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-ROM reader\n"
                    "  --driver <id>           - force usage of specified driver\n"
                    "  --rspeed <read-speed>   - selects reading speed (default: 4)\n"
                    "  --retries #             - re-reads of a suspicious sector (default: 3)\n"
                    "  --verify                - read all sectors twice and compare the data\n"
                    "  --start-lba #           - first sector to scan (default: start of audio)\n"
                    "  --end-lba #             - last sector to scan (default: end of audio)\n"
                    "  --max-errors #          - stop after # uncorrectable sectors, 0: no limit\n"
                    "                            (default: 2000)\n"
                    "  --report <file>         - write the JSON report to file instead of stdout\n"
                    "  -v #                    - sets verbose level\n"
                    "\nThe JSON report is written to stdout, messages go to stderr.\n"
                    "Exit status: 0 no errors found, 1 failure, 2 read errors found.\n");
        break;

    case DISCID:
        log_message(0, "\nUsage: %s disc-id [options]", progName);
        log_message(0,
                    "options:\n"
                    "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                    "  --driver <id>           - force usage of specified driver\n"
                    "  --cddb-servers <list>   - sets space separated list of CDDB servers\n"
                    "  --cddb-timeout #        - timeout in seconds for CDDB server communication\n"
                    "  --cddb-directory <path> - path to local CDDB directory where fetched\n"
                    "                            CDDB records will be stored\n"
                    "  --query-string          - prints out CDDB query only\n"
                    "  -v #                    - sets verbose level\n");
        break;

    case READ_CD:
        log_message(0, "\nUsage: %s read-cd [options] toc-file", progName);
        log_message(0,
                    "options:\n"
                    "  --datafile <filename>   - name of data file placed in toc-file\n"
                    "  --session #             - select session\n"
                    "  --all-sessions          - read all sessions, session N to <name>.sN.toc\n"
                    "  --fast-toc              - do not extract pre-gaps and index marks\n"
                    "  --read-raw              - read raw data sectors (including L-EC data)\n"
                    "  --no-mode2-mixed        - don't switch to mode2_mixed\n"
                    "  --rspeed <read-speed>   - selects reading speed\n"
                    "  --read-subchan <mode>   - defines sub-channel reading mode\n"
                    "                            <mode> = rw | rw_raw\n"
                    "  --tao-source            - indicate that source CD was written in TAO mode\n"
                    "  --tao-source-adjust #   - # of link blocks for TAO source CDs (def. 2)\n"
                    "  --paranoia-mode #       - DAE paranoia mode (0..3)\n"
                    "  --continue-on-read-errors - replace unreadable audio with silence\n"
                    "  --with-cddb             - retrieve CDDB CD-TEXT data while copying\n"
                    "  --cddb-servers <list>   - sets space separated list of CDDB servers\n"
                    "  --cddb-timeout #        - timeout in seconds for CDDB server communication\n"
                    "  --cddb-directory <path> - path to local CDDB directory where fetched\n"
                    "                            CDDB records will be stored\n"
                    "  --no-utf8               - don't show CD-TEXT as UTF-8\n"
                    "  --force                 - force execution of operation\n"
                    "  -v #                    - sets verbose level\n");
        break;

    case TOC_INFO:
        log_message(0, "\nUsage: %s toc-info [options] toc-file|iso-image...", progName);
        log_message(0, "options:\n"
                       "  -v #                    - sets verbose level\n");
        break;

    case TOC_SIZE:
        log_message(0, "\nUsage: %s toc-size [options] toc-file|iso-image...", progName);
        log_message(0, "options:\n"
                       "  -v #                    - sets verbose level\n");
        break;

    case BLANK:
        log_message(0, "\nUsage: %s blank [options]", progName);
        log_message(0, "options:\n"
                       "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                       "  --driver <id>           - force usage of specified driver\n"
                       "  --speed <writing-speed> - selects writing speed\n"
                       "  --blank-mode <mode>     - blank mode ('full', 'minimal')\n"
                       "  --eject                 - ejects cd after writing or simulation\n"
                       "  -v #                    - sets verbose level\n");
        break;

    case SCAN_BUS:
        log_message(0, "\nUsage: %s scan-bus [-v #]\n", progName);
        break;

    case UNLOCK:
        log_message(0, "\nUsage: %s unlock [options]", progName);
        log_message(0, "options:\n"
                       "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                       "  --driver <id>           - force usage of specified driver\n"
                       "  --reload                - reload the disk if necessary for writing\n"
                       "  --eject                 - ejects cd after unlocking\n"
                       "  -v #                    - sets verbose level\n");
        break;

    case DRIVE_INFO:
        log_message(0, "\nUsage: %s drive-info [options]", progName);
        log_message(0, "options:\n"
                       "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                       "  --driver <id>           - force usage of specified driver\n"
                       "  -v #                    - sets verbose level\n");
        break;

    case COPY_CD:
        log_message(0, "\nUsage: %s copy [options]", progName);
        log_message(
            0, "options:\n"
               "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
               "  --source-device {<x,y,z>|device} - sets SCSI device of CD-ROM reader\n"
               "  --driver <id>           - force usage of specified driver\n"
               "  --source-driver <id>    - force usage of specified driver for source device\n"
               "  --simulate              - just perform a copy simulation\n"
               "  --speed <writing-speed> - selects writing speed\n"
               "  --rspeed <read-speed>   - selects reading speed\n"
               "  --multi                 - session will not be closed\n"
               "  --buffer-under-run-protection #\n"
               "                          - 0: disable buffer under run protection\n"
               "                            1: enable buffer under run protection (default)\n"
               "  --write-speed-control # - 0: disable writing speed control by the drive\n"
               "                            1: enable writing speed control (default)\n"
               "  --overburn              - allow one to overburn a medium\n"
               "  --full-burn             - force burning to the outer disk edge\n"
               "                            with '--driver generic-mmc-raw'\n"
               "  --capacity <minutes>    - sets disk capacity for '--full-burn'\n"
               "                            you must specify this when using blanks bigger\n"
               "                            than 80 min. (90,99,etc.)\n"
               "                            because they seems like 80 min. blanks\n"
               "  --eject                 - ejects cd after writing or simulation\n"
               "  --swap                  - swap byte order of audio files\n"
               "  --on-the-fly            - perform on-the-fly copy, no image file is created\n"
               "  --datafile <filename>   - name of temporary data file\n"
               "  --buffers #             - sets fifo buffer size (min. 10)\n"
               "  --session #             - copy only this session (default: all)\n"
               "  --fast-toc              - do not extract pre-gaps and index marks\n"
               "  --read-subchan <mode>   - defines sub-channel reading mode\n"
               "                            <mode> = rw | rw_raw\n"
               "  --keepimage             - the image will not be deleted after copy\n"
               "  --tao-source            - indicate that source CD was written in TAO mode\n"
               "  --tao-source-adjust #   - # of link blocks for TAO source CDs (def. 2)\n"
               "  --paranoia-mode #       - DAE paranoia mode (0..3)\n"
               "  --continue-on-read-errors - replace unreadable audio with silence\n"
               "  --reload                - reload the disk if necessary for writing\n"
               "  --force                 - force execution of operation\n"
               "  --with-cddb             - retrieve CDDB CD-TEXT data while copying\n"
               "  --cddb-servers <list>   - sets space separated list of CDDB servers\n"
               "  --cddb-timeout #        - timeout in seconds for CDDB server communication\n"
               "  --cddb-directory <path> - path to local CDDB directory where fetched\n"
               "                            CDDB records will be stored\n"
               "  -v #                    - sets verbose level\n"
               "  -n                      - no pause before writing\n");
        break;

    case READ_CDDB:
        log_message(0, "\nUsage: %s read-cddb [options] toc-file", progName);
        log_message(0,
                    "options:\n"
                    "  --cddb-servers <list>   - sets space separated list of CDDB servers\n"
                    "  --cddb-timeout #        - timeout in seconds for CDDB server communication\n"
                    "  --cddb-directory <path> - path to local CDDB directory where fetched\n"
                    "                            CDDB records will be stored\n"
                    "  -v #                    - sets verbose level\n");
        break;

    case MSINFO:
        log_message(0, "\nUsage: %s msinfo [options] [toc-file|iso-image...]", progName);
        log_message(0, "options:\n"
                       "  --device [proto:]{<x,y,z>|device} - sets SCSI device of CD-writer\n"
                       "  --driver <id>           - force usage of specified driver\n"
                       "  --reload                - reload the disk if necessary for writing\n"
                       "  --no-utf8               - don't show CD-TEXT as UTF-8\n"
                       "  -v #                    - sets verbose level\n");
        break;

    default:
        log_message(0, "Sorry, no help available for command %d :-(\n", static_cast<int>(*command));
        break;
    }
}

void DaoCommandLine::importSettings(Settings *settings)
{
    const char *sval;
    const int *ival;

    DaoCommand cmd = command.value();

    if (cmd == SIMULATE || cmd == WRITE || cmd == COPY_CD) {
        if ((sval = settings->getString(Settings::setWriteDriver)) != NULL) {
            driverId = sval;
        }

        if ((sval = settings->getString(Settings::setWriteDevice)) != NULL) {
            scsiDevice = sval;
        }

        if ((ival = settings->getInteger(Settings::setWriteSpeed)) != NULL && *ival >= 0) {
            writingSpeed = *ival;
        }

        if ((ival = settings->getInteger(Settings::setWriteBuffers)) != NULL && *ival >= 10) {
            fifoBuffers = *ival;
        }
        if ((ival = settings->getInteger(Settings::setUserCapacity)) != NULL && *ival >= 0) {
            userCapacity = *ival;
        }
        if ((ival = settings->getInteger(Settings::setFullBurn)) != NULL && *ival >= 0) {
            fullBurn = *ival;
        }
    }

    if (cmd == READ_CD || cmd == READ_TOC) {
        if ((sval = settings->getString(Settings::setReadDriver)) != NULL) {
            driverId = sval;
        }

        if ((sval = settings->getString(Settings::setReadDevice)) != NULL) {
            scsiDevice = sval;
        }

        if ((ival = settings->getInteger(Settings::setReadParanoiaMode)) != NULL && *ival >= 0) {
            paranoiaMode = *ival;
        }
    }

    if (cmd == COPY_CD) {
        if ((sval = settings->getString(Settings::setReadDriver)) != NULL) {
            sourceDriverId = sval;
        }

        if ((sval = settings->getString(Settings::setReadDevice)) != NULL) {
            sourceScsiDevice = strdupCC(sval);
        }

        if ((ival = settings->getInteger(Settings::setReadParanoiaMode)) != NULL && *ival >= 0) {
            paranoiaMode = *ival;
        }
    }

    if (cmd == BLANK || cmd == DISK_INFO || cmd == MSINFO || cmd == UNLOCK || cmd == DISCID ||
        cmd == DRIVE_INFO || cmd == DISC_HEALTH) {
        if ((sval = settings->getString(Settings::setWriteDriver)) != NULL) {
            driverId = sval;
        }

        if ((sval = settings->getString(Settings::setWriteDevice)) != NULL) {
            scsiDevice = sval;
        }
    }

    if (cmd == READ_CDDB || cmd == COPY_CD || cmd == READ_TOC || cmd == READ_CD || cmd == DISCID) {
        std::vector<std::string> sl;
        settings->getStrings(Settings::setCddbServerList, sl);
        if (sl.size())
            cddbServerList = sl;

        if ((sval = settings->getString(Settings::setCddbDbDir)) != NULL) {
            cddbLocalDbDir = sval;
        }

        if ((ival = settings->getInteger(Settings::setCddbTimeout)) != NULL && *ival > 0) {
            cddbTimeout = *ival;
        }
        if ((sval = settings->getString(Settings::setTmpFileDir)) != NULL) {
            tmpFileDir = sval;
        }
    }

    if ((ival = settings->getInteger(Settings::setReadSpeed)) != NULL && *ival >= 0) {
        readingSpeed = *ival;
    }
}

void DaoCommandLine::exportSettings(Settings *settings)
{
    DaoCommand cmd = *command;

    if (cmd == SIMULATE || cmd == WRITE || cmd == COPY_CD) {
        if (!driverId.empty())
            settings->set(Settings::setWriteDriver, driverId.c_str());

        if (!scsiDevice.empty())
            settings->set(Settings::setWriteDevice, scsiDevice.c_str());

        if (writingSpeed >= 0) {
            settings->set(Settings::setWriteSpeed, writingSpeed);
        }

        if (fifoBuffers > 0) {
            settings->set(Settings::setWriteBuffers, fifoBuffers);
        }

        if (fullBurn > 0) {
            settings->set(Settings::setFullBurn, fullBurn);
        }

        if (userCapacity > 0) {
            settings->set(Settings::setUserCapacity, userCapacity);
        }
    }

    if (cmd == READ_CD) {
        if (!driverId.empty())
            settings->set(Settings::setReadDriver, driverId.c_str());

        if (!scsiDevice.empty())
            settings->set(Settings::setReadDevice, scsiDevice.c_str());

        settings->set(Settings::setReadParanoiaMode, paranoiaMode);
    }

    if (cmd == COPY_CD) {
        if (!sourceDriverId.empty())
            settings->set(Settings::setReadDriver, sourceDriverId.c_str());

        if (sourceScsiDevice != NULL)
            settings->set(Settings::setReadDevice, sourceScsiDevice);

        settings->set(Settings::setReadParanoiaMode, paranoiaMode);
    }

    if (cmd == BLANK || cmd == DISK_INFO || cmd == MSINFO || cmd == UNLOCK || cmd == DISCID ||
        cmd == DRIVE_INFO || cmd == DISC_HEALTH) {
        if (!driverId.empty())
            settings->set(Settings::setWriteDriver, driverId.c_str());

        if (!scsiDevice.empty())
            settings->set(Settings::setWriteDevice, scsiDevice.c_str());
    }

    if (cmd == READ_CDDB ||
        (withCddb && (cmd == COPY_CD || cmd == READ_TOC || cmd == READ_CD || cmd == DISCID))) {
        if (cddbServerList.size()) {
            settings->set(Settings::setCddbServerList, cddbServerList);
        }

        if (!cddbLocalDbDir.empty()) {
            settings->set(Settings::setCddbDbDir, cddbLocalDbDir.c_str());
        }

        if (cddbTimeout > 0) {
            settings->set(Settings::setCddbTimeout, cddbTimeout);
        }
    }

    if (readingSpeed >= 0) {
        settings->set(Settings::setReadSpeed, readingSpeed);
    }

    if (cmd == SHOW_TOC || cmd == SIMULATE || cmd == WRITE || cmd == TOC_INFO || cmd == TOC_SIZE) {
        if (tmpFileDir.size())
            settings->set(Settings::setTmpFileDir, tmpFileDir.c_str());
    }
}

int DaoCommandLine::parseCmdLine(const std::vector<std::string> &args, Settings *settings)
{
    // The command is always the first argument.
    if (args.empty())
        return 1;

    const auto cmdIt =
        std::find_if(std::begin(cmdInfo), std::end(cmdInfo),
                     [&](const cmdStruct &c) { return c.str == args.front(); });
    if (cmdIt == std::end(cmdInfo)) {
        log_message(-2, "Illegal command: %s", args.front().c_str());
        return 1;
    }
    commandInfo = *cmdIt;
    command = cmdIt->cmd;

    // retrieve settings from $HOME/.cdrdao for given command
    importSettings(settings);

    // Long options. Every option either takes no argument or exactly one, so
    // options and positional arguments (toc files) can be freely mixed
    // without ambiguity. A handler returns false after reporting an error.
    struct Option {
        bool hasArg;
        std::function<bool(const std::string &)> handler;
    };

    auto flag = [](bool &var, bool value = true) {
        return Option{false, [&var, value](const std::string &) {
                          var = value;
                          return true;
                      }};
    };
    auto text = [](std::string &var) {
        return Option{true, [&var](const std::string &v) {
                          var = v;
                          return true;
                      }};
    };
    auto cstr = [](const char *&var) {
        return Option{true, [&var](const std::string &v) {
                          var = strdupCC(v.c_str());
                          return true;
                      }};
    };
    auto number = [](int &var, int min, int max, const char *what, bool *given = nullptr) {
        return Option{true, [&var, min, max, what, given](const std::string &v) {
                          long n = atol(v.c_str());
                          if (n < min || n > max) {
                              log_message(-2, "%s: %s", what, v.c_str());
                              return false;
                          }
                          var = static_cast<int>(n);
                          if (given)
                              *given = true;
                          return true;
                      }};
    };
    constexpr int NO_MIN = std::numeric_limits<int>::min();
    constexpr int NO_MAX = std::numeric_limits<int>::max();

    bool clear_default_servers = true;

    const std::unordered_map<std::string, Option> options = {
        {"device", text(scsiDevice)},
        {"source-device", cstr(sourceScsiDevice)},
        {"driver", text(driverId)},
        {"source-driver", text(sourceDriverId)},
        {"datafile", cstr(dataFilename)},
        {"cddb-directory", text(cddbLocalDbDir)},
        {"tmpdir", text(tmpFileDir)},

        {"rspeed", number(readingSpeed, 0, NO_MAX, "Illegal reading speed")},
        {"speed", number(writingSpeed, 0, NO_MAX, "Illegal writing speed")},
        {"capacity", number(userCapacity, 0, NO_MAX, "Illegal disk capacity (minutes)")},
        {"paranoia-mode", number(paranoiaMode, 0, NO_MAX, "Illegal paranoia mode")},
        {"retries", number(healthRetries, 0, 1000, "Illegal number of retries")},
        {"start-lba", number(healthStartLba, 0, NO_MAX, "Illegal start LBA")},
        {"end-lba", number(healthEndLba, 0, NO_MAX, "Illegal end LBA")},
        {"max-errors", number(healthMaxErrors, 0, NO_MAX, "Illegal maximum number of errors")},
        {"report", text(healthReport)},
        {"buffers", number(fifoBuffers, NO_MIN, NO_MAX, "Illegal number of buffers")},
        {"session", number(session, 1, NO_MAX, "Illegal session number", &sessionGiven)},
        {"cddb-timeout", number(cddbTimeout, 1, NO_MAX, "Illegal CDDB timeout")},
        {"tao-source-adjust",
         number(taoSourceAdjust, 0, 99, "Illegal number of TAO link blocks")},
        {"buffer-under-run-protection",
         number(bufferUnderrunProtection, 0, 1,
                "Illegal value for option --buffer-under-run-protection")},
        {"write-speed-control",
         Option{true,
                [this](const std::string &v) {
                    int val = atoi(v.c_str());
                    if (val < 0 || val > 1) {
                        log_message(-2, "Illegal value for option --write-speed-control: %s",
                                    v.c_str());
                        return false;
                    }
                    writeSpeedControl = val;
                    return true;
                }}},

        {"remote",
         Option{true,
                [this](const std::string &v) {
                    remoteFd = atoi(v.c_str());
                    if (remoteFd < 0) {
                        log_message(-2, "Invalid remote message file descriptor: %s", v.c_str());
                        return false;
                    }
                    remoteMode = true;
                    return true;
                }}},
        {"blank-mode",
         Option{true,
                [this](const std::string &v) {
                    if (v == "full")
                        blankingMode = CdrDriver::BLANK_FULL;
                    else if (v == "minimal")
                        blankingMode = CdrDriver::BLANK_MINIMAL;
                    else {
                        log_message(-2, "Illegal blank mode. Valid values: full minimal");
                        return false;
                    }
                    return true;
                }}},
        {"read-subchan",
         Option{true,
                [this](const std::string &v) {
                    if (v == "rw")
                        readSubchanMode = TrackData::SUBCHAN_RW;
                    else if (v == "rw_raw")
                        readSubchanMode = TrackData::SUBCHAN_RW_RAW;
                    else {
                        log_message(-2, "Invalid argument after --read-subchan: %s", v.c_str());
                        return false;
                    }
                    return true;
                }}},
        {"cddb-servers",
         Option{true,
                [this, &clear_default_servers](const std::string &v) {
                    if (clear_default_servers) {
                        clear_default_servers = false;
                        cddbServerList.clear();
                    }
                    std::stringstream iss(v);
                    std::string parsed;
                    while (std::getline(iss, parsed, ' '))
                        cddbServerList.push_back(parsed);
                    return true;
                }}},

        {"eject", flag(eject)},
        {"swap", flag(swap)},
        {"query-string", flag(printQuery)},
        {"multi", flag(multiSession)},
        {"all-sessions", flag(allSessions)},
        {"simulate", flag(writeSimulate)},
        {"fast-toc", flag(fastToc)},
        {"read-raw", flag(readRaw)},
        {"no-mode2-mixed", flag(mode2Mixed, false)},
        {"reload", flag(reload)},
        {"no-utf8", flag(no_utf8)},
        {"force", flag(force)},
        {"keep", flag(keep)},
        {"on-the-fly", flag(onTheFly)},
        {"continue-on-read-errors", flag(continueOnReadErrors)},
        {"save", flag(saveSettings)},
        {"tao-source", flag(taoSource)},
        {"keepimage", flag(keepImage)},
        {"overburn", flag(overburn)},
        {"full-burn", flag(fullBurn)},
        {"with-cddb", flag(withCddb)},
        {"verify", flag(healthVerify)},
    };

    std::vector<std::string> positional;
    bool endOfOptions = false;

    for (size_t i = 1; i < args.size(); i++) {
        const std::string &arg = args[i];

        // Anything else than an option is a positional argument (toc file).
        // A lone "-" is positional too, and "--" ends the option list.
        if (endOfOptions || arg.size() < 2 || arg[0] != '-') {
            positional.push_back(arg);
            continue;
        }

        if (arg == "--") {
            endOfOptions = true;
            continue;
        }

        if (arg[1] != '-') {
            // Short options.
            switch (arg[1]) {
            case 'h':
                return 1;

            case 'n':
                pause = false;
                break;

            case 'v':
                if (arg.size() > 2) {
                    verbose = atoi(arg.c_str() + 2);
                } else if (i + 1 < args.size()) {
                    verbose = atoi(args[++i].c_str());
                } else {
                    log_message(-2, "Missing argument after: %s", arg.c_str());
                    return 1;
                }
                break;

            default:
                log_message(-2, "Illegal option: %s", arg.c_str());
                return 1;
            }
            continue;
        }

        const std::string name = arg.substr(2);
        if (name == "help")
            return 1;

        const auto opt = options.find(name);
        if (opt == options.end()) {
            log_message(-2, "Illegal option: %s", arg.c_str());
            return 1;
        }

        std::string value;
        if (opt->second.hasArg) {
            if (i + 1 >= args.size()) {
                log_message(-2, "Missing argument after: %s", arg.c_str());
                return 1;
            }
            value = args[++i];
        }

        if (!opt->second.handler(value))
            return 1;
    }

    if (commandInfo.needTocFile && positional.empty()) {
        log_message(-2, "Missing toc-file.");
        return 1;
    }

    if (positional.size() > 1 && !commandInfo.multipleTocFiles) {
        log_message(-2, "Expecting only one toc-file.");
        return 1;
    }

    if (command == DISC_HEALTH && healthStartLba >= 0 && healthEndLba >= 0 &&
        healthEndLba < healthStartLba) {
        log_message(-2, "--end-lba must not be smaller than --start-lba.");
        return 1;
    }

    tocFiles = std::move(positional);

    if (!tocFiles.empty())
        tocFile = tocFiles.front();

    // 'msinfo' with toc files computes the session layout offline, without
    // a drive.
    if (command == MSINFO && !tocFiles.empty()) {
        commandInfo.requiredDevice = NO_DEVICE;
        commandInfo.tocParse = true;
        commandInfo.tocCheck = false;
    }

    return 0;
}

// Commit settings to overall system. Export them.
void DaoCommandLine::commitSettings(Settings *settings, const char *settingsPath)
{
    if (tmpFileDir.size())
        tempFileManager.setTempDirectory(tmpFileDir.c_str());

    tempFileManager.setKeepTemps(keep);

    if (saveSettings && settingsPath != NULL) {
        // If we're saving our settings, give up root privileges and
        // exit. The --save option is only compiled in if setreuid() is
        // available (because it could be used for a local root exploit).
        if (giveUpRootPrivileges()) {
            exportSettings(settings);
            settings->write(settingsPath);
        }
        exit(0);
    }
}

Cdrdao::Cdrdao(std::optional<DaoCommandLine> options)
{
    if (options.has_value()) {
        errPrintParams.no_utf8 = options->no_utf8;
        filePrintParams.no_utf8 = options->no_utf8;
    } else {
        errPrintParams.no_utf8 = false;
        filePrintParams.no_utf8 = false;
    }
}

void Cdrdao::showDriveInfo(const DriveInfo *i)
{
    if (i == NULL) {
        log_message(0, "No drive information available.");
        return;
    }

    printf("Maximum reading speed: %d kB/s\n", i->maxReadSpeed);
    printf("Current reading speed: %d kB/s\n", i->currentReadSpeed);
    printf("Maximum writing speed: %d kB/s\n", i->maxWriteSpeed);
    printf("Current writing speed: %d kB/s\n", i->currentWriteSpeed);
    printf("BurnProof supported: %s\n", i->burnProof ? "yes" : "no");
    printf("JustLink supported: %s\n", i->ricohJustLink ? "yes" : "no");
    printf("JustSpeed supported: %s\n", i->ricohJustSpeed ? "yes" : "no");
}

void Cdrdao::showTocInfo(const Toc *toc, const std::string &tocFile)
{
    long len = toc->length().lba() * AUDIO_BLOCK_LEN;
    len >>= 20;

    printf("%s: %d tracks, length %s, %ld blocks, %ld MB\n", tocFile.c_str(), toc->nofTracks(),
           toc->length().str(), toc->length().lba(), len);
}

void Cdrdao::showTocSize(const Toc *toc, const std::string &tocFile)
{
    printf("%ld\n", toc->length().lba());
}

void Cdrdao::showToc(Toc *toc, DaoCommandLine &options)
{
    const Track *t;
    Msf start, end, index;
    int i;
    int n;
    int tcount = 1;
    char buf[14];

    printf("TOC TYPE: %s\n", Toc::tocType2String(toc->tocType()));

    if (toc->catalogValid()) {
        for (i = 0; i < 13; i++)
            buf[i] = toc->catalog(i) + '0';
        buf[13] = 0;

        printf("CATALOG NUMBER: %s\n", buf);
    }

    if (options.verbose > 2) {
        for (const auto &item : toc->globalCdTextItems()) {
            if (!item.empty()) {
                std::cout << "          ";
                item.print(std::cout, filePrintParams);
                std::cout << "\n";
            }
        }
    }

    TrackIterator itr(toc);

    for (t = itr.first(start, end); t != NULL; t = itr.next(start, end)) {
        if (tcount > 1)
            printf("\n");

        printf("TRACK %2d  Mode %s", tcount, TrackData::mode2String(t->type()).c_str());

        if (t->subChannelType() != TrackData::SUBCHAN_NONE)
            printf(" %s", TrackData::subChannelMode2String(t->subChannelType()).c_str());

        printf(":\n");

        if (t->type() == TrackData::AUDIO) {
            if (t->isrcValid()) {
                printf("          ISRC %c%c %c%c%c %c%c %c%c%c%c%c\n", t->isrcCountry(0),
                       t->isrcCountry(1), t->isrcOwner(0), t->isrcOwner(1), t->isrcOwner(2),
                       t->isrcYear(0) + '0', t->isrcYear(1) + '0', t->isrcSerial(0) + '0',
                       t->isrcSerial(1) + '0', t->isrcSerial(2) + '0', t->isrcSerial(3) + '0',
                       t->isrcSerial(4) + '0');
            }
        }
        printf("          COPY%sPERMITTED\n", t->copyPermitted() ? " " : " NOT ");

        if (t->type() == TrackData::AUDIO) {
            printf("          %sPRE-EMPHASIS\n", t->preEmphasis() ? "" : "NO ");
            printf("          %s CHANNEL AUDIO\n", t->audioType() == 0 ? "TWO" : "FOUR");
        }

        if (t->start().lba() != 0) {
            printf("          PREGAP %s(%6ld)\n", t->start().str(), t->start().lba());
        }
        printf("          START  %s(%6ld)\n", start.str(), start.lba());
        n = t->nofIndices();
        for (i = 0; i < n; i++) {
            index = start + t->getIndex(i);
            printf("          INDEX %2d %s(%6ld)\n", i + 2, index.str(), index.lba());
        }

        printf("          END%c   %s(%6ld)\n", t->isPadded() ? '*' : ' ', end.str(), end.lba());

        if (options.verbose > 2) {
            for (const auto &item : t->getCdTextItems()) {
                if (!item.empty()) {
                    std::cout << "          ";
                    item.print(std::cout, filePrintParams);
                    std::cout << "\n";
                }
            }
        }

        tcount++;
    }
}

void Cdrdao::showData(const Toc *toc, bool swap)
{
    long length = toc->length().lba();
    Sample buf[SAMPLES_PER_BLOCK];
    int i;
    unsigned long sampleNr = 0;
    long lba = 150;

    TocReader reader(toc);

    if (reader.openData() != 0) {
        log_message(-2, "Cannot open audio data.");
        return;
    }

    while (length > 0) {
        if (reader.readSamples(buf, SAMPLES_PER_BLOCK) != SAMPLES_PER_BLOCK) {
            log_message(-2, "Read of audio data failed.");
            return;
        }
        lba++;

        if (swap) {
            swapSamples(buf, SAMPLES_PER_BLOCK);
        }

        for (i = 0; i < SAMPLES_PER_BLOCK; i++) {
            printf("%7lu:%6d %6d\n", sampleNr, buf[i].left(), buf[i].right());
            sampleNr++;
        }
        length -= 1;
    }
}

void Cdrdao::ejectDisc(CdrDriver *cdr, DaoCommandLine &options)
{
    cdr->loadUnload(true);
}

void Cdrdao::showCDText(CdrDriver *cdr, DaoCommandLine &options)
{
    int nofTracks = 0;
    CdToc *cdt = cdr->getTocGeneric(&nofTracks);

    if (!cdt)
        return;
    delete[] cdt;

    if (nofTracks <= 1)
        return;
    nofTracks--; // remove leadout

    // Create a fake Toc placeholder.
    auto toc = std::make_unique<Toc>();
    Track track(TrackData::AUDIO, TrackData::SUBCHAN_RW);
    for (int i = 0; i < nofTracks; i++)
        toc->append(&track);

    if (cdr->readCdTextData(toc.get()) != 0) {
        log_message(-2, "Cannot read CD-TEXT data.");
        return;
    }

    for (const auto &item : toc->globalCdTextItems()) {
        if (!item.empty()) {
            item.print(std::cout, filePrintParams);
            std::cout << "\n";
        }
    }

    Msf start, end;
    TrackIterator itr(toc.get());
    int trackNr = 1;

    for (const Track *t = itr.first(start, end); t != NULL; t = itr.next(start, end), trackNr++) {
        bool header = false;
        for (const auto &item : t->getCdTextItems()) {
            if (item.empty())
                continue;
            if (!header) {
                std::cout << "\nTrack " << trackNr << ":\n";
                header = true;
            }
            std::cout << "  ";
            item.print(std::cout, filePrintParams);
            std::cout << "\n";
        }
    }
}

static std::atomic<bool> healthCancel(false);

static void healthSignalHandler(int sig)
{
    healthCancel = true;
    // The scan only notices the request between two commands, which can take
    // long on a damaged disc or a stuck drive: a second signal terminates.
    signal(sig, SIG_DFL);
}

int Cdrdao::discHealth(DaoCommandLine &opts, CdrDriver *cdr)
{
    DiscHealthOptions ho;
    DiscHealthReport report;

    ho.retries = opts.healthRetries;
    ho.verify = opts.healthVerify;
    ho.startLba = opts.healthStartLba;
    ho.endLba = opts.healthEndLba;
    ho.maxErrors = opts.healthMaxErrors;
    ho.readSpeed = opts.readingSpeed;
    ho.cancel = &healthCancel;

    report.device = opts.scsiDevice;
    report.driver = cdr->driverName();
    report.scannedAt = discHealthTimestamp();

    log_message(2, "CTRL-C stops the scan and reports the results so far, press it twice to "
                   "quit immediately.");

    healthCancel = false;
    signal(SIGINT, healthSignalHandler);
#ifdef SIGTERM
    signal(SIGTERM, healthSignalHandler);
#endif

    int ret = cdr->scanDiscHealth(ho, report);

    signal(SIGINT, SIG_DFL);
#ifdef SIGTERM
    signal(SIGTERM, SIG_DFL);
#endif

    cdr->rezeroUnit(0);

    if (ret != 0)
        return 1;

    const std::string json = discHealthToJson(report);

    if (opts.healthReport.empty()) {
        fputs(json.c_str(), stdout);
        fflush(stdout);
    } else {
        std::ofstream out(opts.healthReport, std::ios::binary | std::ios::trunc);

        out << json;
        out.close();
        if (!out) {
            log_message(-2, "Cannot write report \"%s\".", opts.healthReport.c_str());
            return 1;
        }
        log_message(1, "Report written to \"%s\".", opts.healthReport.c_str());
    }

    const DiscHealthSummary &s = report.summary;

    log_message(1, "%ld sectors scanned: %ld clean, %ld correctable, %ld uncorrectable "
                   "(%ld C2, %ld unreadable).",
                s.scanned, s.clean, s.correctable, s.uncorrectable, s.c2Sectors,
                s.unreadableSectors);

    if (report.aborted)
        return 1;

    return report.hasErrors() ? 2 : 0;
}

void Cdrdao::showDiskInfo(DiskInfo *di, int verbose)
{
    const char *s1, *s2;

    log_message(2, "That data below may not reflect the real status of the inserted medium");
    log_message(2, "if a simulation run was performed before. Reload the medium in this case.");
    log_message(2, "");

    printf("CD-RW                : ");
    if (di->valid.cdrw)
        printf(di->cdrw ? "yes" : "no");
    else
        printf("n/a");

    printf("\n");

    printf("Total Capacity       : ");
    if (di->valid.capacity)
        printf("%s (%ld blocks, %ld/%ld MB)", Msf(di->capacity).str(), di->capacity,
               (di->capacity * 2) >> 10, (di->capacity * AUDIO_BLOCK_LEN) >> 20);
    else
        printf("n/a");

    printf("\n");

    printf("CD-R medium          : ");
    if (di->valid.manufacturerId) {
        if (CdrDriver::cdrVendor(di->manufacturerId, &s1, &s2)) {
            printf("%s\n", s1);
            // The strategy type refers to the recording dye of CD-R media
            // and does not apply to phase-change CD-RW media.
            if (!(di->valid.cdrw && di->cdrw) && !(di->valid.atip && di->atipCdrw))
                printf("                       %s\n", s2);
        } else {
            printf("%s: unknown vendor ID\n", di->manufacturerId.str());
        }
    } else {
        printf("n/a\n");
    }

    if (di->valid.atip) {
        printf("Disc type (ATIP)     : %s, sub-type %d\n", di->atipCdrw ? "CD-RW" : "CD-R",
               di->atipSubType);
        printf("Unrestricted use     : %s\n", di->atipUnrestricted ? "yes" : "no");
    }

    printf("Recording Speed      : ");
    if (di->valid.recSpeed)
        printf("%dX - %dX", di->recSpeedLow, di->recSpeedHigh);
    else
        printf("n/a");

    printf("\n");

    if (di->writeSpeedCnt > 0) {
        std::vector<int> speeds(di->writeSpeeds, di->writeSpeeds + di->writeSpeedCnt);
        std::sort(speeds.begin(), speeds.end());

        printf("Write speeds         : ");
        for (size_t i = 0; i < speeds.size(); i++)
            printf("%s%dX", i ? ", " : "", CdrDriver::speed2Mult(speeds[i]));
        printf("\n");
    }

    if (verbose >= 3 && di->valid.atip) {
        printf("ATIP writing power   : %d (indicative target, code)\n", di->atipWritePower);
        printf("ATIP reference speed : %d (code)\n", di->atipRefSpeed);

        const struct {
            const char *label;
            bool valid;
            const unsigned char *v;
        } avals[] = {{"A1 values            : ", di->valid.a1, di->a1},
                     {"A2 values            : ", di->valid.a2, di->a2},
                     {"A3 values            : ", di->valid.a3, di->a3}};

        for (const auto &a : avals) {
            printf("%s", a.label);
            if (a.valid)
                printf("%02X %02X %02X", a.v[0], a.v[1], a.v[2]);
            else
                printf("n/a");
            printf("\n");
        }

        // A1 bytes 2 and 3 as defined in MMC-1 (READ TOC/PMA/ATIP, table 77)
        if (di->valid.a1) {
            printf("  Power mult. factor : %d (code)\n", (di->a1[1] >> 4) & 0x07);
            printf("  Target gamma       : %d (code)\n", (di->a1[1] >> 1) & 0x07);
            printf("  Erase/write ratio  : %d (code)\n", (di->a1[2] >> 4) & 0x07);
        }
    }

    printf("CD-R empty           : ");
    if (di->valid.empty)
        printf(di->empty ? "yes" : "no");
    else
        printf("n/a");

    printf("\n");

    if (di->valid.empty && !di->empty && di->valid.append) {
        printf("Toc Type             : ");
        switch (di->diskTocType) {
        case 0x00:
            printf("CD-DA or CD-ROM");
            break;
        case 0x10:
            printf("CD-I");
            break;
        case 0x20:
            printf("CD-ROM XA");
            break;
        case 0xff:
            printf("Undefined");
            break;
        default:
            printf("invalid: %d", di->diskTocType);
            break;
        }

        printf("\n");

        printf("Sessions             : %d\n", di->sessionCnt);
        printf("Last Track           : %d\n", di->lastTrackNr);
        printf("Appendable           : %s\n", di->append ? "yes" : "no");

        if (di->append) {
            printf("Start of last session: %ld (%s)\n", di->lastSessionLba,
                   Msf(di->lastSessionLba + 150).str());
            printf("Start of new session : %ld (%s)\n", di->thisSessionLba,
                   Msf(di->thisSessionLba + 150).str());

            if (di->valid.capacity && di->capacity > di->thisSessionLba) {
                long r = di->capacity - di->thisSessionLba;

                printf("Remaining Capacity   : %s (%ld blocks, %ld/%ld MB)\n", Msf(r).str(), r,
                       (r * 2) >> 10, (r * AUDIO_BLOCK_LEN) >> 20);
            }
        }
    }
}

/*
 * Show multi session info in a format that is easy to parse with scritps.
 * Return: 0: OK
 *         1: disk is not empty and not appendable
 *         2: could not determine the requested information
 */
int Cdrdao::showMultiSessionInfo(DiskInfo *di)
{

    if (di->valid.empty) {
        if (di->empty) {
            // print nothing  to indicate empty disk
            return 0;
        } else if (di->valid.append) {
            if (di->append) {
                printf("%ld,%ld\n", di->lastSessionLba, di->thisSessionLba);
                return 0;
            } else {
                return 1;
            }
        }
    }

    return 2;
}

void Cdrdao::printCddbQuery(Toc *toc)
{
    Cddb cddb(toc);

    cddb.printDbQuery();
}

int Cdrdao::readCddb(const DaoCommandLine &opts, Toc *toc, bool showEntry)
{
    int err = 0;
    char *p;
    const char *sep = " ,";
    std::string user;
    std::string host;
    int resultIdx;

    Cddb cddb(toc);

    cddb.timeout(opts.cddbTimeout);

    if (!opts.cddbLocalDbDir.empty())
        cddb.localCddbDirectory(opts.cddbLocalDbDir);

    for (const auto &p : opts.cddbServerList)
        cddb.appendServer(p.c_str());

#ifdef _WIN32
    {
        char ubuf[256];
        DWORD ulen = sizeof(ubuf);
        if (GetUserNameA(ubuf, &ulen) && ubuf[0] != '\0')
            user = ubuf;
        else
            user = "unknown";

        char hbuf[MAX_COMPUTERNAME_LENGTH + 1];
        DWORD hlen = sizeof(hbuf);
        if (GetComputerNameA(hbuf, &hlen) && hbuf[0] != '\0')
            host = hbuf;
        else
            host = "unknown";
    }
#else
    struct passwd *pwent;
    if ((pwent = getpwuid(getuid())) != NULL && pwent->pw_name != NULL) {
        user = pwent->pw_name;
    } else {
        user = "unknown";
    }

    {
        struct utsname sinfo;
        if (uname(&sinfo) == 0) {
            host = sinfo.nodename;
        } else {
            host = "unknown";
        }
    }
#endif

    if (cddb.connectDb(user, host, "cdrdao", VERSION) != 0) {
        log_message(-2, "Cannot connect to any CDDB server.");
        return 2;
    }

    if (cddb.queryDb() != 0) {
        log_message(-2, "Querying of CDDB server failed.");
        return 2;
    }

    auto results = cddb.queryResults();

    if (results.size() == 0) {
        log_message(1, "No CDDB record found for this toc-file.");
        return 1;
    }

    resultIdx = -1;

    // Servers such as gnudb often return several entries for the same disc,
    // e.g. re-submissions from a different pressing whose track offsets
    // differ by a few frames, listed under renumbered disc IDs. If exactly
    // one of them was submitted under this disc's own ID, take it.
    if (results.size() > 1) {
        const size_t maxProbe = 10;
        std::string ownId = cddb.cddbId();
        int matchIdx = -1;
        int nMatches = 0;

        for (size_t i = 0; i < results.size() && i < maxProbe; i++) {
            auto &entry = cddb.readDb(results[i].category, results[i].diskId, false);
            if (!entry)
                continue;
            for (const auto &id : entry->discIds) {
                if (id == ownId) {
                    if (nMatches++ == 0)
                        matchIdx = i;
                    break;
                }
            }
        }

        if (nMatches == 1) {
            resultIdx = matchIdx;
            log_message(1, "CDDB: %zu entries found, selecting %s which matches disc ID %s.",
                        results.size(), results[resultIdx].diskId.c_str(), ownId.c_str());
        }
    }

    if (resultIdx < 0 && (results.size() > 1 || !results[0].exactMatch)) {
        bool allExact = true;
        for (const auto &r : results)
            allExact = allExact && r.exactMatch;

        log_message(0, "Found following %s match%s:", allExact ? "exact" : "inexact",
                    results.size() == 1 ? "" : "es");

        log_message(0, "\n    DISKID   CATEGORY     TITLE\n");

        {
            int idx = 0;
            for (auto const &qrun : results)
                log_message(0, "%2d. %-8s %-12s %s", idx++ + 1, qrun.diskId.c_str(),
                            qrun.category.c_str(), qrun.title.c_str());
        }

        log_message(0, "\n");

        while (1) {
            char buf[20];
            int sel;

            log_message(0, "Select match, 0 for none [0-%zu]?", results.size());

            if (fgets(buf, 20, stdin) == NULL)
                break;

            for (p = buf; *p != 0 && isspace(*p); p++)
                ;

            if (*p != 0 && isdigit(*p)) {
                sel = atoi(p);

                if (sel == 0) {
                    break;
                } else if (sel > 0 && sel <= results.size()) {
                    resultIdx = sel - 1;
                    break;
                }
            }
        }

        if (resultIdx < 0) {
            log_message(0, "No match selected.");
            return 1;
        }
    } else if (resultIdx < 0) {
        resultIdx = 0;
    }

    auto qsel = results[resultIdx];

    log_message(1, "Reading CDDB record for: %s-%s-%s", qsel.diskId.c_str(), qsel.category.c_str(),
                qsel.title.c_str());

    auto dbEntry = cddb.readDb(qsel.category, qsel.diskId);
    if (!dbEntry) {
        log_message(-2, "Reading of CDDB record failed.");
        return 2;
    }

    if (showEntry)
        cddb.printDbEntry();

    if (!cddb.addAsCdText(toc))
        return 1;

    return err;
}

void Cdrdao::scanBus()
{
    int i, len;
    ScsiIf::ScanData *sdata = ScsiIf::scan(&len);

    if (sdata) {
        bool anyInUse = false;
        for (i = 0; i < len; i++) {
            log_message(0, "%s : %s, %s, %s%s", sdata[i].dev.c_str(), sdata[i].vendor.c_str(),
                        sdata[i].product.c_str(), sdata[i].revision.c_str(),
                        sdata[i].inUse ? "  (in use)" : "");
            if (!sdata[i].id.empty() && sdata[i].id != sdata[i].dev)
                log_message(3, "    also: %s", sdata[i].id.c_str());
            anyInUse = anyInUse || sdata[i].inUse;
        }
        if (anyInUse)
            log_message(0, "Devices marked 'in use' are held by another process, e.g. because "
                           "a disc in them is mounted.");
        delete[] sdata;
    }

#ifdef SCSI_ATAPI
    sdata = ScsiIf::scan(&len, "ATA");
    if (sdata) {
        for (i = 0; i < len; i++) {
            log_message(0, "%-20s %s, %s, %s", sdata[i].dev.c_str(), sdata[i].vendor,
                        sdata[i].product, sdata[i].revision);
        }
        delete[] sdata;
    } else {
        sdata = ScsiIf::scan(&len, "ATAPI");
        if (sdata) {
            for (i = 0; i < len; i++) {
                log_message(0, "%-20s %s, %s, %s", sdata[i].dev.c_str(), sdata[i].vendor,
                            sdata[i].product, sdata[i].revision);
            }
            delete[] sdata;
        }
    }
#endif
}

int Cdrdao::checkToc(const Toc *toc, bool force)
{
    int ret = toc->check();

    if (ret == 0 || (ret == 1 && force))
        return 0;

    log_message(-2, "The toc check function detected at least one warning.");
    log_message(-2, "If you record this toc the resulting CD might be unusable");
    log_message(-2, "or the recording process might abort with error.");
    log_message(-2, "Use option --force to ignore the warnings.");

    return ret;
}

// ---------------------------------------------------------------------------
//   Multi-session support: one toc file or ISO image per session.
// ---------------------------------------------------------------------------

namespace
{

// Blocks between the end of a session's data area and the start of the next
// session's first track: lead-out (6750 blocks after the first session of a
// disc, 2250 after later ones), lead-in of the next session (4500) and the
// pre-gap of its first track (150).
long sessionGap(bool firstOnDisc)
{
    return (firstOnDisc ? 6750 : 2250) + 4500 + 150;
}

} // namespace

long Session::length() const
{
    if (toc)
        return toc->length().lba();

    // ISO images are padded to the minimum track length.
    return iso ? std::max(iso->sectors(), 300L) : 0;
}

// Parses all toc files / ISO images of the command line.
// Return: 0: OK, 1: error
int Cdrdao::loadSessions(DaoCommandLine &opts, std::vector<Session> &sessions)
{
    for (const auto &file : opts.tocFiles) {
        Session s;
        s.filename = file;

        if (IsoImage::probe(file)) {
            if (opts.command == READ_CDDB || opts.command == SHOW_DATA) {
                log_message(-2, "%s: ISO images are not supported by this command.", file.c_str());
                return 1;
            }

            std::string err;
            s.iso = std::make_unique<IsoImage>();

            if (!s.iso->open(file, err)) {
                log_message(-2, "%s: %s", file.c_str(), err.c_str());
                return 1;
            }

            log_message(3, "%s: ISO9660 image \"%s\", %ld blocks, built for LBA %ld.", file.c_str(),
                        s.iso->volumeId().c_str(), s.iso->sectors(), s.iso->baseLba());

            // Placeholder toc that records the image where it was built
            // for. Replaced once the session start address is known.
            s.startLba = s.iso->baseLba();
            s.toc = s.iso->makeToc(s.startLba, err);

            if (!s.toc) {
                log_message(-2, "%s: %s", file.c_str(), err.c_str());
                return 1;
            }
        } else {
            s.toc.reset(Toc::read(file));

            if (opts.remoteMode)
                unlink(file.c_str());

            // Check and resolve input files paths
            if (!s.toc || !s.toc->resolveFilenames(file.c_str()))
                return 1;

            if (!s.toc->convertFilesToWav()) {
                log_message(-2, "Could not decode audio files from toc file \"%s\".", file.c_str());
                return 1;
            }

            s.toc->recomputeLength();

            if (opts.commandInfo.tocCheck) {
                if (checkToc(s.toc.get(), opts.force) != 0) {
                    log_message(-2, "Toc file \"%s\" is inconsistent.", file.c_str());
                    return 1;
                }
            }
        }

        sessions.push_back(std::move(s));
    }

    // All sessions but the last are followed by another session. The disc's
    // TOC type is taken from the first session, and must be CD-ROM XA for a
    // multi-session disc (Blue Book).
    for (size_t i = 0; i + 1 < sessions.size(); i++) {
        Toc *toc = sessions[i].toc.get();

        if (toc->tocType() == Toc::Type::CD_DA) {
            log_message(-1,
                        "%s: Using TOC type CD_ROM_XA instead of CD_DA, as required for "
                        "multi-session discs.",
                        sessions[i].filename.c_str());
            toc->tocType(Toc::Type::CD_ROM_XA);
        }
    }

    layoutSessions(sessions, 0, 0, true);

    return 0;
}

// Computes the start address of sessions[first..] when sessions[first]
// starts at 'startLba'. 'firstOnDisc' is true if sessions[first] is the
// first session of the disc.
void Cdrdao::layoutSessions(std::vector<Session> &sessions, size_t first, long startLba,
                            bool firstOnDisc)
{
    for (size_t i = first; i < sessions.size(); i++) {
        sessions[i].startLba = startLba;
        startLba += sessions[i].length() + sessionGap(firstOnDisc && i == first);
    }
}

// Builds the tocs of ISO image sessions[first..] for their start address,
// relocating the images where needed.
// Return: 0: OK, 1: error
int Cdrdao::prepareIsoSessions(std::vector<Session> &sessions, size_t first)
{
    for (size_t i = first; i < sessions.size(); i++) {
        Session &s = sessions[i];

        if (!s.iso)
            continue;

        if (s.iso->baseLba() != s.startLba) {
            log_message(2, "%s: Relocating ISO image from LBA %ld to LBA %ld (%zu addresses).",
                        s.filename.c_str(), s.iso->baseLba(), s.startLba,
                        s.iso->nofAddressFields());
        }

        std::string err;
        auto toc = s.iso->makeToc(s.startLba, err);

        if (!toc) {
            log_message(-2, "%s: Cannot relocate ISO image to LBA %ld: %s", s.filename.c_str(),
                        s.startLba, err.c_str());
            return 1;
        }

        s.toc = std::move(toc);
    }

    return 0;
}

void Cdrdao::showSessions(std::vector<Session> &sessions, DaoCommandLine &options)
{
    bool multi = sessions.size() > 1;

    for (size_t i = 0; i < sessions.size(); i++) {
        const Session &s = sessions[i];

        if (i > 0)
            printf("\n");

        if (multi) {
            printf("SESSION %zu: %s\n", i + 1, s.filename.c_str());
            printf("START LBA: %ld\n", s.startLba);
        }

        if (s.iso) {
            printf("ISO9660 IMAGE: \"%s\", %ld blocks, built for LBA %ld",
                   s.iso->volumeId().c_str(), s.iso->sectors(), s.iso->baseLba());
            if (s.iso->baseLba() != s.startLba)
                printf(", relocated to LBA %ld", s.startLba);
            printf("\n");
        }

        showToc(s.toc.get(), options);

        if (s.toc->check() > 1) {
            log_message(-2, "Toc file \"%s\" is inconsistent.", s.filename.c_str());
        }
    }
}

void Cdrdao::showSessionsInfo(std::vector<Session> &sessions)
{
    for (const auto &s : sessions) {
        showTocInfo(s.toc.get(), s.filename);

        if (s.toc->check() > 1)
            log_message(-2, "Toc file \"%s\" is inconsistent.", s.filename.c_str());
    }

    if (sessions.size() > 1) {
        const Session &last = sessions.back();
        long end = last.startLba + last.length();

        printf("%zu sessions, data ends at %s, %ld blocks including session overhead\n",
               sessions.size(), Msf(end).str(), end);
    }
}

void Cdrdao::showSessionsSize(std::vector<Session> &sessions)
{
    if (sessions.size() == 1) {
        showTocSize(sessions[0].toc.get(), sessions[0].filename);
    } else {
        const Session &last = sessions.back();
        printf("%ld\n", last.startLba + last.length());
    }
}

// 'msinfo' with toc files: prints the multi-session info a blank disc would
// have after writing the given sessions, as "last-session-start,next-session-
// start" (the value for 'mkisofs -C').
int Cdrdao::showOfflineMultiSessionInfo(std::vector<Session> &sessions)
{
    const Session &last = sessions.back();
    long next = last.startLba + last.length() + sessionGap(sessions.size() == 1);

    printf("%ld,%ld\n", last.startLba, next);
    return 0;
}

// Name of the file for 'session' when reading several sessions: session 1
// keeps 'name', session N inserts ".sN" before the extension.
static std::string sessionFilename(const std::string &name, int session)
{
    if (session == 1 || name == "-")
        return name;

    std::string tag = ".s" + std::to_string(session);
    size_t slash = name.find_last_of("/\\");
    size_t dot = name.find_last_of('.');

    if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot == 0 ||
        (slash != std::string::npos && dot == slash + 1))
        return name + tag;

    return name.substr(0, dot) + tag + name.substr(dot);
}

// Lists the source disc's sessions that 'copy', 'read-toc --all-sessions' and
// 'read-cd --all-sessions' handle.
// Return: 0: OK, 1: error
int Cdrdao::sourceSessions(DaoCommandLine &opts, CdrDriver *src, std::vector<int> &sessions)
{
    bool all = opts.allSessions || (opts.command == COPY_CD && !opts.sessionGiven);

    sessions.clear();

    if (opts.allSessions && opts.sessionGiven) {
        log_message(-2, "Options --session and --all-sessions cannot be used together.");
        return 1;
    }

    if (!all) {
        sessions.push_back(opts.session);
        return 0;
    }

    DiskInfo *di = src->diskInfo();
    int count = (di != NULL && di->valid.empty && di->sessionCnt > 0) ? di->sessionCnt : 1;

    for (int s = 1; s <= count; s++)
        sessions.push_back(s);

    if (count > 1)
        log_message(1, "Source disc has %d sessions.", count);

    return 0;
}

// 'read-toc' (readData == false) and 'read-cd' (readData == true) for one
// or all sessions. Return: 0: OK, 1: error
int Cdrdao::readSessions(DaoCommandLine &opts, CdrDriver *cdr, bool readData)
{
    std::vector<int> sessions;

    if (sourceSessions(opts, cdr, sessions) != 0)
        return 1;

    bool multi = opts.allSessions;
    std::string dataBase =
        opts.dataFilename != NULL ? opts.dataFilename : (readData ? "data.bin" : "data.wav");
    std::vector<std::string> tocFiles;

    // Refuse to overwrite any of the toc files before reading anything.
    if (opts.tocFile.has_value()) {
        for (int s : sessions) {
            std::string name = multi ? sessionFilename(*opts.tocFile, s) : *opts.tocFile;

            if (access(name.c_str(), R_OK) == 0) {
                log_message(-2, "File \"%s\" exists, will not overwrite.", name.c_str());
                return 1;
            }
            tocFiles.push_back(name);
        }
    }

    for (size_t i = 0; i < sessions.size(); i++) {
        int s = sessions[i];
        std::string dataFile = multi ? sessionFilename(dataBase, s) : dataBase;

        if (sessions.size() > 1)
            log_message(1, "Reading session %d of %zu...", s, sessions.size());

        Toc *toc =
            readData ? cdr->readDisk(s, dataFile.c_str()) : cdr->readDiskToc(s, dataFile.c_str());
        cdr->rezeroUnit(0);

        if (toc == NULL)
            return 1;

        std::unique_ptr<Toc> owner(toc);

        // CD-TEXT from CDDB describes the audio session.
        if (opts.withCddb && (i == 0 || !multi)) {
            if (readCddb(opts, toc) == 0) {
                log_message(2, "CD-TEXT data was added to toc-file.");
            }
        }

        if (!tocFiles.empty()) {
            std::ofstream out(tocFiles[i]);
            if (!out) {
                log_message(-2, "Cannot open \"%s\" for writing: %s", tocFiles[i].c_str(),
                            strerror(errno));
                return 1;
            }
            toc->print(out, filePrintParams);
        } else {
            if (sessions.size() > 1)
                std::cout << (i > 0 ? "\n" : "") << "// Session " << s << "\n";
            toc->print(std::cout, filePrintParams);
        }
    }

    if (sessions.size() > 1 && !tocFiles.empty()) {
        std::string cmd = "cdrdao write";
        for (const auto &f : tocFiles)
            cmd += " " + f;
        log_message(1, "Write the sessions back with: %s", cmd.c_str());
    }

    return 0;
}

// Writes all sessions to the disc in 'cdr' (commands 'write' and
// 'simulate'). Return: 0: OK, 1: error
int Cdrdao::writeSessions(DaoCommandLine &options, CdrDriver *cdr, std::vector<Session> &sessions)
{
    DiskInfo *di = cdr->diskInfo();
    size_t n = sessions.size();

    if (di->valid.empty && !di->empty && (!di->valid.append || !di->append)) {
        log_message(-2, "Inserted disk is not empty and not appendable.");
        return 1;
    }

    if (n > 1) {
        if (dynamic_cast<GenericMMC *>(cdr) == NULL || cdr->multiSession(true) != 0) {
            log_message(-2, "Driver '%s' cannot write multi-session discs.", cdr->driverName());
            log_message(-2, "Please use the 'generic-mmc' driver.");
            return 1;
        }
    }

    if (options.multiSession) {
        if (cdr->multiSession(1) != 0) {
            log_message(-2, "This driver does not support "
                            "multi session discs.");
            return 1;
        }
    }

    // Session start addresses. Appending to a disc continues after its
    // last session.
    bool appending = di->valid.empty && !di->empty;
    long firstLba = appending ? di->thisSessionLba : 0;

    layoutSessions(sessions, 0, firstLba, !appending);

    if (prepareIsoSessions(sessions, 0) != 0)
        return 1;

    const Session &last = sessions.back();
    long end = last.startLba + last.length();

    if (end > di->capacity) {
        if (n == 1 && firstLba == 0) {
            const Toc *toc = last.toc.get();
            log_message((options.overburn ? -1 : -2),
                        "Length of toc (%s, %ld blocks) exceeds capacity ", toc->length().str(),
                        toc->length().lba());
        } else {
            log_message((options.overburn ? -1 : -2),
                        "Last session ends at %s (block %ld), beyond the capacity ", Msf(end).str(),
                        end);
        }
        log_message(0, "of CD-R (%s, %ld blocks).", Msf(di->capacity).str(), di->capacity);

        if (options.overburn) {
            log_message(-1, "Ignored because of option '--overburn'.");
            log_message(-1, "Some drives may fail to record this toc.");
        } else {
            log_message(-2, "Please use option '--overburn' to start"
                            "recording anyway.");
            return 1;
        }
    }

    if (options.writingSpeed >= 0) {
        if (cdr->speed(options.writingSpeed) != 0) {
            log_message(-2, "Writing speed %d not supported by device.", options.writingSpeed);
            return 1;
        }
    }

    cdr->bufferUnderRunProtection(options.bufferUnderrunProtection);
    cdr->writeSpeedControl(options.writeSpeedControl);

    cdr->force(options.force);
    cdr->remote(options.remoteMode, options.remoteFd);

    for (size_t i = 0; i < n; i++) {
        if (n > 1)
            cdr->multiSession(i + 1 < n || options.multiSession);

        switch (cdr->checkToc(sessions[i].toc.get())) {
        case 0: // OK
            break;
        case 1: // warning
            if (!options.force && !options.remoteMode) {
                log_message(-2,
                            "Toc-file \"%s\" may create undefined "
                            "results.",
                            sessions[i].filename.c_str());
                log_message(-2, "Use option --force to use it anyway.");
                return 1;
            }
            break;
        default: // error
            log_message(-2, "Toc-file \"%s\" is not suitable for this drive.",
                        sessions[i].filename.c_str());
            return 1;
        }
    }

    log_message(1, "Starting write ");
    if (cdr->simulate()) {
        log_message(1, "simulation ");
    }
    log_message(1, "at speed %d...", cdr->speed());
    if (n > 1) {
        log_message(1, "Writing %zu sessions.", n);
    } else if (cdr->multiSession() != 0) {
        log_message(1, "Using multi session mode.");
    }

    if (options.pause) {
        log_message(1, "Pausing 10 seconds - hit CTRL-C to abort.");
        sleep(10);
    }

    log_message(2, "Process can be aborted with QUIT signal "
                   "(usually CTRL-\\).");
    if (cdr->preventMediumRemoval(1) != 0)
        return 1;

    for (size_t i = 0; i < n; i++) {
        Session &s = sessions[i];
        bool keepOpen = i + 1 < n || options.multiSession;

        if (n > 1) {
            cdr->multiSession(keepOpen);
            log_message(1, "Session %zu/%zu: %s, starting at LBA %ld%s.", i + 1, n,
                        s.filename.c_str(), s.startLba, keepOpen ? "" : ", closing the disc");
        }

        // A simulated session records nothing, so the disc cannot tell the
        // start of the next session. Use the computed addresses then.
        if (i > 0 && !cdr->simulate()) {
            di = cdr->diskInfo();

            if (di == NULL || !di->valid.empty || di->empty || !di->valid.append || !di->append) {
                log_message(-2, "Disc is not appendable after writing session %zu.", i);
                cdr->preventMediumRemoval(0);
                cdr->rezeroUnit(0);
                return 1;
            }

            if (di->thisSessionLba != s.startLba) {
                log_message(-1, "Session %zu starts at LBA %ld instead of the expected LBA %ld.",
                            i + 1, di->thisSessionLba, s.startLba);
                layoutSessions(sessions, i, di->thisSessionLba, false);

                if (prepareIsoSessions(sessions, i) != 0) {
                    cdr->preventMediumRemoval(0);
                    cdr->rezeroUnit(0);
                    return 1;
                }
            }
        }

        if (writeDiskAtOnce(s.toc.get(), cdr, options.fifoBuffers, options.swap, 0, 0) != 0) {
            if (cdr->simulate()) {
                log_message(-2, "Simulation failed.");
            } else {
                log_message(-2, "Writing failed.");
            }
            cdr->preventMediumRemoval(0);
            cdr->rezeroUnit(0);
            return 1;
        }
    }

    if (cdr->simulate()) {
        log_message(1, "Simulation finished successfully.");
    } else {
        log_message(1, "Writing finished successfully.");
    }

    cdr->rezeroUnit(0);
    if (cdr->preventMediumRemoval(0) != 0)
        return 1;

    if (options.eject) {
        cdr->loadUnload(1);
    }

    return 0;
}

// Checks that 'dst' can record the 'count' sessions of a copy.
// Return: 0: OK, 1: error
static int checkMultiSessionCopy(DaoCommandLine &opts, CdrDriver *dst, size_t count)
{
    if (count < 2)
        return 0;

    if (dynamic_cast<GenericMMC *>(dst) == NULL || dst->multiSession(true) != 0) {
        log_message(-2, "Driver '%s' cannot write multi-session discs.", dst->driverName());
        log_message(-2, "Please use the 'generic-mmc' driver, or copy a single session with "
                        "option --session.");
        return 1;
    }

    dst->multiSession(opts.multiSession);
    return 0;
}

// Before writing session 'index' (0 based) of a multi-session copy: leaves
// the session open unless it is the last one, and checks that it lands
// where it was on the source disc, so that the absolute addresses stored
// in data sessions stay valid.
// Return: 0: OK, 1: error
static int prepareCopySession(DaoCommandLine &opts, CdrDriver *dst, size_t index, size_t count,
                              int sessionNr, long srcStartLba)
{
    if (count < 2)
        return 0;

    bool keepOpen = index + 1 < count || opts.multiSession;
    dst->multiSession(keepOpen);

    log_message(1, "Session %zu/%zu (source session %d)%s.", index + 1, count, sessionNr,
                keepOpen ? "" : ", closing the disc");

    if (dst->simulate())
        return 0;

    DiskInfo *di = dst->diskInfo();

    if (index > 0 &&
        (di == NULL || !di->valid.empty || di->empty || !di->valid.append || !di->append)) {
        log_message(-2, "Disc is not appendable after writing session %zu.", index);
        return 1;
    }

    long dstStart = (di != NULL && di->valid.empty && !di->empty) ? di->thisSessionLba : 0;

    if (srcStartLba >= 0 && dstStart != srcStartLba) {
        log_message(-1, "Session %zu starts at LBA %ld on the copy but at LBA %ld on the source.",
                    index + 1, dstStart, srcStartLba);
        log_message(-1, "File systems in data sessions refer to absolute addresses and may "
                        "not be readable on the copy.");
    }

    return 0;
}

int Cdrdao::copyCd(DaoCommandLine &opts, CdrDriver *src, CdrDriver *dst)
{
    char dataFilenameBuf[50];
    long pid = getpid();
    int ret = 0;
    DiskInfo *di = NULL;
    int isAppendable = 0;
    std::vector<int> sessionNrs;
    std::vector<std::unique_ptr<Toc>> tocs;
    std::vector<std::string> dataFiles;
    std::vector<long> startLbas;

    if (opts.dataFilename == NULL) {
        // create a unique temporary data file name in current directory
        snprintf(dataFilenameBuf, sizeof(dataFilenameBuf), "cddata%ld.bin", pid);
        opts.dataFilename = dataFilenameBuf;
    }

    auto removeImages = [&]() {
        if (opts.keepImage)
            return;
        for (const auto &f : dataFiles) {
            if (unlink(f.c_str()) != 0 && errno != ENOENT)
                log_message(-2, "Cannot remove CD image file \"%s\": %s", f.c_str(),
                            strerror(errno));
        }
    };

    if (sourceSessions(opts, src, sessionNrs) != 0)
        return 1;

    size_t count = sessionNrs.size();

    if (checkMultiSessionCopy(opts, dst, count) != 0)
        return 1;

    src->rawDataReading(true);
    src->taoSource(opts.taoSource);
    if (opts.taoSourceAdjust >= 0)
        src->taoSourceAdjust(opts.taoSourceAdjust);

    // Read all sessions first: with a single drive, the source disc is
    // replaced by the blank one afterwards.
    for (size_t i = 0; i < count; i++) {
        int s = sessionNrs[i];
        std::string dataFile =
            count > 1 ? sessionFilename(opts.dataFilename, s) : std::string(opts.dataFilename);

        dataFiles.push_back(dataFile);

        if (count > 1) {
            log_message(1, "Reading source session %d of %zu...", s, count);
            startLbas.push_back(src->sessionStartLba(s));
        } else {
            startLbas.push_back(-1);
        }

        Toc *toc = src->readDisk(s, dataFile.c_str());

        if (toc == NULL) {
            log_message(-2, "Creation of source CD image failed.");
            bool keep = opts.keepImage;
            opts.keepImage = false;
            removeImages();
            opts.keepImage = keep;
            return 1;
        }

        tocs.emplace_back(toc);

        if (opts.withCddb && i == 0) {
            if (readCddb(opts, toc) == 0)
                log_message(2, "CD-TEXT data was added to toc-file.");
            else
                log_message(2, "Reading of CD-TEXT data failed - "
                               "continuing without CD-TEXT data.");
        }

        if (opts.keepImage) {
            std::string tocFilename = "cd" + std::to_string(pid) + ".toc";

            if (count > 1)
                tocFilename = sessionFilename(tocFilename, s);

            log_message(2, "Keeping created image file \"%s\".", dataFile.c_str());
            log_message(2, "Corresponding toc-file is written to \"%s\".", tocFilename.c_str());

            toc->write(tocFilename);
        }

        if (checkToc(toc, opts.force)) {
            log_message(-3, "Toc created from source CD image is inconsistent.");
            toc->print(std::cout, errPrintParams);
            removeImages();
            return 1;
        }

        if (count > 1)
            dst->multiSession(i + 1 < count || opts.multiSession);

        switch (dst->checkToc(toc)) {
        case 0: // OK
            break;
        case 1: // warning
            if (!opts.force) {
                log_message(-2, "The toc extracted from the source CD is not suitable for");
                log_message(-2, "the recorder device and may produce undefined results.");
                log_message(-2, "Use option --force to use it anyway.");
                removeImages();
                return 1;
            }
            break;
        default: // error
            log_message(-2, "The toc extracted from the source CD is not suitable for this drive.");
            removeImages();
            return 1;
            break;
        }
    }

    if (src == dst) {
        // Unlock src to make swaping possible
        src->preventMediumRemoval(0);
        src->loadUnload(1);
        log_message(0, "Please insert a recordable medium and hit enter.");
        getc(stdin);
    }

    do {
        if ((di = dst->diskInfo()) == NULL) {
            log_message(-2, "Cannot get disk information from recorder device.");
            removeImages();
            return 1;
        }

        if (!di->valid.empty) {
            log_message(-2, "Cannot determine disk status - hit enter to try again.");
            getc(stdin);
            isAppendable = 0;
        } else if (!di->empty && (!di->valid.append || !di->append)) {
            log_message(0, "Medium in recorder device is not empty and not appendable.");
            log_message(0, "Please insert a recordable medium and hit enter.");
            getc(stdin);
            isAppendable = 0;
        } else {
            isAppendable = 1;
        }
    } while (!isAppendable);

    if (dst->preventMediumRemoval(1) != 0) {
        removeImages();
        return 1;
    }

    for (size_t i = 0; i < count && ret == 0; i++) {
        if (prepareCopySession(opts, dst, i, count, sessionNrs[i], startLbas[i]) != 0) {
            ret = 1;
            break;
        }

        if (writeDiskAtOnce(tocs[i].get(), dst, opts.fifoBuffers, opts.swap, 0, 0) != 0) {
            if (dst->simulate())
                log_message(-2, "Simulation failed.");
            else
                log_message(-2, "Writing failed.");

            ret = 1;
        }
    }

    if (ret == 0) {
        if (dst->simulate())
            log_message(1, "Simulation finished successfully.");
        else
            log_message(1, "Writing finished successfully.");
    }

    if (dst->preventMediumRemoval(0) != 0)
        ret = 1;

    dst->rezeroUnit(0);

    if (ret == 0 && opts.eject) {
        dst->loadUnload(1);
    }

    removeImages();

    return ret;
}

// On-the-fly copy of all selected sessions, one session after the other.
int Cdrdao::copyCdOnTheFly(DaoCommandLine &opts, CdrDriver *src, CdrDriver *dst)
{
    std::vector<int> sessionNrs;

    if (src == dst)
        return 1;

    if (sourceSessions(opts, src, sessionNrs) != 0)
        return 1;

    size_t count = sessionNrs.size();

    if (checkMultiSessionCopy(opts, dst, count) != 0)
        return 1;

    for (size_t i = 0; i < count; i++) {
        long srcStart = count > 1 ? src->sessionStartLba(sessionNrs[i]) : -1;

        if (prepareCopySession(opts, dst, i, count, sessionNrs[i], srcStart) != 0)
            return 1;

        if (copySessionOnTheFly(opts, src, dst, sessionNrs[i], i == 0) != 0)
            return 1;
    }

    if (opts.eject) {
        dst->loadUnload(1);
    }

    return 0;
}

// Copies one session on the fly.
int Cdrdao::copySessionOnTheFly(DaoCommandLine &opts, CdrDriver *src, CdrDriver *dst, int session,
                                bool withCddb)
{
#ifdef _WIN32
    (void)opts;
    (void)session;
    (void)withCddb;
    (void)src;
    (void)dst;
    log_message(-2, "On-the-fly CD copying is not supported on Windows.");
    return 1;
#else
    Toc *toc = NULL;
    int pipeFds[2];
    std::thread reader;
    std::atomic<bool> readerOk{false};
    int ret = 0;
    int oldStdin = -1;

    if (src == dst)
        return 1;

    if (pipe(pipeFds) != 0) {
        log_message(-2, "Cannot create pipe: %s", strerror(errno));
        return 1;
    }

    // The reader thread writes to the pipe. If writing stops early, the
    // read end is closed and its writes must fail with EPIPE instead of
    // killing the process. writeDiskAtOnce() restores SIGPIPE to its
    // default when it returns, so keep it ignored until the reader is done.
#ifdef SIGPIPE
    installSignalHandler(SIGPIPE, SIG_IGN);
#endif

    // The pipe carries exactly the data described by the toc: a short read
    // means that reading the source failed, and must not be padded.
    TrackData::stdinShortReadIsError(true);

    src->rawDataReading(true);
    src->taoSource(opts.taoSource);
    if (opts.taoSourceAdjust >= 0)
        src->taoSourceAdjust(opts.taoSourceAdjust);

    src->onTheFly(1);
    // the fd is not used by 'readDiskToc', just need to
    // indicate that on-the-fly copying is active for
    // automatical selection if the first track's pre-gap
    // is padded with zeros in the created Toc.

    if ((toc = src->readDiskToc(session, "-")) == NULL) {
        log_message(-2, "Creation of source CD toc failed.");
        ret = 1;
        goto fail;
    }

    if (opts.withCddb && withCddb) {
        if (readCddb(opts, toc) != 0) {
            ret = 1;
            goto fail;
        } else {
            log_message(2, "CD-TEXT data was added to toc.");
        }
    }

    if (checkToc(toc, opts.force) != 0) {
        log_message(-3, "Toc created from source CD image is inconsistent"
                        "- please report.");
        toc->print(std::cout, errPrintParams);
        ret = 1;
        goto fail;
    }

    switch (dst->checkToc(toc)) {
    case 0: // OK
        break;
    case 1: // warning
        if (!opts.force) {
            log_message(-2, "The toc extracted from the source CD is not suitable for");
            log_message(-2, "the recorder device and may produce undefined results.");
            log_message(-2, "Use option --force to use it anyway.");
            ret = 1;
            goto fail;
        }
        break;
    default: // error
        log_message(-2, "The toc extracted from the source CD is not suitable for this drive.");
        ret = 1;
        goto fail;
        break;
    }

    // Read the source disc on a thread rather than in a forked process:
    // the source device stays usable, which it is not in a child that did
    // not exec on some platforms (macOS IOKit connections do not survive
    // fork()).
    src->onTheFly(pipeFds[1]);
    reader = std::thread([src, session, &readerOk, &pipeFds]() {
        Toc *readToc = src->readDisk(session, "-");
        if (readToc != NULL) {
            readerOk = true;
            delete readToc;
            log_message(1, "CD image reading finished successfully.");
        } else {
            log_message(-2, "CD image reading failed.");
        }
        // indicate end of data
        close(pipeFds[1]);
        pipeFds[1] = -1;
    });

    if ((oldStdin = dup(fileno(stdin))) < 0) {
        log_message(-2, "Cannot duplicate stdin: %s", strerror(errno));
        ret = 1;
        goto fail;
    }

    if (dup2(pipeFds[0], fileno(stdin)) != 0) {
        log_message(-2, "Cannot connect pipe to stdin: %s", strerror(errno));
        close(oldStdin);
        oldStdin = -1;
        ret = 1;
        goto fail;
    }

    dst->onTheFly(fileno(stdin));

    if (dst->preventMediumRemoval(1) != 0) {
        ret = 1;
        goto fail;
    }

    if (writeDiskAtOnce(toc, dst, opts.fifoBuffers, opts.swap, 0, 0) != 0) {
        if (dst->simulate())
            log_message(-2, "Simulation failed.");
        else
            log_message(-2, "Writing failed.");

        ret = 1;
    } else {
        if (dst->simulate())
            log_message(1, "Simulation finished successfully.");
        else
            log_message(1, "Writing finished successfully.");
    }

    dst->rezeroUnit(0);

    if (dst->preventMediumRemoval(0) != 0)
        ret = 1;

fail:
    // Close the read end first, so that a reader still writing to the
    // pipe gets an error and stops instead of blocking forever.
    if (oldStdin >= 0) {
        dup2(oldStdin, fileno(stdin));
        close(oldStdin);
    }
    close(pipeFds[0]);

    if (reader.joinable()) {
        reader.join();
        if (!readerOk && ret == 0) {
            log_message(-2, "Reading the source CD failed.");
            ret = 1;
        }
    } else if (pipeFds[1] >= 0) {
        close(pipeFds[1]);
    }

    TrackData::stdinShortReadIsError(false);
#ifdef SIGPIPE
    installSignalHandler(SIGPIPE, SIG_DFL);
#endif

    delete toc;

    return ret;
#endif
}

void Cdrdao::printVersion()
{
    log_message(2, "Cdrdao version %s - (C) 1998-2026 The Cdrdao Team", VERSION);

    std::list<std::string> elist;
    int num = formatConverter.supportedExtensions(elist);

    if (num) {
        std::string msg = "Format converter enabled for extensions:";
        for (const auto &i : elist) {
            msg += " ";
            msg += i;
        }
        log_message(3, "%s", msg.c_str());
    }
}

// Selects driver for device of 'scsiIf'.
CdrDriver *Cdrdao::selectDriver(DaoCommand cmd, std::shared_ptr<ScsiIf> scsiIf,
                                const std::string &driverId)
{
    unsigned long options = 0;
    CdrDriver *ret = NULL;

    if (!driverId.empty()) {
        char *s = strdupCC(driverId.c_str());
        char *p = strchr(s, ':');

        if (p != NULL) {
            *p = 0;
            options = strtoul(p + 1, NULL, 0);
        }

        ret = CdrDriver::createDriver(s, options, scsiIf);

        if (ret == NULL) {
            log_message(-2, "%s: Illegal driver ID, available drivers:", s);
            CdrDriver::printDriverIds();
        }

        delete[] s;
    } else {
        const char *id = NULL;

        // for reading commands try to select a special read driver first:
        if (cmd == READ_TOC || cmd == READ_CD)
            id = CdrDriver::selectDriver(0, scsiIf->vendor().c_str(), scsiIf->product().c_str(),
                                         &options);

        // try to select a write driver
        if (id == NULL)
            id = CdrDriver::selectDriver(1, scsiIf->vendor().c_str(), scsiIf->product().c_str(),
                                         &options);
        // if no driver is selected, yet, try to select a read driver for
        // disc-info
        if (id == NULL &&
            (cmd == DISK_INFO || cmd == MSINFO || cmd == DISCID || cmd == DISC_HEALTH))
            id = CdrDriver::selectDriver(0, scsiIf->vendor().c_str(), scsiIf->product().c_str(),
                                         &options);
        // Still no driver, try to autodetect one
        if (id == NULL)
            id = CdrDriver::detectDriver(scsiIf, &options);

        if (id != NULL) {
            ret = CdrDriver::createDriver(id, options, scsiIf);
        } else {
            log_message(0, "");
            log_message(-2, "No driver found for '%s %s', available drivers:\n",
                        scsiIf->vendor().c_str(), scsiIf->product().c_str());
            CdrDriver::printDriverIds();

            log_message(0, "\nFor all recent recorder models either the 'generic-mmc' or");
            log_message(0, "the 'generic-mmc-raw' driver should work.");
            log_message(
                0, "Use option '--driver' to force usage of a driver, e.g.: --driver generic-mmc");
        }
    }

    return ret;
}

std::string Cdrdao::getDefaultDevice(DaoDeviceType req)
{
    int i, len;
    std::string buf;

    // This function should not be called if the command issues
    // doesn't actually require a device.
    assert(req != NO_DEVICE);

    ScsiIf::ScanData *sdata = ScsiIf::scan(&len);

    if (sdata) {
        for (i = 0; i < len; i++) {
            if (sdata[i].inUse)
                continue;

            auto testif = ScsiIf::create(sdata[i].dev);

            if (!testif || testif->init() != 0) {
                continue;
            }
            cd_page_2a *p2a;

            if (!(p2a = testif->checkMmc()))
                continue;

            if (req == NEED_CDR_R && !p2a->cd_r_read)
                continue;
            if (req == NEED_CDR_W && !p2a->cd_r_write)
                continue;
            if (req == NEED_CDRW_W && !p2a->cd_rw_write)
                continue;

            buf = sdata[i].dev;
            delete[] sdata;
            return buf;
        }
        delete[] sdata;
    }

    return buf;
}

CdrDriver *Cdrdao::setupDevice(DaoCommand cmd, const std::string &scsiDevice,
                               const std::string &driverId, int initDevice, int checkReady,
                               int checkEmpty, int readingSpeed, bool remote, bool reload)
{
    CdrDriver *cdr = NULL;
    DiskInfo *di = NULL;
    int inquiryFailed = 0;
    int retry = 0;
    int initTries = 2;
    int ret = 0;

    auto scsiIf = ScsiIf::create(scsiDevice);

    if (!scsiIf) {
        log_message(-2, "Cannot open SCSI device '%s'.", scsiDevice.c_str());
        return NULL;
    }

    switch (scsiIf->init()) {
    case 1:
        log_message(-2, "Run 'cdrdao scanbus' to list devices, and select one with "
                        "'--device device'.");
        return NULL;
        break;
    case 2:
        inquiryFailed = 1;
        break;
    }

    log_message(2, "%s: %s %s\tRev: %s", scsiDevice.c_str(), scsiIf->vendor().c_str(),
                scsiIf->product().c_str(), scsiIf->revision().c_str());

    if (inquiryFailed && driverId.empty()) {
        log_message(-2, "Inquiry failed and no driver id is specified.");
        log_message(-2, "Please use option --driver to specify a driver id.");
        return NULL;
    }

    if ((cdr = selectDriver(cmd, scsiIf, driverId)) == NULL) {
        return NULL;
    }

    log_message(2, "Using driver: %s (options 0x%04lx)\n", cdr->driverName(), cdr->options());

    if (!initDevice)
        return cdr;

    while (initTries > 0) {
        // clear unit attention
        cdr->rezeroUnit(0);
        if (readingSpeed >= 0) {
            if (!cdr->rspeed(readingSpeed)) {
                log_message(-2, "Reading speed %d is not supported by device.", readingSpeed);
                exit(1);
            }
        }

        if (checkReady) {
            retry = 0;

            while (retry < MAX_RETRY) {
                if (retry++)
                    sleep(3);
                if (!(ret = cdr->testUnitReady(1)))
                    break;
                if (ret == 1) {
                    delete cdr;
                    return NULL;
                }
                log_message(-1, "Unit not ready, still trying...");
            }

            if (ret != 0) {
                log_message(-2, "Unit not ready, giving up.");
                delete cdr;
                return NULL;
            }

            cdr->rezeroUnit(0);

            if (readingSpeed >= 0) {
                log_message(0, "Setting reading speed %d.", readingSpeed);
                if (!cdr->rspeed(readingSpeed)) {
                    log_message(-2, "Reading speed %d is not supported by device.", readingSpeed);
                    exit(1);
                }
            }

            if ((di = cdr->diskInfo()) == NULL) {
                log_message(-2, "Cannot get disk information.");
                delete cdr;
                return NULL;
            }

            if (checkEmpty && initTries == 2 && di->valid.empty && !di->empty &&
                (!di->valid.append || !di->append) && (!remote || reload)) {
                if (!reload) {
                    log_message(0, "Disk seems to be written - hit return to reload disk.");
                    fgetc(stdin);
                }

                log_message(1, "Reloading disk...");

                if (cdr->loadUnload(1) != 0) {
                    delete cdr;
                    return NULL;
                }

                sleep(1);
                cdr->rezeroUnit(0); // clear unit attention

                if (cdr->loadUnload(0) != 0) {
                    log_message(-2, "Cannot load tray.");
                    delete cdr;
                    return NULL;
                }

                initTries = 1;
            } else {
                initTries = 0;
            }
        } else {
            initTries = 0;
        }
    }

    if (readingSpeed >= 0) {
        if (!cdr->rspeed(readingSpeed)) {
            log_message(-2, "Reading speed %d is not supported by device.", readingSpeed);
            exit(1);
        }
    }

    return cdr;
}
