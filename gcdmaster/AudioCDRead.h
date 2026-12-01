/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 2026  Denis Leroy <denis@poolshark.org>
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

#ifndef __AUDIO_CD_READ_H__
#define __AUDIO_CD_READ_H__

#include <gtkmm.h>
#include <filesystem>
#include "gcdmaster.h"

class CdDevice;
class DeviceSelector;
class RecordCDSource;

class AudioCDRead : public Gtk::Window
{
  public:
    static Glib::RefPtr<AudioCDRead> create(Gtk::Window *parent);

    void update(unsigned long level);
    void start();

    // Emitted when the user starts reading, after the dialog was hidden:
    // device, data file, paranoia correction mode, sub-channel read mode,
    // continue on read errors.
    sigc::signal<void(CdDevice *, const std::string &, int, int, bool)> signalReadRequested;

  private:
    AudioCDRead(Gtk::Window *parent);

    void on_datafile_button_clicked();
    void on_device_selected();
    void execute();
    void executeConfirmed();

    RecordCDSource *CDSource_;
    Gtk::Button *datafileButton_;
    Gtk::Button *startButton_;
    std::filesystem::path datafilePath_;
    DeviceSelector *deviceSelector_;
    Gtk::Window *parent_;
};

#endif
