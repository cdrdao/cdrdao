/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 1998-2000  Andreas Mueller <mueller@daneb.ping.de>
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

#include "config.h"
#include "log.h"

#include <assert.h>
#include <cstring>
#include <glibmm/i18n.h>
#include <gtkmm.h>
#include <filesystem>
#include <iostream>

#include "CdrdaoDirect.h"
#include "AudioCDProject.h"
#include "AudioCDView.h"
#include "AudioCDRead.h"
#include "MessageBox.h"
#include "RecordTocDialog.h"
#include "SoundIF.h"
#include "Toc.h"
#include "TocEdit.h"
#include "TocEditView.h"
#include "TocInfoDialog.h"
#include "gcdmaster.h"
#include "guiUpdate.h"
#include "util.h"
#include "xcdrdao.h"
#include "CddbWindow.h"
#include "remote.h"
#include "SampleManager.h"
#include "TaskManager.h"
#include "trackdb/TempFileManager.h"

#include <algorithm>

AudioCDProject *AudioCDProject::create(Glib::RefPtr<Gtk::Builder> builder,
                                       const Glib::ustring &path)
{
    static int nextNumber = 0;
    builder->add_from_resource("/org/gnome/gcdmaster/window.ui");
    builder->add_from_resource("/org/gnome/gcdmaster/gears_audio_menu.ui");
    builder->add_from_resource("/org/gnome/gcdmaster/app_menu.ui");

    auto cssProvider = Gtk::CssProvider::create();
    cssProvider->load_from_resource("/org/gnome/gcdmaster/gcdmaster.css");

    auto window = Gtk::Builder::get_widget_derived<AudioCDProject>(builder, "app_window");
    if (!window)
        throw std::runtime_error("app_window resource error");

    window->setup(nextNumber++, path);
    return window;
}

AudioCDProject::AudioCDProject(BaseObjectType *cobject, const Glib::RefPtr<Gtk::Builder> &builder)
    : GCDWindow(cobject), builder_(builder)
{
    // Add actions
    save_action_ = add_action("save", sigc::mem_fun(*this, &AudioCDProject::saveProject));
    save_as_action_ = add_action("save-as", sigc::mem_fun(*this, &AudioCDProject::saveAsProject));
    add_action("project-info", sigc::mem_fun(*this, &AudioCDProject::projectInfo));
    add_action("cddb", sigc::mem_fun(*this, &AudioCDProject::cddbQuery));
    toc_read_action_ = add_action("toc-read", sigc::mem_fun(*this, &AudioCDProject::tocRead));
    cd_read_action_ = add_action("cd-read", sigc::mem_fun(*this, &AudioCDProject::CDRead));
    record_action_ = add_action("record", sigc::mem_fun(*this, &AudioCDProject::recordToc2CD));
    play_action_ = add_action("play", sigc::mem_fun(*this, &AudioCDProject::on_play_clicked));
    stop_action_ = add_action("stop", sigc::mem_fun(*this, &AudioCDProject::on_stop_clicked));
    pause_action_ = add_action("pause", sigc::mem_fun(*this, &AudioCDProject::on_pause_clicked));

    zoom_in_action_ =
        add_action("zoom-in", sigc::mem_fun(*this, &AudioCDProject::on_zoom_in_clicked));
    zoom_out_action_ =
        add_action("zoom-out", sigc::mem_fun(*this, &AudioCDProject::on_zoom_out_clicked));
    zoom_fit_action_ =
        add_action("zoom-fit", sigc::mem_fun(*this, &AudioCDProject::on_zoom_fit_clicked));

    // Radio Buttons nonsense. Just doesn't work from UI, requires
    // some ridiculously complicated hoop jumping.  Action needs to be
    // added BEFORE the UI is loaded, which is impossible since we're
    // using get_widget_derived().
    auto action = Gio::SimpleAction::create_radio_string("drag-mode", "select");
    action->signal_change_state().connect([action, this](const Glib::VariantBase &state) {
        auto str_state = Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(state);
        if (str_state.get() == "select")
            this->audioCDView_->mode(AudioCDView::SELECT);
        else
            this->audioCDView_->mode(AudioCDView::ZOOM);
        action->set_state(state);
    });
    add_action(action);
    drag_mode_action_ = action;

    auto audio_toolbar = builder_->get_object<Gtk::Box>("audio-toolbar");
    auto sep_mode = builder->get_object<Gtk::Separator>("sep-mode");
    auto rbt1 = Gtk::make_managed<Gtk::ToggleButton>();
    rbt1->set_active(true);
    rbt1->set_icon_name("zoom-fit-best-symbolic");
    rbt1->set_action_name("win.drag-mode");
    rbt1->set_action_target_value(Glib::Variant<Glib::ustring>::create("zoom"));
    audio_toolbar->insert_child_after(*rbt1, *sep_mode);
    auto rbt2 = Gtk::make_managed<Gtk::ToggleButton>("Z");
    rbt2->set_active(false);
    rbt2->set_group(*rbt1);
    rbt2->set_icon_name("edit-select-all-symbolic");
    rbt2->set_action_name("win.drag-mode");
    rbt2->set_action_target_value(Glib::Variant<Glib::ustring>::create("select"));
    audio_toolbar->insert_child_after(*rbt2, *rbt1);

    // App menu
    auto app_menu_button = builder->get_object<Gtk::MenuButton>("app-menu-button");
    auto app_menu = builder->get_object<Gio::MenuModel>("app-menu");
    app_menu_button->set_menu_model(app_menu);

    {
        // Window menus
        auto gears = builder->get_object<Gtk::MenuButton>("gears");
        auto wmenu = builder->get_object<Gio::MenuModel>("audiocd-menu");
        auto disc_ops = builder->get_object<Gtk::MenuButton>("disc-ops");
        auto disc_ops_menu = builder->get_object<Gio::MenuModel>("disc-ops-menu");
        if (!(gears && wmenu && disc_ops && disc_ops_menu))
            throw std::runtime_error("Missing UI resources");
        gears->set_menu_model(wmenu);
        disc_ops->set_menu_model(disc_ops_menu);
    }

    headerBarTitle_ = builder->get_object<Gtk::Label>("header-bar-title");
    selectToggle_ = builder->get_object<Gtk::ToggleButton>("select-mode");
    zoomToggle_ = builder->get_object<Gtk::ToggleButton>("zoom-mode");

    soundInterface_ = nullptr;
    buttonPlay_ = nullptr;
    buttonStop_ = nullptr;
    buttonPause_ = nullptr;
    audioCDView_ = nullptr;

    playStatus_ = STOPPED;
    playBurst_ = 588 * 10;
    playBuffer_ = new Sample[playBurst_];

    // Setup widgets on status bar.
    progressbar_ = builder_->get_object<Gtk::ProgressBar>("progress-bar");
    progressbar_->set_pulse_step(0.01);

    statusbar_ = builder_->get_object<Gtk::Label>("status-bar-label");

    stopButton_ = builder_->get_object<Gtk::Button>("gtk-stop");
    stopButton_->signal_clicked().connect(sigc::mem_fun(*this, &AudioCDProject::on_cancel_clicked));

    abortButton_ = builder_->get_object<Gtk::Button>("abort-button");
    abortButton_->signal_clicked().connect(
        sigc::mem_fun(*this, &AudioCDProject::abortDeviceOperation));

    soundInterface_ = SoundIF::create();
    if (!soundInterface_) {
        play_action_->set_enabled(false);
        pause_action_->set_enabled(false);
        stop_action_->set_enabled(false);
    }
}

