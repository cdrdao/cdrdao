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

#ifndef __AUDIOCDPROJECT_H__
#define __AUDIOCDPROJECT_H__

#include <gtk/gtk.h>
#include <gtkmm.h>
#include <memory>
#include <optional>

class Track;
class Sample;
class SoundIF;
class AudioCDView;
class TocInfoDialog;
class CddbWindow;
class TocEdit;
class RecordTocDialog;
class AudioCDRead;
class Cddb;
class TaskManager;

#include "Toc.h"
#include "gcdmaster.h"
#include "CddbWindow.h"
#include "CdDevice.h"

class AudioCDProject : public GCDWindow
{
  public:
    enum PlayStatus {
        PLAYING,
        PAUSED,
        STOPPED
    };

    static AudioCDProject *create(Glib::RefPtr<Gtk::Builder> builder, const Glib::ustring &path);

    virtual ~AudioCDProject();
    // Only meant to be called by the builder get_widget_derived().
    AudioCDProject(BaseObjectType *cobject, const Glib::RefPtr<Gtk::Builder> &builder);

    bool on_close_request() override;
    void saveProject();
    void saveAsProject();
    void recordToc2CD();
    void tocRead();
    void CDRead();

    unsigned long playPosition();

    unsigned long getDelay();

    bool appendTrack(const char *file);
    bool appendTracks(std::list<std::string> &);
    bool appendFiles(std::list<std::string> &);
    bool insertFiles(std::list<std::string> &);

    PlayStatus playStatus() { return playStatus_; }

    Glib::RefPtr<TocEdit> tocEdit() { return tocEdit_; }

    void statusMessage(const char *fmt, ...);

    // With 'keepSamples', the waveform computed so far is kept if the new
    // TOC has the same length (see TocEdit::toc()).
    void loadNewToc(const std::string &path, bool anonymous = false, bool keepSamples = false);

    // Disc operations run by a cdrdao process on 'device' (currently CD
    // writing; reading and duplication will follow). Instead of a progress
    // dialog, the project view shows the progress over the waveform and the
    // status bar shows the state, with an Abort button. Editing is blocked
    // until the process ends. 'simulate' is the recordDao() simulate mode.
    void beginDeviceOperation(CdDevice *device, CdDevice::Action action, int simulate = 0);
    bool deviceOperationActive() const { return opDevice_ != nullptr; }

    // Controls for app bar
    void cancelEnable(bool);
    sigc::signal<void()> signalCancelClicked;

  protected:
    void setup(int number, const Glib::ustring &path);

    Gtk::Button *buttonPlay_;
    Gtk::Button *buttonStop_;
    Gtk::Button *buttonPause_;

    virtual void on_play_clicked();
    virtual void on_stop_clicked();
    virtual void on_pause_clicked();
    virtual void on_zoom_in_clicked();
    virtual void on_zoom_out_clicked();
    virtual void on_zoom_fit_clicked();
    virtual void on_cancel_clicked();

    virtual void status(const char *msg);
    virtual void errorDialog(const Glib::ustring &msg);
    virtual void progress(double val);
    virtual void spin(bool);
    virtual void fullView();
    virtual void sampleSelect(unsigned long, unsigned long);
    virtual void saveAsDone(Glib::RefPtr<Gtk::FileDialog>, const Glib::RefPtr<Gio::AsyncResult> &);

    virtual void updateWindowTitle();

    void playStart();
    void playStart(unsigned long start, unsigned long end);
    void playPause();
    void playStop();

    Glib::RefPtr<TocEdit> tocEdit_;

  private:
    TocReader tocReader;
    Glib::RefPtr<Gtk::Builder> builder_;
    int projectNumber_;
    bool new_ = false;

    SoundIF *soundInterface_;
    unsigned long playLength_; // remaining play length
    unsigned long playBurst_;
    unsigned long playPosition_;
    // Sample last written to the audio marker by playback itself. A click
    // moves the marker without updating this, so resume can tell them apart.
    unsigned long playbackSample_ = 0;
    bool playbackSampleValid_ = false;
    Sample *playBuffer_;
    bool playAbort_;

