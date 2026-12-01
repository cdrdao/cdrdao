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

#ifndef __RECORD_CD_TARGET_H
#define __RECORD_CD_TARGET_H

#include <gtk/gtk.h>
#include <gtkmm.h>

class TocEdit;
class CdDevice;
class DeviceSelector;

class RecordCDTarget : public Gtk::Box
{
  public:
    RecordCDTarget(Gtk::Window *);

    void update(unsigned long level);

    DeviceSelector *deviceSelector() { return devices_; }
    // The "Record Options" frame below the device list.
    Gtk::Frame *optionsFrame() { return optionsFrame_; }
    // Adds a row to the "Record Options" frame, above the "More Options" button.
    void appendOption(Gtk::Widget &widget);
    int getMultisession();
    int getCopies();
    int getSpeed();
    bool getEject();
    bool getOverburn();
    bool getReload();
    int getBuffer();

  private:
    DeviceSelector *devices_;
    Gtk::Frame *optionsFrame_;
    Gtk::Box *optionsBox_;
    Gtk::Box *moreOptionsRow_;
    int speed_ = 1;
    Gtk::Window *parent_;
    Gtk::Window *moreOptions_ = nullptr;

    Gtk::CheckButton *closeSessionButton_;
    Gtk::CheckButton *ejectButton_;
    Gtk::CheckButton *reloadButton_;
    Gtk::CheckButton *overburnButton_;

    Gtk::SpinButton *copiesSpinButton_;
    Gtk::SpinButton *speedSpinButton_;
    Gtk::CheckButton *speedButton_;

    Gtk::SpinButton *bufferSpinButton_;
    Gtk::Label *bufferRAMLabel_;

    void updateBufferRAMLabel();

    void moreOptions();
    void speedButtonChanged();
    void speedChanged();
};
#endif
