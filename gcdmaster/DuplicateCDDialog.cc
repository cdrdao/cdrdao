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

#include <glibmm/i18n.h>
#include <gtkmm.h>

#include "CdDevice.h"
#include "ConfigManager.h"
#include "DeviceSelector.h"
#include "DuplicateCDDialog.h"
#include "MessageBox.h"
#include "RecordCDSource.h"
#include "RecordCDTarget.h"
#include "guiUpdate.h"
#include "log.h"
#include "xcdrdao.h"

// Entries of the write mode drop-down.
enum { WRITE_MODE_SAO = 0, WRITE_MODE_RAW = 1 };

DuplicateCDDialog *DuplicateCDDialog::create(Gtk::Window &parent)
{
    auto win = new DuplicateCDDialog();
    win->set_transient_for(parent);
    return win;
}

DuplicateCDDialog::DuplicateCDDialog()
{
    set_title(_("On-The-Fly Duplication"));
    set_default_size(800, -1);

    auto *vbox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 10);
    vbox->set_margin(10);
    set_child(*vbox);

    auto *columns = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
    columns->set_homogeneous(true);
    vbox->append(*columns);

    auto heading = [](const Glib::ustring &text) {
        auto *label = Gtk::make_managed<Gtk::Label>();
        label->set_markup("<b>" + Glib::Markup::escape_text(text) + "</b>");
        label->set_halign(Gtk::Align::START);
        return label;
    };

    // Source: any drive that can read a CD.
    {
        auto *col = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 10);
        col->append(*heading(_("Source")));
        sourceSelector_ = Gtk::make_managed<DeviceSelector>(CdDevice::CD_ROM);
        sourceSelector_->set_vexpand(true);
        col->append(*sourceSelector_);
        readOptions_ = Gtk::make_managed<RecordCDSource>(this);
        col->append(*readOptions_);

        fastToc_cb_ = Gtk::make_managed<Gtk::CheckButton>(_("Fast TOC Scanning"));
        fastToc_cb_->set_active(CONFIG_MANAGER->getDuplicateFastToc());
        fastToc_cb_->signal_toggled().connect(
            [this]() { CONFIG_MANAGER->setDuplicateFastToc(fastToc_cb_->get_active()); });
        fastToc_cb_->set_tooltip_text(
            _("Build the TOC of the source disc from its table of contents only, so that "
              "writing starts within seconds. Otherwise the whole disc is first scanned for "
              "pre-gaps and index marks, which takes about as long as reading it. Without "
              "the scan, pauses between tracks are copied as the end of the previous track "
              "and index marks are lost."));
        readOptions_->appendOption(*fastToc_cb_);
        columns->append(*col);
    }

    // Destination: a recorder.
    {
        auto *col = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 10);
        col->append(*heading(_("Destination")));
        target_ = Gtk::make_managed<RecordCDTarget>(this);
        target_->set_vexpand(true);
        col->append(*target_);

        auto *modeBox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
        modeBox->append(*Gtk::make_managed<Gtk::Label>(_("Write mode:")));
        writeMode_ = Gtk::make_managed<Gtk::DropDown>(
            std::vector<Glib::ustring>{_("Disc-At-Once (SAO)"), _("Raw (96-byte sub-channel)")});
        writeMode_->set_selected(WRITE_MODE_SAO);
        writeMode_->set_tooltip_text(
            _("Disc-At-Once lets the recorder generate the sub-channel from the TOC; it "
              "copies pre-gaps, hidden tracks, ISRC and MCN. Raw mode makes cdrdao "
              "generate all sub-channel data itself (generic-mmc-raw driver); use it for "
              "discs the recorder can't reproduce in Disc-At-Once mode, if the recorder "
              "supports raw writing."));
        writeMode_->property_selected().signal_changed().connect(
            sigc::mem_fun(*this, &DuplicateCDDialog::updateStartButton));
        modeBox->append(*writeMode_);
        target_->appendOption(*modeBox);
        columns->append(*col);
    }

    // Both columns get the same height, and the device lists take up the
    // extra space: making the option frames below them equally tall aligns
    // the bottoms of the device lists.
    optionsSizeGroup_ = Gtk::SizeGroup::create(Gtk::SizeGroup::Mode::VERTICAL);
    optionsSizeGroup_->add_widget(*readOptions_);
    optionsSizeGroup_->add_widget(*target_->optionsFrame());

    // Bottom row: simulate/burn, Start, Cancel.
    auto *bottom = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
    {
        auto *modes = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
        simulate_cb_ = Gtk::make_managed<Gtk::CheckButton>(_("Simulate"));
        burn_cb_ = Gtk::make_managed<Gtk::CheckButton>(_("Burn"));
        burn_cb_->set_group(*simulate_cb_);
        burn_cb_->set_active(true);
        modes->append(*simulate_cb_);
        modes->append(*burn_cb_);
        modes->set_hexpand(true);
        bottom->append(*modes);

        auto *bbox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
        bbox->set_homogeneous(true);
        bbox->set_halign(Gtk::Align::CENTER);
        bbox->set_hexpand(true);

        startButton_ = Gtk::make_managed<Gtk::Button>();
        auto *startBox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
        auto *pixmap = Gtk::make_managed<Gtk::Image>();
        pixmap->set_from_resource("/org/gnome/gcdmaster/gcdmaster-copy");
        pixmap->set_pixel_size(48);
        startBox->append(*pixmap);
        startBox->append(*Gtk::make_managed<Gtk::Label>(_("Start")));
        startButton_->set_child(*startBox);
        startButton_->signal_clicked().connect(
            sigc::mem_fun(*this, &DuplicateCDDialog::startAction));
        bbox->append(*startButton_);

        auto *cancelBut = Gtk::make_managed<Gtk::Button>(_("_Cancel"), true);
        cancelBut->signal_clicked().connect(sigc::mem_fun(*this, &DuplicateCDDialog::stop));
        bbox->append(*cancelBut);
        bottom->append(*bbox);
    }
    vbox->append(*bottom);

    // Why Start is disabled.
    hint_ = Gtk::make_managed<Gtk::Label>();
    hint_->set_halign(Gtk::Align::START);
    hint_->add_css_class("dim-label");
    vbox->append(*hint_);

    sourceSelector_->signalChanged.connect(
        sigc::mem_fun(*this, &DuplicateCDDialog::updateStartButton));
    target_->deviceSelector()->signalChanged.connect(
        sigc::mem_fun(*this, &DuplicateCDDialog::updateStartButton));
    // A drive becoming busy or idle changes whether it can be used.
    // mem_fun() ties the connection to this dialog's lifetime.
    CdDevice::signalStatusChanged().connect(
        sigc::hide(sigc::mem_fun(*this, &DuplicateCDDialog::updateStartButton)));

    updateStartButton();
}

