/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 1998  Andreas Mueller <mueller@daneb.ping.de>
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

#ifndef __SAMPLE_MANAGER_H
#define __SAMPLE_MANAGER_H

#include <gtkmm.h>

class Toc;
class TocEdit;
class TrackDataScrap;

class SampleManager
{
  public:
    SampleManager(unsigned long blocking);
    ~SampleManager();

    void setTocEdit(TocEdit *);

    unsigned long blocking() const;

    int scanToc(unsigned long start, unsigned long end, bool blocking = false);

    void getPeak(unsigned long start, unsigned long end, short *leftNeg, short *leftPos,
                 short *rightNeg, short *rightPos);

    void removeSamples(unsigned long start, unsigned long end, TrackDataScrap *);
    void copySamples(unsigned long start, unsigned long end, TrackDataScrap *);
    void insertSamples(unsigned long pos, unsigned long len, const TrackDataScrap *);

    int readSamples();

    // Computes the peaks of samples [start, end] synchronously, reading them
    // from 'source' instead of the edited TOC. 'source' must hold the same
    // samples at the same positions, e.g. a data file that cdrdao is still
    // writing. Peaks of blocks not scanned yet read as silence. Returns 0 on
    // success, 1 for bad parameters, 2 if the data could not be read.
    int scanFrom(const Toc *source, unsigned long start, unsigned long end);

    // The edited TOC was replaced by one with the same samples: keep the
    // peaks and read from the new TOC from now on.
    void tocReplaced();

  private:
    class SampleManagerImpl *impl_;
};

#endif