void AudioCDProject::loadNewToc(const std::string &tocfile, bool anonymous, bool keepSamples)
{
    if (tocEdit_->readToc(tocfile.c_str(), keepSamples) != 0) {
        errorDialog("Unable to parse audio CD TOC content");
        return;
    }
    if (anonymous) {
        std::ostringstream oss;
        oss << "unnamed-" << projectNumber_ << ".toc";
        tocEdit_->filename(oss.str().c_str());
        new_ = true;
        tocEdit_->tocDirty(true);
    }
    updateWindowTitle();
    guiUpdate(UPD_ALL);
    fullView();
}

void AudioCDProject::setup(int number, const Glib::ustring &path)
{
    projectNumber_ = number;
    if (path.empty()) {
        tocEdit_ = Glib::make_refptr_for_instance<TocEdit>(new TocEdit(nullptr, ""));
        set_size_request(600, 200);
        std::ostringstream oss;
        oss << "unnamed-" << projectNumber_ << ".toc";
        tocEdit_->filename(oss.str().c_str());
        new_ = true;
    } else {
        auto ext = Util::fileExtension(path);

        switch (ext) {
        case Util::FileExtension::TOC:
        case Util::FileExtension::CUE:
            tocEdit_ = Glib::make_refptr_for_instance<TocEdit>(new TocEdit(nullptr, ""));
            if (tocEdit_->readToc(path.c_str()) != 0)
                throw std::runtime_error("Could not parse TOC file");
            break;
        default:
            throw std::runtime_error("Unrecognized format");
        }
    }

    if (tocEdit_) {
        // Connect TocEdit signals to us.
        tocEdit_->signalStatusMessage.connect(sigc::mem_fun(*this, &AudioCDProject::status));
        tocEdit_->signalProgressFraction.connect(sigc::mem_fun(*this, &AudioCDProject::progress));
        tocEdit_->signalSpinner.connect(sigc::mem_fun(*this, &AudioCDProject::spin));
        tocEdit_->signalFullView.connect(sigc::mem_fun(*this, &AudioCDProject::fullView));
        tocEdit_->signalSampleSelection.connect(
            sigc::mem_fun(*this, &AudioCDProject::sampleSelect));
        tocEdit_->signalCancelEnable.connect(sigc::mem_fun(*this, &AudioCDProject::cancelEnable));
        tocEdit_->signalError.connect(sigc::mem_fun(*this, &AudioCDProject::errorDialog));

        tocEdit_->signalProgressPulse.connect(
            sigc::mem_fun(*progressbar_, &Gtk::ProgressBar::pulse));
        signalCancelClicked.connect(sigc::mem_fun(*tocEdit_, &TocEdit::queueAbort));

        if (tocEdit_->isQueueActive())
            cancelEnable(true);
    }

    audioCDView_ = Gtk::make_managed<AudioCDView>(this);
    audioCDView_->set_expand(true);
    audioCDView_->signal_tocModified.connect(sigc::mem_fun(*this, &AudioCDProject::update));

    auto vbox = dynamic_cast<Gtk::Box *>(get_first_child());
    auto audio_toolbar = builder_->get_object<Gtk::Box>("audio-toolbar");
    vbox->insert_child_after(*audioCDView_, *audio_toolbar);
    audioCDView_->tocEditView()->sampleViewFull();
    updateWindowTitle();
    guiUpdate(UPD_ALL);
    present();
}

AudioCDProject::~AudioCDProject()
{
    delete[] playBuffer_;
    delete soundInterface_;
}

void AudioCDProject::updateWindowTitle()
{
    std::string s;
    if (tocEdit_->tocDirty())
        s += "* ";
    s += tocEdit_->filename().filename();

    set_title(s);
    s += " - Gnome CD Master";
    if (headerBarTitle_)
        headerBarTitle_->set_label(s);
}

void AudioCDProject::status(const char *msg)
{
    statusMessage(msg);
}

void AudioCDProject::errorDialog(const Glib::ustring &msg)
{
    ErrorBox::message(*this, msg);
}

void AudioCDProject::progress(double val)
{
    progressbar_->set_fraction(val);
}

void AudioCDProject::spin(bool val)
{
    if (val) {
        auto busy = Gdk::Cursor::create("wait");
        set_cursor(busy);
    } else {
        set_cursor();
    }
}

void AudioCDProject::fullView()
{
    if (audioCDView_)
        audioCDView_->fullView();
}

void AudioCDProject::sampleSelect(unsigned long start, unsigned long len)
{
    audioCDView_->tocEditView()->sampleSelect(start, len);
}

