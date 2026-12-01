/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 2026 Denis Leroy <denis@poolshark.org>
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

#ifndef __DUPLICATE_CD_DIALOG_H
#define __DUPLICATE_CD_DIALOG_H

#include <gtkmm.h>

class CdDevice;
class DeviceSelector;
class RecordCDSource;
class RecordCDTarget;

// On-the-fly duplication: copies the disc in a source drive straight to a
// recorder, without an intermediate image ('cdrdao copy --on-the-fly').
// Needs two different drives, so Start stays disabled until a source and a
// different, idle recorder are selected.
class DuplicateCDDialog : public Gtk::Window
{
  public:
    static DuplicateCDDialog *create(Gtk::Window &parent);

    void start();
    void update(unsigned long level);

  private:
    DuplicateCDDialog();

    DeviceSelector *sourceSelector_;
    RecordCDSource *readOptions_;
    RecordCDTarget *target_;

    Gtk::CheckButton *simulate_cb_;
    Gtk::CheckButton *burn_cb_;
    Gtk::CheckButton *fastToc_cb_;
    Gtk::DropDown *writeMode_;
    Gtk::Button *startButton_;
    Gtk::Label *hint_;

    // Gives the option frames below the two device lists the same height, so
    // that the bottoms of the device lists line up.
    Glib::RefPtr<Gtk::SizeGroup> optionsSizeGroup_;

    bool active_ = false;

    // Why the selected drives can't be used, or "" if Start may be pressed.
    Glib::ustring selectionProblem() const;
    void updateStartButton();

    void stop();
    void startAction();
    void checkDestination();
    void startActionConfirmed();

    bool on_close_request() override;
};

#endif