void DuplicateCDDialog::start()
{
    active_ = true;
    update(UPD_CD_DEVICES);

    // Preselect a drive holding an audio CD as the source, and a different
    // drive as the destination.
    sourceSelector_->selectFirst(&CdDevice::hasAudioDisc);
    CdDevice *source = sourceSelector_->selection();
    target_->deviceSelector()->selectFirst(
        [source](const CdDevice *d) { return d != source; });
    updateStartButton();
    present();
}

void DuplicateCDDialog::stop()
{
    // Hiding may delete this dialog (see GCDMaster::on_action_duplicate_cd),
    // so it must be the last thing done here.
    active_ = false;
    set_visible(false);
}

bool DuplicateCDDialog::on_close_request()
{
    stop();
    return false;
}

void DuplicateCDDialog::update(unsigned long level)
{
    if (!active_)
        return;

    if (level & UPD_CD_DEVICES)
        sourceSelector_->import();
    else if (level & UPD_CD_DEVICE_STATUS)
        sourceSelector_->importStatus();

    target_->update(level);
    updateStartButton();
}

Glib::ustring DuplicateCDDialog::selectionProblem() const
{
    CdDevice *source = sourceSelector_->selection();
    CdDevice *dest = target_->deviceSelector()->selection();

    if (!source || !dest)
        return _("On-the-fly duplication needs two drives: select a source and a recorder.");
    if (source == dest)
        return _("Select two different drives: on-the-fly duplication reads and writes at "
                 "the same time.");
    if (source->busy())
        return Glib::ustring::compose(_("%1 is busy."), source->description());
    if (dest->busy())
        return Glib::ustring::compose(_("%1 is busy."), dest->description());
    if (writeMode_->get_selected() == WRITE_MODE_RAW && !dest->supportsRawWriting())
        return Glib::ustring::compose(
            _("Raw writing needs the generic-mmc driver, %1 uses %2."), dest->description(),
            dest->driver());
    return "";
}