void AudioCDProject::cancelEnable(bool enable)
{
    if (stopButton_)
        stopButton_->set_sensitive(enable);
}

bool AudioCDProject::on_close_request()
{
    log_message(0, "AudioCDProject: close request");
    if (opDevice_) {
        MessageBox::message(*this, _("A disc operation is in progress"),
                            {_("Abort it before closing the project.")});
        return true;
    }
    if (tocEdit_->tocDirty()) {

        Glib::ustring message = "Project ";
        message += tocEdit_->filename().string();
        message += " not saved.";

        auto box = Ask2Box::create(*this, message, 1, {_("Are you sure you want to close it ?")});

        box->dialogDone.connect([this](int result) {
            if (result != 0)
                return;

            if (tocEdit_ && tocEdit_->isQueueActive()) {
                tocEdit_->queueAbort();
            }

            if (playStatus_ == PLAYING || playStatus_ == PAUSED) {
                playStop();
            }
            this->set_visible(false);
        });
        box->choose();
        return true;
    }
    return false;
}

void AudioCDProject::saveProject()
{
    if (new_) {
        saveAsProject();
        return;
    }

    if (tocEdit_->saveToc() == 0) {
        statusMessage(_("Project saved to \"%s\"."), tocEdit_->filename().c_str());
        guiUpdate(UPD_TOC_DIRTY);
    } else {
        Glib::ustring s(_("Cannot save toc to \""));
        s += tocEdit_->filename().string();
        s += "\":";

        errorDialog(s);
    }
}

void AudioCDProject::saveAsProject()
{
    auto dialog = Gtk::FileDialog::create();
    dialog->set_modal(true);
    dialog->set_title(_("Save Project"));
    dialog->save(sigc::bind<0>(sigc::mem_fun(*this, &AudioCDProject::saveAsDone), dialog));
}

void AudioCDProject::saveAsDone(Glib::RefPtr<Gtk::FileDialog> dialog,
                                const Glib::RefPtr<Gio::AsyncResult> &result)
{
    try {
        auto file = dialog->save_finish(result);
        if (file) {
            if (tocEdit_->saveAsToc(file->get_path()) == 0) {
                statusMessage(_("Project saved to \"%s\"."), tocEdit_->filename().c_str());
                updateWindowTitle();
                guiUpdate(UPD_TOC_DIRTY);
                new_ = false;
            } else {
                std::string m(_("Cannot save toc to \""));
                m += tocEdit_->filename();
                m += "\":";
                errorDialog(m);
            }
        }
    } catch (...) {
    }
}

void AudioCDProject::recordToc2CD()
{
    if (opDevice_)
        return;

    if (!recordTocDialog_) {
        recordTocDialog_ =
            Glib::make_refptr_for_instance<RecordTocDialog>(new RecordTocDialog(tocEdit_));
        recordTocDialog_->signalRecordStarted.connect(
            sigc::mem_fun(*this, &AudioCDProject::startRecordOperation));
    }

    recordTocDialog_->start(this);
    recordTocDialog_->present();
}

void AudioCDProject::tocRead()
{
    if (tocEdit_->tocDirty()) {
        MessageBox::message(*this, _("Save your project first"),
                            {_("This will replace your current project.")});
        return;
    }
    try {
        auto task = new FastTocRead();
        task->signalDone.connect([this, task](Toc *toc) {
            if (toc) {
                this->tocEdit_->toc(toc, "", true);
            } else {
                this->errorDialog(_("Unable to extra disc TOC"));
            }
            delete (task);
            guiUpdate(UPD_ALL);
            this->fullView();
        });
        tocEdit_->taskManager().addJob(task);
    } catch (...) {
        MessageBox::message(*this, _("Insert an audio CD first."));
    }
}

void AudioCDProject::CDRead()
{
    if (tocEdit_->tocDirty()) {
        MessageBox::message(*this, _("Save your project first"),
                            {_("This will replace your current project.")});
        return;
    }
    if (opDevice_)
        return;

    if (!cdReader_) {
        cdReader_ = AudioCDRead::create(this);
        cdReader_->signalReadRequested.connect(
            sigc::mem_fun(*this, &AudioCDProject::startReadOperation));
    }

    cdReader_->present();
}

void AudioCDProject::projectInfo()
{
    if (!tocInfoDialog_)
        tocInfoDialog_ = Glib::make_refptr_for_instance<TocInfoDialog>(new TocInfoDialog(this));

    tocInfoDialog_->start(tocEdit_.get());
    tocInfoDialog_->present();
}

void AudioCDProject::cddbQuery()
{
    spin(true);
    if (!cddbWindow_) {
        cddbWindow_ = CddbWindow::create(tocEdit_);
        cddbWindow_->signalQueryDone.connect(sigc::mem_fun(*this, &AudioCDProject::cddbQuery1));
        cddbWindow_->signalReadDone.connect(sigc::mem_fun(*this, &AudioCDProject::cddbQuery2));
    }
    cddbWindow_->setTocEdit(tocEdit_);
    cddbWindow_->doQuery();
}

void AudioCDProject::cddbQuery1(Cddb *cddb, CddbWindow::Error err)
{
    if (err != CddbWindow::OK) {
        spin(false);
        if (err == CddbWindow::CONNERR) {
            ErrorBox::message(*this, _("Unable to connect to CDDB server."));
        } else if (err == CddbWindow::QUERYERR) {
            ErrorBox::message(*this, _("An error occured while talking to CDDB server."));
        }
        statusMessage("");
        return;
    }

    auto rc = cddb->queryResults().size();

    log_message(0, "CDDB Query done with %zu results, err=%d", rc, err);

    if (rc > 0) {
        statusMessage("Downloading CDDB data for %s...", cddb->queryResults()[0].title.c_str());
        cddbWindow_->getEntry(cddb->queryResults()[0].category, cddb->queryResults()[0].diskId);
    } else {
        statusMessage("CDDB query yielded %d possible match%s.", rc, (rc > 1 ? "es" : ""));
        spin(false);
    }
}

