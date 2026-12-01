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

#ifndef __RECORD_CD_SOURCE_H
#define __RECORD_CD_SOURCE_H

class CdDevice;

class RecordCDSource : public Gtk::Frame
{
  public:
    RecordCDSource(Gtk::Window *);

    int getCorrection();
    int getSubChanReadMode();
    // "Ignore incorrect TOC": proceed even if the source TOC looks
    // unsuitable (cdrdao --force).
    bool getForce();
    // "Continue if errors found": replace unreadable audio with silence
    // instead of stopping (cdrdao --continue-on-read-errors).
    bool getContinueOnErrors();

    // Adds a widget below the check buttons, for options only one
    // dialog uses.
    void appendOption(Gtk::Widget &widget);

    struct CorrectionTable {
        int correction;
        const char *name;
    };

    struct SubChanReadModeTable {
        int mode;
        const char *name;
    };

  private:
    int correction_ = 0;
    int subChanReadMode_ = 0;

    Gtk::Window *parent_;
    Gtk::Window *moreOptions_ = nullptr;

    Gtk::DropDown *correctionMenu_;
    Gtk::DropDown *subChanReadModeMenu_;
    Gtk::CheckButton *continueOnErrorButton_;
    Gtk::CheckButton *ignoreIncorrectTOCButton_;
    Gtk::Box *optionsBox_;
    // Last widget of the check button group, appendOption() inserts after it.
    Gtk::Widget *lastOption_;

    void moreOptions();

    void setCorrection();
    void setSubChanReadMode();
};

#endif