    bool playCallback();

    Glib::RefPtr<Gio::SimpleAction> play_action_, pause_action_, stop_action_;
    Glib::RefPtr<Gio::SimpleAction> toc_read_action_, cd_read_action_;
    Glib::RefPtr<Gio::SimpleAction> save_action_, save_as_action_;
    Glib::RefPtr<Gio::SimpleAction> record_action_, drag_mode_action_;
    Glib::RefPtr<Gio::SimpleAction> zoom_in_action_, zoom_out_action_, zoom_fit_action_;

    // Running disc operation, see beginDeviceOperation().
    CdDevice *opDevice_ = nullptr;
    CdDevice::Action opAction_ = CdDevice::A_NONE;
    int opSimulate_ = 0;
    bool opAbortRequested_ = false;
    bool opSeenData_ = false;
    // Write to start once the running simulation succeeds ("simulate
    // then write").
    std::optional<CdDevice::RecordOptions> opPendingWrite_;
    // Read CD: parameters of the cdrdao process started once the fast TOC
    // read is done, the TOC file it writes, and the waveform preview built
    // from the data file while it is written.
    std::string opReadDataFile_;
    int opReadCorrection_ = 0;
    int opReadSubChanMode_ = 0;
    bool opReadContinueOnErrors_ = false;
    std::string opTocFile_;
    std::string opPreviewFile_; // empty: no preview
    unsigned long opPreviewScanned_ = 0;
    gint64 opPreviewLast_ = 0;
    // In-process device work (fast TOC read). Separate from the TocEdit
    // queue, whose start/end would interfere with the edit blocking.
    std::unique_ptr<TaskManager> deviceTasks_;
    int opStatus_ = 0;
    int opTotalTracks_ = 0;
    int opTrack_ = 0;
    int opTrackProgress_ = 0;
    int opTotalProgress_ = 0;
    int opBufferFill_ = 0;
    int opWriterFill_ = 0;
    gint64 opStartTime_ = 0;     // g_get_monotonic_time() at start
    gint64 opProgressStart_ = 0; // ... when data progress started, for estimates
    sigc::connection opFinishedConn_;
    sigc::connection opTimerConn_;
    Glib::RefPtr<Gtk::Button> abortButton_;

    void startRecordOperation(CdDevice *device, const CdDevice::RecordOptions &options);
    void startReadOperation(CdDevice *device, const std::string &dataFile, int correction,
                            int subChanMode, bool continueOnErrors);
    void readTocDone(Toc *toc);
    void previewScan(bool final);
    void finishDeviceOperation(const Glib::ustring &msg, bool failed);
    bool startPendingWrite(CdDevice *device);
    void endDeviceOperation(CdDevice *device);
    void updateDeviceOperation();
    void showDeviceOperationStatus();
    void abortDeviceOperation();
    void setOperationActionsEnabled(bool enabled);
    unsigned long operationSample() const;

    AudioCDView *audioCDView_;
    Glib::RefPtr<RecordTocDialog> recordTocDialog_;
    Glib::RefPtr<TocInfoDialog> tocInfoDialog_;
    Glib::RefPtr<CddbWindow> cddbWindow_;
    Glib::RefPtr<Gtk::ToggleButton> selectToggle_;
    Glib::RefPtr<Gtk::ToggleButton> zoomToggle_;
    Glib::RefPtr<AudioCDRead> cdReader_;
    void projectInfo();
    void cddbQuery();
    void cddbQuery1(Cddb *, CddbWindow::Error);
    void cddbQuery2(Cddb *, CddbWindow::Error);
    virtual void update(unsigned long level) override;

    Glib::RefPtr<Gtk::Label> headerBarTitle_;
    Glib::RefPtr<Gtk::Label> statusbar_;
    Glib::RefPtr<Gtk::ProgressBar> progressbar_;
    Glib::RefPtr<Gtk::Button> stopButton_;

    enum PlayStatus playStatus_;
};
#endif