void AudioCDProject::cddbQuery2(Cddb *cddb, CddbWindow::Error err)
{
    spin(false);

    if (err == CddbWindow::READERR) {
        ErrorBox::message(*this,
                          _("An error occured while downloading data from the CDDB server."));
        return;
    }

    assert(cddb->dbEntry().has_value());

    statusMessage("Data found for \"%s / %s\". CD-TEXT updated.",
                  cddb->dbEntry()->diskArtist.c_str(), cddb->dbEntry()->diskTitle.c_str());

    log_message(0, "CDDB Read done: has result? %d, err=%d", cddb->dbEntry().has_value(), err);
}

void AudioCDProject::update(unsigned long level)
{
    log_message(1, "[update %lx] AudioCDProject", level);
    // FIXME: Here we should update the menus and the icons
    //        this is, enabled/disabled.

    level |= tocEdit_->updateLevel();

    if (level & (UPD_TOC_DIRTY | UPD_TOC_DATA))
        updateWindowTitle();

    audioCDView_->update(level);

    if (tocInfoDialog_)
        tocInfoDialog_->update(level);

    if (recordTocDialog_)
        recordTocDialog_->update(level);

    if (cdReader_)
        cdReader_->update(level);

    if (soundInterface_) {
        if (level & UPD_PLAY_STATUS) {
            bool sensitivity[3][3] = {
                // PLAY  PAUSE STOP
                {false, true, true}, // Playing
                {true, true, true},  // Paused
                {true, false, false} // Stopped
            };
            play_action_->set_enabled(sensitivity[playStatus_][0]);
            pause_action_->set_enabled(sensitivity[playStatus_][1]);
            stop_action_->set_enabled(sensitivity[playStatus_][2]);
        }
        if (level & UPD_EDITABLE_STATE) {
            play_action_->set_enabled(tocEdit_->editable());
        }
    }

    save_action_->set_enabled(!tocEdit_->empty());
    save_as_action_->set_enabled(!tocEdit_->empty());
    // Nothing to write without sample data (e.g. after a fast TOC read).
    record_action_->set_enabled(tocEdit_->hasSamples());
    stopButton_->set_sensitive(tocEdit_->isQueueActive());

    if (opDevice_) {
        if (level & UPD_PROGRESS_STATUS)
            updateDeviceOperation();
        // The play status handling above may have re-enabled actions.
        setOperationActionsEnabled(false);
    }
}

static std::string formatDuration(gint64 usecs)
{
    long secs = usecs > 0 ? (long)(usecs / G_USEC_PER_SEC) : 0;
    char buf[32];
    snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", secs / 3600, (secs % 3600) / 60, secs % 60);
    return buf;
}

void AudioCDProject::beginDeviceOperation(CdDevice *device, CdDevice::Action action, int simulate)
{
    if (!device || opDevice_)
        return;

    if (playStatus_ != STOPPED)
        playStop();

    opDevice_ = device;
    opAction_ = action;
    opSimulate_ = simulate;
    opAbortRequested_ = false;
    opSeenData_ = false;
    opStatus_ = opTotalTracks_ = opTrack_ = opTrackProgress_ = opTotalProgress_ = 0;
    opBufferFill_ = opWriterFill_ = 0;
    opStartTime_ = g_get_monotonic_time();
    opProgressStart_ = 0;

    // Reading starts with an in-process TOC read: no cdrdao process yet.
    if (device->busy())
        log_message(0, "Disc operation started on %s: %s", device->dev().c_str(),
                    device->commandLine().c_str());
    else
        log_message(0, "Disc operation started on %s", device->dev().c_str());

    tocEdit_->blockEdit();
    audioCDView_->setOperationMode(true);
    setOperationActionsEnabled(false);

    abortButton_->set_sensitive(true);
    abortButton_->set_visible(true);
    statusbar_->set_tooltip_text(device->commandLine());

    opFinishedConn_ = device->signalProcessFinished.connect(
        sigc::mem_fun(*this, &AudioCDProject::endDeviceOperation));
    opTimerConn_ = Glib::signal_timeout().connect_seconds(
        [this]() {
            if (opAction_ == CdDevice::A_READ && opStatus_ == PGSMSG_RCD_EXTRACTING)
                previewScan(false);
            showDeviceOperationStatus();
            return true;
        },
        1);

    showDeviceOperationStatus();
    guiUpdate(UPD_EDITABLE_STATE);
}

void AudioCDProject::startRecordOperation(CdDevice *device,
                                          const CdDevice::RecordOptions &options)
{
    beginDeviceOperation(device, CdDevice::A_RECORD, options.simulate ? 1 : 0);
    if (opDevice_ != device)
        return;

    if (options.simulate == 2) {
        CdDevice::RecordOptions write = options;
        write.simulate = 0;
        // Some drives need the disc reloaded before writing after a
        // simulation; cdrdao only does it when necessary.
        write.reload = 1;
        opPendingWrite_ = write;
        showDeviceOperationStatus();
    }
}

// Starts the write that follows a successful simulation, keeping the
// operation (view lock, Abort button) going. Returns false if it could not
// be started.
bool AudioCDProject::startPendingWrite(CdDevice *device)
{
    CdDevice::RecordOptions options = *opPendingWrite_;
    opPendingWrite_.reset();

    log_message(0, "Simulation succeeded, starting to write");
    if (!device->recordDao(tocEdit_.get(), options))
        return false;

    opSimulate_ = 0;
    opSeenData_ = false;
    opStatus_ = opTotalTracks_ = opTrack_ = opTrackProgress_ = opTotalProgress_ = 0;
    opBufferFill_ = opWriterFill_ = 0;
    opProgressStart_ = 0;
    audioCDView_->clearOperationProgress();
    statusbar_->set_tooltip_text(device->commandLine());
    log_message(0, "Disc operation continued on %s: %s", device->dev().c_str(),
                device->commandLine().c_str());
    showDeviceOperationStatus();
    return true;
}

