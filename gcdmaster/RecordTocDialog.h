/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 1998, 1999  Andreas Mueller <mueller@daneb.ping.de>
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

#ifndef __RECORD_TOC_DIALOG_H
#define __RECORD_TOC_DIALOG_H

#include <gtkmm.h>

class TocEdit;
class RecordTocSource;
class RecordCDTarget;
#include "CdDevice.h"

class RecordTocDialog : public Gtk::Window
{
  public:
    RecordTocDialog(Glib::RefPtr<TocEdit> tocEdit);

    void start(Gtk::Window *parent);
    void update(unsigned long level);

    // Emitted once a recording process was successfully started on the
    // device, with the options the user chose. For simulate mode 2 the
    // process started is the simulation; the receiver must start the write
    // (see CdDevice::RecordOptions) when it succeeds.
    sigc::signal<void(CdDevice *, const CdDevice::RecordOptions &)> signalRecordStarted;

  private:
    RecordTocSource *TocSource;
    RecordCDTarget *CDTarget;

    Glib::RefPtr<TocEdit> tocEdit_;

    // Updated from RadioButton to CheckButton
    Gtk::CheckButton *simulate_cb;
    Gtk::CheckButton *simulateBurn_cb;
    Gtk::CheckButton *burn_cb;

    void stop();
    void startAction();
    void checkCdText();
    void startActionConfirmed(int clicked_result);
};

#endif