void DuplicateCDDialog::updateStartButton()
{
    auto problem = selectionProblem();
    startButton_->set_sensitive(problem.empty());
    hint_->set_text(problem);
    hint_->set_visible(!problem.empty());
}

void DuplicateCDDialog::startAction()
{
    if (!selectionProblem().empty())
        return;

    CdDevice *source = sourceSelector_->selection();
    auto problem = source->mediumProblem(CdDevice::A_READ);
    if (!problem.empty()) {
        auto ask = Ask2Box::create(*this, problem, 1, {_("Do you want to copy it anyway?")});
        ask->dialogDone.connect([this](int button) {
            if (button == 0)
                checkDestination();
        });
        ask->choose();
        return;
    }
    checkDestination();
}

void DuplicateCDDialog::checkDestination()
{
    // The selection may have changed while a confirmation was up.
    if (!selectionProblem().empty())
        return;

    CdDevice *dest = target_->deviceSelector()->selection();
    auto problem = dest->mediumProblem(CdDevice::A_RECORD);
    if (!problem.empty()) {
        auto ask = Ask2Box::create(*this, problem, 1, {_("Do you want to write anyway?")});
        ask->dialogDone.connect([this](int button) {
            if (button == 0)
                startActionConfirmed();
        });
        ask->choose();
        return;
    }
    startActionConfirmed();
}

void DuplicateCDDialog::startActionConfirmed()
{
    if (!selectionProblem().empty())
        return;

    CdDevice *source = sourceSelector_->selection();
    CdDevice *dest = target_->deviceSelector()->selection();

    CdDevice::DuplicateOptions options;
    options.simulate = simulate_cb_->get_active() ? 1 : 0;
    options.multiSession = target_->getMultisession();
    options.speed = target_->getSpeed();
    options.eject = target_->getEject();
    options.reload = target_->getReload();
    options.buffer = target_->getBuffer();
    options.correction = readOptions_->getCorrection();
    options.subChanReadMode = readOptions_->getSubChanReadMode();
    options.force = readOptions_->getForce();
    options.continueOnErrors = readOptions_->getContinueOnErrors();
    options.raw = writeMode_->get_selected() == WRITE_MODE_RAW;
    options.fastToc = fastToc_cb_->get_active();

    // Attach the progress window to our parent: this dialog is hidden (and
    // deleted) once the process is started.
    Gtk::Window *progressParent = get_transient_for();
    if (!progressParent)
        progressParent = this;

    // Leave this dialog up if the copy could not be started, so that the
    // error alert stays attached to a visible window.
    if (dest->duplicateDao(*progressParent, source, options) != 0) {
        ErrorBox::message(*this, _("Cannot start on-the-fly duplication"));
        return;
    }

    guiUpdate(UPD_CD_DEVICE_STATUS);
    stop();
}