void AudioCDProject::setOperationActionsEnabled(bool enabled)
{
    for (auto &a : {toc_read_action_, cd_read_action_, zoom_in_action_, zoom_out_action_,
                    zoom_fit_action_, drag_mode_action_})
        if (a)
            a->set_enabled(enabled);

    // Recording also needs sample data, which a fast TOC read doesn't provide.
    if (record_action_)
        record_action_->set_enabled(enabled && tocEdit_->hasSamples());

    // Playback actions are restored by update(UPD_PLAY_STATUS).
    if (!enabled)
        for (auto &a : {play_action_, pause_action_, stop_action_})
            a->set_enabled(false);
}

// Position on the disc, in samples, that the running operation has reached.
unsigned long AudioCDProject::operationSample() const
{
    Toc *toc = tocEdit_->toc();
    if (!toc)
        return 0;

    unsigned long total = toc->length().samples();

    switch (opStatus_) {
    case PGSMSG_WCD_DATA: {
        // trackProgress is relative to the whole track, pre-gap included.
        Msf start, end;
        TrackIterator itr(toc);
        if (opTrack_ > 0 && itr.find(opTrack_, start, end)) {
            unsigned long s = start.samples();
            unsigned long e = end.samples();
            if (e < s)
                e = s;
            return s + (unsigned long)((unsigned long long)(e - s) *
                                       std::clamp(opTrackProgress_, 0, 1000) / 1000);
        }
        return (unsigned long)((unsigned long long)total *
                               std::clamp(opTotalProgress_, 0, 1000) / 1000);
    }
    case PGSMSG_WCD_LEADOUT:
        return total;
    default:
        return 0;
    }
}

void AudioCDProject::updateDeviceOperation()
{
    if (!opDevice_ || !opDevice_->progressStatusChanged())
        return;

    int status, totalTracks, track, trackProgress, totalProgress, bufferFill, writerFill;
    opDevice_->progress(&status, &totalTracks, &track, &trackProgress, &totalProgress,
                        &bufferFill, &writerFill);

    // A new lead-in after data was written starts another pass (e.g. the
    // write after a simulation): start the display over.
    if (status == PGSMSG_WCD_LEADIN && opSeenData_) {
        opSeenData_ = false;
        opProgressStart_ = 0;
        audioCDView_->clearOperationProgress();
    }
    if (status == PGSMSG_WCD_DATA)
        opSeenData_ = true;
    // Reading analyzes the tracks first, then extracts them: estimate each
    // phase on its own.
    if (status != opStatus_ && (status == PGSMSG_RCD_ANALYZING || status == PGSMSG_RCD_EXTRACTING))
        opProgressStart_ = 0;
    if (totalProgress > 0 && opProgressStart_ == 0)
        opProgressStart_ = g_get_monotonic_time();

    opStatus_ = status;
    opTotalTracks_ = totalTracks;
    opTrack_ = track;
    opTrackProgress_ = trackProgress;
    opTotalProgress_ = totalProgress;
    opBufferFill_ = bufferFill;
    opWriterFill_ = writerFill;

    if (opAction_ == CdDevice::A_RECORD && status >= PGSMSG_WCD_LEADIN &&
        status <= PGSMSG_WCD_LEADOUT)
        audioCDView_->setOperationProgress(operationSample());

    if (opAction_ == CdDevice::A_READ && status == PGSMSG_RCD_EXTRACTING)
        previewScan(false);

    showDeviceOperationStatus();
}

void AudioCDProject::showDeviceOperationStatus()
{
    if (!opDevice_)
        return;

    if (opAbortRequested_) {
        statusMessage("%s", _("Aborting..."));
        return;
    }

    const char *verb = opSimulate_ ? _("Simulating") : _("Writing");
    std::string s;
    char buf[128];

    switch (opStatus_) {
    case PGSMSG_RCD_ANALYZING:
        snprintf(buf, sizeof(buf), _("Analyzing track %d of %d"), opTrack_, opTotalTracks_);
        s = buf;
        break;
    case PGSMSG_RCD_EXTRACTING:
        snprintf(buf, sizeof(buf), _("Reading track %d of %d"), opTrack_, opTotalTracks_);
        s = buf;
        break;
    case PGSMSG_WCD_LEADIN:
        snprintf(buf, sizeof(buf), _("%s lead-in..."), verb);
        s = buf;
        break;
    case PGSMSG_WCD_DATA:
        snprintf(buf, sizeof(buf), _("%s track %d of %d"), verb, opTrack_, opTotalTracks_);
        s = buf;
        break;
    case PGSMSG_WCD_LEADOUT:
        snprintf(buf, sizeof(buf), _("%s lead-out..."), verb);
        s = buf;
        break;
    default:
        if (opAction_ == CdDevice::A_READ && !opDevice_->busy()) {
            s = _("Reading table of contents from ");
            s += opDevice_->vendor() + " " + opDevice_->product();
            s += "...";
            break;
        }
        if (opPendingWrite_) {
            s = _("Starting simulation on ");
            s += opDevice_->vendor() + " " + opDevice_->product();
            s += _(" (recording follows)...");
            break;
        }
        s = _("Starting cdrdao on ");
        s += opDevice_->vendor() + " " + opDevice_->product();
        s += "...";
        break;
    }

    gint64 now = g_get_monotonic_time();

    if (opStatus_ >= PGSMSG_RCD_ANALYZING && opStatus_ <= PGSMSG_WCD_LEADOUT) {
        snprintf(buf, sizeof(buf), " — %d%%", std::clamp(opTotalProgress_, 0, 1000) / 10);
        s += buf;
    }

    s += _("  ·  elapsed ") + formatDuration(now - opStartTime_);

    // Same estimate as the old progress dialog, once there is enough data.
    if (opProgressStart_ && opTotalProgress_ > 10 && opTotalProgress_ < 1000) {
        double elapsed = double(now - opProgressStart_);
        double total = elapsed * 1000.0 / opTotalProgress_;
        s += _("  ·  remaining ") + formatDuration((gint64)(total - elapsed));
    }

    if (opStatus_ == PGSMSG_WCD_DATA) {
        snprintf(buf, sizeof(buf), _("  ·  buffers %d%% / %d%%"), opBufferFill_, opWriterFill_);
        s += buf;
    }

    statusMessage("%s", s.c_str());
}

