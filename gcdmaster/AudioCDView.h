/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 2000  Andreas Mueller <mueller@daneb.ping.de>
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

#ifndef __AUDIO_CD_VIEW_H__
#define __AUDIO_CD_VIEW_H__

#include <gtk/gtk.h>
#include <gtkmm.h>

class SampleDisplay;
class TrackInfoDialog;
class AddFileDialog;
class AddSilenceDialog;
class Track;
class TocEditView;

enum {
    TARGET_URI_LIST,
};

class AudioCDView : public Gtk::Box
{
  public:
    AudioCDView(AudioCDProject *project);

    sigc::signal<void()> add_view;

    virtual TocEditView *tocEditView() const { return tocEditView_; }
    void update(unsigned long level = 0);

    enum Mode {
        ZOOM,
        SELECT
    };
    void mode(Mode m) { mode_ = m; }
    Mode mode() { return mode_; }

    void zoomIn();
    void zoomx2();
    void zoomOut();
    void fullView();

    void setAudioMarker(unsigned long sample);
    bool getAudioMarker(unsigned long *sample) const;

    sigc::signal<void(unsigned long)> signal_tocModified;

    // Disc operation mode (CD writing, ...): the view shows the whole
    // disc and does not accept edits or pointer interaction. The progress
    // overlay is left in place when the operation ends, until the user
    // clicks in the view or the TOC changes.
    void setOperationMode(bool active);
    bool operationMode() const { return operationMode_; }
    void setOperationProgress(unsigned long sample);
    void clearOperationProgress();

  protected:
    static const char *sample2string(unsigned long sample);
    static unsigned long string2sample(const char *s);

  private:
    AudioCDProject *project_;
    TocEditView *tocEditView_;

    Glib::RefPtr<TrackInfoDialog> trackInfoDialog_;
    Glib::RefPtr<AddFileDialog> addFileDialog_;
    Glib::RefPtr<AddSilenceDialog> addSilenceDialog_;

    Glib::RefPtr<Gio::SimpleAction> trackInfoAction_;

    Mode mode_;
    bool operationMode_ = false;
    SampleDisplay *sampleDisplay_;

    Gtk::Entry *markerPos_;
    Gtk::Label *cursorPos_;
    Gtk::Entry *selectionStartPos_;
    Gtk::Entry *selectionEndPos_;
    Gtk::Scrollbar *scrollBar_;

    void setup_actions();
    void updateLocks();
    void tocBlockedMsg();
    void markerSetCallback(unsigned long);
    void cursorMovedCallback(unsigned long);
    void selectionSetCallback(unsigned long, unsigned long);
    void selectAll();
    void selectionClearedCallback();
    void trackMarkSelectedCallback(int trackNr, int indexNr);
    void trackMarkMovedCallback(const Track *, int trackNr, int indexNr, unsigned long sample);
    int snapSampleToBlock(unsigned long sample, long *block);

    void trackInfo();
    void cutTrackData();
    void copyTrackData();
    void pasteTrackData();
    bool forwardToFocusedEditable(const char *action);
    void addTrackMark();
    void addIndexMark();
    void addPregap();
    void removeTrackMark();
    void appendSilence();
    void insertSilence();
    void appendTrack();
    void appendFile();
    void insertFile();
    int getMarker(unsigned long *sample);
    void markerSet();

    void selectionSet();

    bool on_drop(const Glib::ValueBase &value, double x, double y);
};

#endif