void AudioCDProject::abortDeviceOperation()
{
    if (!opDevice_ || opAbortRequested_)
        return;

    Glib::ustring title;
    switch (opAction_) {
    case CdDevice::A_RECORD:
        title = opSimulate_ ? _("Abort simulation?") : _("Abort recording?");
        break;
    case CdDevice::A_READ:
        title = _("Abort reading?");
        break;
    case CdDevice::A_DUPLICATE:
        title = _("Abort duplication?");
        break;
    default:
        return;
    }

    std::vector<Glib::ustring> lines;
    if (opAction_ != CdDevice::A_READ && !opSimulate_)
        lines.push_back(_("The disc being written will probably be unusable."));

    auto ask = Ask2Box::create(*this, title, 1, lines);
    ask->dialogDone.connect([this](int result) {
        if (result != 0 || !opDevice_ || opAbortRequested_)
            return;
        opAbortRequested_ = true;
        abortButton_->set_sensitive(false);
        showDeviceOperationStatus();
        switch (opAction_) {
        case CdDevice::A_RECORD:
            opDevice_->abortDaoRecording();
            break;
        case CdDevice::A_READ:
            opDevice_->abortDaoReading();
            break;
        case CdDevice::A_DUPLICATE:
            opDevice_->abortDaoDuplication();
            break;
        default:
            break;
        }
    });
    ask->choose();
}

void AudioCDProject::endDeviceOperation(CdDevice *device)
{
    if (device != opDevice_)
        return;

    // Pick up the last progress message.
    updateDeviceOperation();

    int exitStatus = device->exitStatus();

    // Simulate then write: go on with the write, still as the same
    // operation (the connections stay in place).
    bool writeFailed = false;
    if (opPendingWrite_) {
        if (exitStatus == 0 && !opAbortRequested_) {
            if (startPendingWrite(device))
                return;
            writeFailed = true;
        }
        opPendingWrite_.reset();
    }

    std::string elapsed = formatDuration(g_get_monotonic_time() - opStartTime_);
    log_message(0, "Disc operation on %s ended, exit status %d, after %s", device->dev().c_str(),
                exitStatus, elapsed.c_str());

    const bool reading = opAction_ == CdDevice::A_READ;
    const char *what = reading ? _("Reading") : opSimulate_ ? _("Simulation") : _("Recording");

    Glib::ustring msg;
    bool failed = false;
    if (writeFailed) {
        msg = _("Simulation finished successfully, but recording could not be started.");
        failed = true;
    } else if (exitStatus == 0) {
        msg = Glib::ustring::compose(_("%1 finished successfully in %2."), what, elapsed);
        if (opAction_ == CdDevice::A_RECORD)
            audioCDView_->setOperationProgress(tocEdit_->toc()->length().samples());
        if (reading)
            previewScan(true);
    } else if (exitStatus == 255) {
        msg = _("Cannot execute cdrdao. Please check your PATH.");
        failed = true;
    } else if (opAbortRequested_) {
        msg = Glib::ustring::compose(_("%1 aborted."), what);
    } else {
        msg = Glib::ustring::compose(_("%1 failed. See the console output for details."), what);
        failed = true;
    }

    std::string tocFile = opTocFile_;
    finishDeviceOperation(msg, failed);

    // Replace the fast TOC by the one cdrdao wrote (pre-gaps, indexes,
    // ISRC codes, CD-TEXT), keeping the waveform when it lines up. The
    // project must be editable again for this.
    if (reading && exitStatus == 0) {
        loadNewToc(tocFile, true, true);
        statusMessage("%s", msg.c_str());
    }
}

// Ends the running operation (whether or not a cdrdao process was started)
// and gives the project back to the user.
void AudioCDProject::finishDeviceOperation(const Glib::ustring &msg, bool failed)
{
    opFinishedConn_.disconnect();
    opTimerConn_.disconnect();

    opDevice_ = nullptr;
    opAction_ = CdDevice::A_NONE;
    opPendingWrite_.reset();
    opPreviewFile_.clear();
    opTocFile_.clear();

    abortButton_->set_visible(false);
    statusbar_->set_tooltip_text("");
    audioCDView_->setOperationMode(false);
    tocEdit_->unblockEdit();
    setOperationActionsEnabled(true);
    statusMessage("%s", msg.c_str());

    guiUpdate(UPD_PLAY_STATUS | UPD_EDITABLE_STATE);

    if (failed)
        ErrorBox::message(*this, msg);
}

void AudioCDProject::startReadOperation(CdDevice *device, const std::string &dataFile,
                                        int correction, int subChanMode,
                                        bool continueOnErrors)
{
    if (!device || opDevice_)
        return;

    FastTocRead *task;
    try {
        task = new FastTocRead(device);
    } catch (std::exception &e) {
        log_message(-2, "Cannot read the TOC of %s: %s", device->dev().c_str(), e.what());
        ErrorBox::message(*this, _("Cannot read the table of contents of the CD."));
        return;
    }

    opReadDataFile_ = dataFile;
    opReadCorrection_ = correction;
    opReadSubChanMode_ = subChanMode;
    opReadContinueOnErrors_ = continueOnErrors;

    // Lock the project right away: the fast TOC read comes first, then the
    // cdrdao process (see readTocDone()).
    beginDeviceOperation(device, CdDevice::A_READ);

    if (!deviceTasks_)
        deviceTasks_ = std::make_unique<TaskManager>(1);
    task->signalDone.connect([this, task](Toc *toc) {
        // The task manager is done with the task once this returns.
        Glib::signal_idle().connect_once([task]() { delete task; });
        readTocDone(toc);
    });
    deviceTasks_->addJob(task);
}

void AudioCDProject::readTocDone(Toc *toc)
{
    if (!opDevice_ || opAction_ != CdDevice::A_READ) {
        delete toc;
        return;
    }
    if (opAbortRequested_) {
        delete toc;
        finishDeviceOperation(_("Reading aborted."), false);
        return;
    }
    if (!toc) {
        finishDeviceOperation(_("Cannot read the table of contents of the CD."), true);
        return;
    }

    // Show the layout of the disc (tracks, total length) with no samples
    // yet. Replacing the TOC resets the edit block, so take it again.
    tocEdit_->toc(toc, "", true);
    tocEdit_->blockEdit();
    audioCDView_->fullView();
    guiUpdate(UPD_ALL);

    // The samples are previewed from the data file as cdrdao writes it,
    // where sample N of the file is sample N of the disc. That holds for an
    // audio-only disc, not when data tracks are interleaved.
    bool audioOnly = true;
    TrackIterator itr(toc);
    for (const Track *t = itr.first(); t; t = itr.next())
        if (t->type() != TrackData::AUDIO)
            audioOnly = false;
    opPreviewFile_ = audioOnly ? opReadDataFile_ : std::string();
    opPreviewScanned_ = 0;
    opPreviewLast_ = 0;

    std::string tocFile;
    tempFileManager.getTempFile(tocFile, "gcdmaster_temporary", "toc");
    std::error_code ec;
    std::filesystem::remove(tocFile, ec);
    std::filesystem::remove(opReadDataFile_, ec);

    if (opDevice_->extractDao(tocFile, opReadDataFile_, opReadCorrection_, opReadSubChanMode_,
                              opReadContinueOnErrors_) != 0) {
        finishDeviceOperation(_("Cannot start reading."), true);
        return;
    }

    opTocFile_ = tocFile;
    log_message(0, "Disc operation continued on %s: %s", opDevice_->dev().c_str(),
                opDevice_->commandLine().c_str());
    statusbar_->set_tooltip_text(opDevice_->commandLine());
    showDeviceOperationStatus();
}

// Updates the waveform with the samples cdrdao has written to the data file
// since the last call. Throttled, unless 'final'.
void AudioCDProject::previewScan(bool final)
{
    if (opPreviewFile_.empty())
        return;

    gint64 now = g_get_monotonic_time();
    if (!final && now - opPreviewLast_ < G_USEC_PER_SEC / 4)
        return;

    std::error_code ec;
    auto size = std::filesystem::file_size(opPreviewFile_, ec);
    if (ec)
        return;

    unsigned long total = tocEdit_->toc()->length().samples();
    unsigned long avail = std::min<unsigned long>(size / sizeof(Sample), total);
    if (avail <= opPreviewScanned_)
        return;
    // Wait for at least half a second of new audio.
    if (!final && avail - opPreviewScanned_ < 75 * 588 / 2)
        return;

    // A TOC over the part of the data file written so far, read the way
    // cdrdao's own TOC will read it.
    Toc preview;
    Track track(TrackData::AUDIO, TrackData::SUBCHAN_NONE);
    track.append(SubTrack(SubTrack::DATA, TrackData(opPreviewFile_, 0L, 0UL, avail)));
    preview.append(&track);

    int ret = tocEdit_->sampleManager()->scanFrom(&preview, opPreviewScanned_, avail - 1);
    if (ret != 0) {
        log_message(-1, "Cannot preview \"%s\" (%d), giving up on the preview.",
                    opPreviewFile_.c_str(), ret);
        opPreviewFile_.clear();
        return;
    }

    opPreviewScanned_ = avail;
    opPreviewLast_ = now;
    audioCDView_->update(UPD_SAMPLES);
}

void AudioCDProject::playStart()
{
    if (playStatus_ == PLAYING || audioCDView_ == nullptr || audioCDView_->tocEditView() == nullptr)
        return;

    TocEditView *view = audioCDView_->tocEditView();
    unsigned long viewStart, viewEnd;
    view->sampleView(&viewStart, &viewEnd);
    if (viewEnd < viewStart)
        return;

    // Resume from the audio marker when it sits in the visible view. Otherwise
    // park it on the left edge and start there.
    unsigned long marker = 0;
    bool inView = audioCDView_->getAudioMarker(&marker) && marker >= viewStart && marker <= viewEnd;

    if (playStatus_ == PAUSED && inView && playbackSampleValid_ && marker == playbackSample_) {
        playStatus_ = PLAYING;
        guiUpdate(UPD_PLAY_STATUS);
        Glib::signal_idle().connect(sigc::mem_fun(*this, &AudioCDProject::playCallback));
        return;
    }

    unsigned long start = inView ? marker : viewStart;
    audioCDView_->setAudioMarker(start);
    playbackSample_ = start;
    playbackSampleValid_ = true;

    if (playStatus_ == PAUSED) {
        // The playhead was moved, or scrolled out of view. Drop the paused
        // device buffer and seek the reader that's already open.
        soundInterface_->end();
        bool started = soundInterface_->start() == 0;
        if (!started || tocReader.seekSample(start) != 0) {
            if (started)
                soundInterface_->end();
            tocReader.init(NULL);
            playStatus_ = STOPPED;
            playbackSampleValid_ = false;
            tocEdit_->unblockEdit();
            guiUpdate(UPD_PLAY_STATUS | UPD_EDITABLE_STATE);
            return;
        }

        playLength_ = viewEnd - start + 1;
        playPosition_ = start;
        playAbort_ = false;
        playStatus_ = PLAYING;
        guiUpdate(UPD_PLAY_STATUS);
        Glib::signal_idle().connect(sigc::mem_fun(*this, &AudioCDProject::playCallback));
        return;
    }

    playStart(start, viewEnd);
}

void AudioCDProject::playStart(unsigned long start, unsigned long end)
{
    unsigned long level = 0;

    if (!soundInterface_ || playStatus_ == PLAYING)
        return;

    if (tocEdit_->lengthSample() == 0) {
        guiUpdate(UPD_PLAY_STATUS);
        return;
    }

    if (soundInterface_->start() != 0) {
        statusMessage(_("WARNING: Cannot open sound device"));
        guiUpdate(UPD_PLAY_STATUS);
        return;
    }

    tocReader.init(tocEdit_->toc());
    if (tocReader.openData() != 0) {
        tocReader.init(NULL);
        soundInterface_->end();
        guiUpdate(UPD_PLAY_STATUS);
        return;
    }

    if (tocReader.seekSample(start) != 0) {
        tocReader.init(NULL);
        soundInterface_->end();
        guiUpdate(UPD_PLAY_STATUS);
        return;
    }

    playLength_ = end - start + 1;
    playPosition_ = start;
    playStatus_ = PLAYING;
    playAbort_ = false;

    level |= UPD_PLAY_STATUS;

    // FIXME: Selection / Zooming does not depend
    //        on the Child, but the View.
    //        we should have different blocks!
    tocEdit_->blockEdit();

    guiUpdate(level);

    Glib::signal_idle().connect(sigc::mem_fun(*this, &AudioCDProject::playCallback));
}

void AudioCDProject::playPause()
{
    if (playStatus_ == PAUSED) {
        playStart();
    } else if (playStatus_ == PLAYING) {
        playStatus_ = PAUSED;
        guiUpdate(UPD_PLAY_STATUS);
    }
}

void AudioCDProject::playStop()
{
    if (playStatus() == PAUSED) {
        soundInterface_->end();
        tocReader.init(NULL);
        playStatus_ = STOPPED;
        tocEdit_->unblockEdit();
        playStatus_ = STOPPED;
        guiUpdate(UPD_PLAY_STATUS | UPD_EDITABLE_STATE);
    } else {
        playAbort_ = true;
    }
}

bool AudioCDProject::playCallback()
{
    unsigned long level = 0;

    long len = playLength_ > playBurst_ ? playBurst_ : playLength_;

    if (playStatus_ == PAUSED) {
        level |= UPD_PLAY_STATUS;
        guiUpdate(level);
        return false; // remove idle handler
    }

    if (tocReader.readSamples(playBuffer_, len) != len ||
        soundInterface_->play(playBuffer_, len) != 0) {
        soundInterface_->end();
        tocReader.init(NULL);
        playStatus_ = STOPPED;
        level |= UPD_PLAY_STATUS;
        tocEdit_->unblockEdit();
        guiUpdate(level);
        return false; // remove idle handler
    }

    playLength_ -= len;
    playPosition_ += len;

    unsigned long delay = soundInterface_->getDelay();

    if (delay <= playPosition_) {
        unsigned long shown = playPosition_ - delay;
        // The delay estimate sits behind the reader. Don't walk the playhead
        // backwards over the position we just started from.
        if (!playbackSampleValid_ || shown > playbackSample_) {
            playbackSample_ = shown;
            playbackSampleValid_ = true;
            if (audioCDView_)
                audioCDView_->setAudioMarker(shown);
        }
        level |= UPD_PLAY_STATUS;
    }

    if (len == 0 || playAbort_) {
        // The range is used up. Park the playhead just past the end so the
        // next play sees it outside the view and starts at the left edge.
        // A user stop keeps the audible position and will resume there.
        if (len == 0 && !playAbort_ && audioCDView_) {
            playbackSample_ = playPosition_;
            playbackSampleValid_ = true;
            audioCDView_->setAudioMarker(playPosition_);
        }
        soundInterface_->end();
        tocReader.init(NULL);
        playStatus_ = STOPPED;
        level |= UPD_PLAY_STATUS | UPD_EDITABLE_STATE;
        tocEdit_->unblockEdit();
        guiUpdate(level);
        return false; // remove idle handler
    } else {
        guiUpdate(level);
        return true; // keep idle handler
    }
}

unsigned long AudioCDProject::playPosition()
{
    return playPosition_;
}

unsigned long AudioCDProject::getDelay()
{
    return soundInterface_->getDelay();
}

void AudioCDProject::on_play_clicked()
{
    playStart();
}

void AudioCDProject::on_stop_clicked()
{
    playStop();
}

void AudioCDProject::on_pause_clicked()
{
    playPause();
}

void AudioCDProject::on_zoom_in_clicked()
{
    audioCDView_->zoomx2();
}

void AudioCDProject::on_zoom_out_clicked()
{
    audioCDView_->zoomOut();
}

void AudioCDProject::on_zoom_fit_clicked()
{
    audioCDView_->fullView();
}

void AudioCDProject::on_cancel_clicked()
{
    signalCancelClicked();
}

bool AudioCDProject::appendTrack(const char *file)
{
    auto type = Util::fileExtension(file);

    switch (type) {

    case Util::FileExtension::M3U: {
        std::list<std::string> list;
        if (parseM3u(file, list)) {
            std::list<std::string>::iterator i = list.begin();
            for (; i != list.end(); i++) {
                tocEdit_->queueAppendTrack((*i).c_str());
            }
        } else {
            Glib::ustring msg = "Could not read M3U file \"";
            msg += file;
            msg += "\"";
            errorDialog(msg);
            return false;
        }
        break;
    }

    default:
        tocEdit_->queueAppendTrack(file);
    }

    return true;
}

bool AudioCDProject::appendTracks(std::list<std::string> &files)
{
    std::list<std::string>::iterator i = files.begin();
    for (; i != files.end(); i++) {
        tocEdit_->queueAppendTrack((*i).c_str());
    }
    return true;
}

bool AudioCDProject::appendFiles(std::list<std::string> &files)
{
    std::list<std::string>::iterator i = files.begin();
    for (; i != files.end(); i++) {
        tocEdit_->queueAppendFile((*i).c_str());
    }
    return true;
}

bool AudioCDProject::insertFiles(std::list<std::string> &files)
{
    unsigned long pos;

    TocEditView *view = audioCDView_->tocEditView();
    if (!view)
        return false;
    if (!view->sampleMarker(&pos))
        pos = 0;

    std::list<std::string>::iterator i = files.end();
    do {
        i--;
        tocEdit_->queueInsertFile((*i).c_str(), pos);
    } while (i != files.begin());

    return true;
}

void AudioCDProject::statusMessage(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    char *s = g_strdup_vprintf(fmt, args);

    statusbar_->set_text(s);

    free(s);

    va_end(args);
}
