/*  cdrdao - write audio CD-Rs in disc-at-once mode
 *
 *  Copyright (C) 1998-2002  Andreas Mueller <andreas@daneb.de>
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

#include <stdio.h>
#include <limits.h>
#include <math.h>
#include <assert.h>
#include <iostream>

#include <gtkmm.h>
#include <glibmm/i18n.h>

#include "TocEdit.h"
#include "SampleDisplay.h"
#include "SampleManager.h"
#include "TrackManager.h"

#include "Toc.h"
#include "util.h"
#include "log.h"

/* XPM data for track marker */
#define TRACK_MARKER_XPM_WIDTH 9
#define TRACK_MARKER_XPM_HEIGHT 12
static const gchar *TRACK_MARKER_XPM_DATA[] = {"9 12 3 1",
                                               "       c None",
                                               "X      c #000000000000",
                                               ".      c #FFFFFFFFFFFF",
                                               "         ",
                                               " XXXXXXX ",
                                               " XXXXXXX ",
                                               " XXXXXXX ",
                                               " XXXXXXX ",
                                               " XXXXXXX ",
                                               " XXXXXXX ",
                                               "  XXXXX  ",
                                               "   XXX   ",
                                               "    X    ",
                                               "    X    ",
                                               "    X    "};

/* XPM data for index marker */
static const gchar *INDEX_MARKER_XPM_DATA[] = {"9 12 3 1",
                                               "       c None",
                                               "X      c #000000000000",
                                               ".      c #FFFFFFFFFFFF",
                                               "         ",
                                               " XXXXXXX ",
                                               " X.....X ",
                                               " X.....X ",
                                               " X.....X ",
                                               " X.....X ",
                                               " X.....X ",
                                               "  X...X  ",
                                               "   X.X   ",
                                               "    X    ",
                                               "    X    ",
                                               "    X    "};

/* XPM data for extend track marker */
static const gchar *TRACK_EXTEND_XPM_DATA[] = {"9 12 3 1",
                                               "       c None",
                                               "X      c #000000000000",
                                               ".      c #FFFFFFFFFFFF",
                                               "......XX.",
                                               ".....XXX.",
                                               "....XXXX.",
                                               "...XXXXX.",
                                               "..XXXXXX.",
                                               ".XXXXXXX.",
                                               "..XXXXXX.",
                                               "...XXXXX.",
                                               "....XXXX.",
                                               ".....XXX.",
                                               "......XX.",
                                               "........."};

/* XPM data for extend track marker */
static const gchar *INDEX_EXTEND_XPM_DATA[] = {"9 12 3 1",
                                               "       c None",
                                               "X      c #000000000000",
                                               ".      c #FFFFFFFFFFFF",
                                               "......XX.",
                                               ".....X.X.",
                                               "....X..X.",
                                               "...X...X.",
                                               "..X....X.",
                                               ".X.....X.",
                                               "..X....X.",
                                               "...X...X.",
                                               "....X..X.",
                                               ".....X.X.",
                                               "......XX.",
                                               "........."};

static Glib::RefPtr<Gdk::Pixbuf> pixbuf_from_xpm(const gchar *xpm_data[])
{
    // Reconstruct the XPM file text.  XPM is a plain-text format:
    //   "/* XPM */\nstatic char *x[] = {\n" + quoted rows + "};\n"
    std::string buf("/* XPM */\nstatic char *xpm[] = {\n");
    // First line is the header ("width height ncolors cpp").
    // Count total lines by parsing ncolors + height from it.
    int w, h, nc, cpp;
    if (std::sscanf(xpm_data[0], "%d %d %d %d", &w, &h, &nc, &cpp) != 4)
        throw std::runtime_error("Bad XPM header");

    int total_lines = 1 + nc + h; // header + color rows + pixel rows
    for (int i = 0; i < total_lines; ++i) {
        buf += '"';
        buf += xpm_data[i];
        buf += '"';
        buf += (i + 1 < total_lines) ? ",\n" : "\n";
    }
    buf += "};\n";

    auto stream = Gio::MemoryInputStream::create();
    stream->add_data(buf.c_str(), buf.size(), nullptr); // no destroy — buf outlives the call
    return Gdk::Pixbuf::create_from_stream(stream);
}

SampleDisplay::SampleDisplay()
{
    signal_resize().connect(sigc::mem_fun(*this, &SampleDisplay::on_resize));

    adjustment_ = Gtk::Adjustment::create(0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    adjustment_->signal_value_changed().connect(sigc::mem_fun(*this, &SampleDisplay::scrollTo));

    // Take keyboard focus when clicked, so that the window-wide Cut/Copy/
    // Paste/Select All actions apply to the samples instead of being
    // forwarded to whichever position entry last had focus.
    set_focusable(true);

    // Setup drawing function
    set_draw_func(sigc::mem_fun(*this, &SampleDisplay::on_draw_callback));

    // Setup event controllers
    click_controller_ = Gtk::GestureClick::create();
    click_controller_->set_button(1);
    click_controller_->signal_pressed().connect(sigc::mem_fun(*this, &SampleDisplay::on_pressed));
    click_controller_->signal_released().connect(sigc::mem_fun(*this, &SampleDisplay::on_released));
    add_controller(click_controller_);

    motion_controller_ = Gtk::EventControllerMotion::create();
    motion_controller_->signal_motion().connect(sigc::mem_fun(*this, &SampleDisplay::on_motion));
    motion_controller_->signal_enter().connect(sigc::mem_fun(*this, &SampleDisplay::on_enter));
    motion_controller_->signal_leave().connect(sigc::mem_fun(*this, &SampleDisplay::on_leave));
    add_controller(motion_controller_);

    trackMarkerPixmap_ = pixbuf_from_xpm(TRACK_MARKER_XPM_DATA);
    indexMarkerPixmap_ = pixbuf_from_xpm(INDEX_MARKER_XPM_DATA);
    trackMarkerSelectedPixmap_ = pixbuf_from_xpm(TRACK_MARKER_XPM_DATA);
    indexMarkerSelectedPixmap_ = pixbuf_from_xpm(INDEX_MARKER_XPM_DATA);
    trackExtendPixmap_ = pixbuf_from_xpm(TRACK_EXTEND_XPM_DATA);
    indexExtendPixmap_ = pixbuf_from_xpm(INDEX_EXTEND_XPM_DATA);

    trackManager_ = new TrackManager(TRACK_MARKER_XPM_WIDTH);
}

void SampleDisplay::setTocEdit(Glib::RefPtr<TocEdit> t)
{
    tocEdit_ = t;

    Toc *toc = tocEdit_->toc();

    markerSet_ = false;
    clearAudioMarker();
    selectionSet_ = false;
    regionSet_ = false;

    minSample_ = 0;

    if (toc->length().samples() > 0) {
        maxSample_ = toc->length().samples() - 1;
    } else {
        maxSample_ = 0;
    }
}

void SampleDisplay::updateToc(unsigned long smin, unsigned long smax)
{
    if (tocEdit_ == NULL)
        return;

    Toc *toc = tocEdit_->toc();

    if (smin <= smax) {
        minSample_ = smin;
        maxSample_ = smax;
    }

    if (toc->length().samples() == 0) {
        minSample_ = maxSample_ = 0;
    } else {
        if (maxSample_ >= toc->length().samples()) {
            // adjust 'maxSample_' to reduced length
            unsigned long len = maxSample_ - minSample_;

            maxSample_ = toc->length().samples() - 1;
            if (maxSample_ > len) {
                minSample_ = maxSample_ - len;
            } else {
                minSample_ = 0;
            }
        }
    }

    setView(minSample_, maxSample_);
}

void SampleDisplay::setView(unsigned long start, unsigned long end)
{
    log_message(0, "setView() <%lu,%lu>)", start, end);
    if (tocEdit_ == NULL)
        return;

    Toc *toc = tocEdit_->toc();

    if (end < start)
        end = start;

    unsigned long len = end - start + 1;

    if (len < 3 && toc != NULL) {
        end = start + 2;

        if (end >= toc->length().samples()) {
            if (toc->length().samples() != 0)
                end = toc->length().samples() - 1;
            else
                end = 0;

            if (end <= 2)
                start = 0;
            else
                start = end - 2;
        }

        len = (end == 0 ? 0 : 3);
    }

    minSample_ = start;
    maxSample_ = end;

    if (toc == NULL) {
        adjustment_->configure(0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    } else {
        adjustment_->configure(minSample_, 0.0, toc->length().samples(), len / 4, len / 1.1, len);
    }

    drawSamples();
    queue_draw();
}

void SampleDisplay::getView(unsigned long *start, unsigned long *end)
{
    *start = minSample_;
    *end = maxSample_;
}

bool SampleDisplay::getSelection(unsigned long *start, unsigned long *end)
{
    if (selectionSet_) {
        *start = selectionStartSample_;
        *end = selectionEndSample_;
        return true;
    }

    return false;
}

int SampleDisplay::getMarker(unsigned long *sample)
{
    if (markerSet_) {
        *sample = markerSample_;
        return 1;
    }

    return 0;
}

void SampleDisplay::setRegion(unsigned long start, unsigned long end)
{
    if (tocEdit_ == NULL)
        return;

    Toc *toc = tocEdit_->toc();

    if (end <= start || end >= toc->length().samples()) {
        regionSet_ = false;
    } else {
        regionStartSample_ = start;
        regionEndSample_ = end;
        regionSet_ = true;
    }

    setView(minSample_, maxSample_);
}

void SampleDisplay::clearRegion()
{
    bool wasSet = regionSet_;
    regionSet_ = false;
    if (wasSet) {
        setView(minSample_, maxSample_);
    }
}

void SampleDisplay::setProgress(unsigned long sample)
{
    if (progressSet_) {
        // Updates arrive many times per second; skip the expensive redraw when the
        // progress line stays in the same pixel column.
        gint oldX = sample2pixel(progressSample_);
        gint newX = sample2pixel(sample);
        if (oldX >= 0 && oldX == newX) {
            progressSample_ = sample;
            return;
        }
    }

    progressSample_ = sample;
    progressSet_ = true;
    drawSamples(); // no-op until the widget is sized
    queue_draw();
}

void SampleDisplay::clearProgress()
{
    if (!progressSet_)
        return;

    progressSet_ = false;
    drawSamples();
    queue_draw();
}

int SampleDisplay::getRegion(unsigned long *start, unsigned long *end)
{
    if (regionSet_) {
        *start = regionStartSample_;
        *end = regionEndSample_;
        return 1;
    }

    return 0;
}

void SampleDisplay::setAudioMarker(unsigned long sample)
{
    if (audioMarkerSet_ && audioMarkerSample_ == sample)
        return;

    audioMarkerSample_ = sample;
    audioMarkerSet_ = true;
    queue_draw();
}

void SampleDisplay::clearAudioMarker()
{
    if (!audioMarkerSet_)
        return;

    audioMarkerSet_ = false;
    queue_draw();
}

bool SampleDisplay::getAudioMarker(unsigned long *sample) const
{
    if (!audioMarkerSet_)
        return false;

    *sample = audioMarkerSample_;
    return true;
}

void SampleDisplay::setPointerLocked(bool locked)
{
    if (pointerLocked_ == locked)
        return;

    pointerLocked_ = locked;
    if (!locked)
        return;

    drag_timeout.disconnect();
    dragMode_ = DRAG_NONE;
    drag_enabled = false;
}

void SampleDisplay::setEditingLocked(bool locked)
{
    editingLocked_ = locked;
}

void SampleDisplay::scrollTo()
{
    unsigned long minSample, maxSample;

    if (tocEdit_ == NULL)
        return;

    Toc *toc = tocEdit_->toc();

    if (adjustment_->get_page_size() == 0.0)
        return;

    minSample = (unsigned long)adjustment_->get_value();
    maxSample = (unsigned long)(adjustment_->get_value() + adjustment_->get_page_size()) - 1;

    if (maxSample >= toc->length().samples()) {
        maxSample = toc->length().samples() - 1;
        if (maxSample <= (unsigned long)(adjustment_->get_page_size() - 1))
            minSample = 0;
        else
            minSample = maxSample - (unsigned long)(adjustment_->get_page_size() - 1);
    }

    setView(minSample, maxSample);
    queue_draw();
}

unsigned long SampleDisplay::pixel2sample(gint x)
{
    if (tocEdit_ == NULL)
        return 0;

    Toc *toc = tocEdit_->toc();
    unsigned long sample;

    if (toc->length().lba() == 0)
        return 0;

    assert(x >= sampleStartX_ && x <= sampleEndX_);

    x -= sampleStartX_;

    double res = maxSample_ - minSample_;
    res /= sampleWidthX_ - 1;

    sample = (unsigned long)(minSample_ + res * x + 0.5);

    unsigned long round = 75 * 588; // 1 second
    unsigned long rest;

    if (res >= 2 * round) {
        if ((rest = sample % round) != 0)
            sample += round - rest;
    } else {
        round = 588; // 1 block
        if (res >= 2 * round) {
            if ((rest = sample % round) != 0)
                sample += round - rest;
        }
    }

    if (sample > maxSample_)
        sample = maxSample_;

    return sample;
}

gint SampleDisplay::sample2pixel(unsigned long sample)
{
    if (sample < minSample_ || sample > maxSample_)
        return -1;

    unsigned long len = maxSample_ - minSample_;
    double val = sample - minSample_;

    val *= sampleWidthX_ - 1;
    val /= len;

    return (gint)(sampleStartX_ + val + 0.5);
}

void SampleDisplay::on_resize(int w, int h)
{
    draw_me_ = (w > 10 && h > 10);
    if (!draw_me_ || (w == width_ && h == height_)) {
        return;
    }
    width_ = w;
    height_ = h;

    auto context = get_pango_context();
    auto fontdesc = context->get_font_description();
    fontdesc.set_family("Monospace");
    context->set_font_description(fontdesc);
    auto metrics = context->get_metrics(fontdesc, context->get_language());

    timeLineHeight_ = ((metrics.get_ascent() + metrics.get_descent()) / Pango::SCALE);
    trackLineHeight_ = ((metrics.get_ascent() + metrics.get_descent()) / Pango::SCALE);

    trackMarkerWidth_ =
        ((metrics.get_approximate_digit_width() / Pango::SCALE) * 5) + TRACK_MARKER_XPM_WIDTH + 2;

    chanHeight_ = (height_ - timeLineHeight_ - trackLineHeight_ - 2) / 2;
    lcenter_ = chanHeight_ / 2 + trackLineHeight_;
    rcenter_ = lcenter_ + timeLineHeight_ + chanHeight_;
    trackLineY_ = trackLineHeight_ - 1;
    timeLineY_ = chanHeight_ + timeLineHeight_ + trackLineHeight_;
    timeTickWidth_ = ((metrics.get_approximate_digit_width() / Pango::SCALE) * 13) + 3;
    sampleStartX_ = 10;
    sampleEndX_ = width_ - 10;
    sampleWidthX_ = sampleEndX_ - sampleStartX_ + 1;

    draw_samples_ = (width_ > 100 && height_ > 100);

    sample_layer_ = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, width_, height_);
    marks_layer_ = Cairo::ImageSurface::create(Cairo::Surface::Format::ARGB32, width_, height_);

    if (draw_samples_) {
        drawSamples();
    }
    queue_draw();
}

void SampleDisplay::on_draw_callback(const Cairo::RefPtr<Cairo::Context> &cr, int w, int h)
{
    // if (drag_enabled && dragMode_ == DRAG_TRACK_MARKER) {
    //     if (dragLastX_ > 0) {
    //         drawTrackMarker(1, dragLastX_, pickedTrackMarker_->trackNr,
    //                         pickedTrackMarker_->indexNr, 0, 0);
    //     }
    // }

    // Draw the samples layer.
    cr->save();
    cr->set_source(sample_layer_, 0, 0);
    cr->paint();
    cr->restore();

    // Next, we draw the transient stuff on the default cr.
    Drawer d(this, cr);

    drawMarks(d);

    if (drag_enabled && dragMode_ == DRAG_SAMPLE_MARKER) {
        d.setColor(1.0, 0.0, 0.0, 0.5);
        d.drawRectangle(selection_drag_x_, 0, selection_drag_w_, h - 1);
    }
    draw_marker(d);
    draw_audio_marker(d);
    draw_progress_line(d);
    draw_cursor(d);
}

void SampleDisplay::on_pressed(int n_press, double x, double y)
{
    gint ix = (gint)x;
    gint iy = (gint)y;

    dragMode_ = DRAG_NONE;

    grab_focus();

    // Playback owns the playhead; don't let a press drag it or start a selection.
    if (pointerLocked_)
        return;

    drag_timeout = Glib::signal_timeout().connect(
        [this]() {
            if (dragMode_ != DRAG_NONE) {
                drag_enabled = true;
            }
            return false;
        },
        100);

    if (ix >= sampleStartX_ && ix <= sampleEndX_) {
        if (iy > trackLineY_) {
            dragMode_ = DRAG_SAMPLE_MARKER;
            dragStart_ = dragEnd_ = ix;
        } else if (editingLocked_) {
            drag_timeout.disconnect();
        } else {
            if ((pickedTrackMarker_ = trackManager_->pick(ix - sampleStartX_ + 4, &dragStopMin_,
                                                          &dragStopMax_)) != NULL) {
                dragMode_ = DRAG_TRACK_MARKER;
                dragStart_ = dragEnd_ = ix;
                dragLastX_ = -1;
                dragStopMin_ += sampleStartX_;
                dragStopMax_ += sampleStartX_;
            } else {
                auto pick = trackManager_->pickRange(ix);
                // A double-click keeps the track selected instead of toggling it off.
                bool toggled = (n_press < 2 && pick && pick->trackNr == selectedTrack_ &&
                                pick->indexNr == selectedIndex_);
                if (toggled)
                    pick = nullptr;
                selectedTrack_ = pick ? pick->trackNr : 0;
                selectedIndex_ = pick ? pick->indexNr : 0;
                trackManager_->select(pick);
                if (pick) {
                    pickedTrackMarker_ = pick;
                }
                trackMarkSelected.emit(selectedTrack_, selectedIndex_);
                if (pick && n_press == 2)
                    trackMarkActivated.emit(selectedTrack_, selectedIndex_);
                queue_draw();
            }
        }
    }
}

void SampleDisplay::on_released(int n_press, double x, double y)
{
    gint ix = (gint)x;

    drag_timeout.disconnect();

    if (pointerLocked_)
        return;

    if (ix < sampleStartX_) {
        ix = sampleStartX_;
    } else if (ix > sampleEndX_) {
        ix = sampleEndX_;
    }

    if (dragMode_ != DRAG_NONE) {
        if (dragMode_ == DRAG_SAMPLE_MARKER) {

            if (!drag_enabled || abs(dragStart_ - ix) <= 3) {
                // Not actually a drag, considered as a click
                selectionSet_ = false;
                selectionCleared.emit();
                markerSet.emit(pixel2sample(dragStart_));
            } else {
                selectionSet_ = true;
                if (ix > dragStart_) {
                    selectionStartSample_ = pixel2sample(dragStart_);
                    selectionEndSample_ = pixel2sample(ix);
                    selectionStart_ = dragStart_;
                    selectionEnd_ = ix;
                } else {
                    selectionEndSample_ = pixel2sample(dragStart_);
                    selectionStartSample_ = pixel2sample(ix);
                    selectionEnd_ = dragStart_;
                    selectionStart_ = ix;
                }
                selectionSet.emit(selectionStartSample_, selectionEndSample_);
            }
        } else if (dragMode_ == DRAG_TRACK_MARKER) {

            if (!drag_enabled || abs(dragStart_ - ix) <= 3) {
                // Not considered a drag.
                trackManager_->select(pickedTrackMarker_);

                // A double-click keeps the mark selected instead of toggling it off.
                if (n_press < 2 && selectedTrack_ == pickedTrackMarker_->trackNr &&
                    selectedIndex_ == pickedTrackMarker_->indexNr) {
                    selectedTrack_ = selectedIndex_ = 0;
                } else {
                    selectedTrack_ = pickedTrackMarker_->trackNr;
                    selectedIndex_ = pickedTrackMarker_->indexNr;
                }
                trackMarkSelected.emit(selectedTrack_, selectedIndex_);
                if (n_press == 2)
                    trackMarkActivated.emit(selectedTrack_, selectedIndex_);
            } else {
                selectedTrack_ = pickedTrackMarker_->trackNr;
                selectedIndex_ = pickedTrackMarker_->indexNr;
                trackMarkMoved.emit(pickedTrackMarker_->track, selectedTrack_, selectedIndex_,
                                    pixel2sample(ix));
            }
            pickedTrackMarker_ = nullptr;
        }
        queue_draw();
        set_cursor(ix);
    }
    dragMode_ = DRAG_NONE;
    drag_enabled = false;
}

void SampleDisplay::on_motion(double x, double)
{
    gint ix = (gint)x;

    if (pointerLocked_) {
        set_cursor(ix);
        return;
    }

    if (drag_enabled && dragMode_ == DRAG_SAMPLE_MARKER) {
        gint dw = 0;
        gint dx = 0;

        if (ix < sampleStartX_)
            ix = sampleStartX_;
        else if (ix > sampleEndX_)
            ix = sampleEndX_;

        if (x > dragStart_) {
            selection_drag_x_ = dragStart_;
            selection_drag_w_ = x - dragStart_ + 1;
        } else {
            selection_drag_w_ = dragStart_ - x + 1;
            selection_drag_x_ = x;
        }
        queue_draw();
    } else if (drag_enabled && dragMode_ == DRAG_TRACK_MARKER) {
        if (ix < dragStopMin_)
            ix = dragStopMin_;

        if (ix > dragStopMax_)
            ix = dragStopMax_;

        dragLastX_ = ix;
        set_cursor(ix);
    } else {
        set_cursor(ix);
    }
}

void SampleDisplay::on_enter(double x, double y)
{
    set_cursor((gint)x);
}

void SampleDisplay::on_leave()
{
    unset_cursor();
}

void SampleDisplay::redraw(gint x, gint y, gint width, gint height)
{
    queue_draw();
}

void SampleDisplay::draw_marker(Drawer &d)
{
    if (markerSet_) {
        markerX_ = sample2pixel(markerSample_);
        if (markerX_ >= 0) {
            d.setColor(markerColor_);
            d.drawLine(markerX_, trackLineY_, markerX_, height_ - 1);
        }
    }
}

void SampleDisplay::draw_audio_marker(Drawer &d)
{
    if (!audioMarkerSet_)
        return;

    gint x = sample2pixel(audioMarkerSample_);
    if (x < 0)
        return;

    // Keep the red edit marker visible when a click parks both on the same sample.
    if (markerSet_ && markerX_ == x && x < sampleEndX_)
        x += 1;

    d.setColor(audioMarkerColor_);
    d.drawLine(x, trackLineY_, x, height_ - 1);
}

void SampleDisplay::draw_progress_line(Drawer &d)
{
    if (!progressSet_ || progressSample_ < minSample_ || progressSample_ > maxSample_)
        return;

    gint x = sample2pixel(progressSample_);
    if (x < 0)
        return;

    d.setColor(progressLineColor_);
    d.drawLine(x, trackLineY_, x, height_ - 1);
}

void SampleDisplay::setMarker(unsigned long sample)
{
    if (markerSet_)
        queue_draw();

    markerSample_ = sample;
    markerSet_ = true;
    queue_draw();
}

void SampleDisplay::clearMarker()
{
    if (markerSet_)
        queue_draw();

    markerSet_ = false;
}

void SampleDisplay::drawMarks(Drawer &d)
{
    Toc *toc = tocEdit_->toc();

    if (!draw_me_)
        return;

    gint halfHeight = chanHeight_ / 2;

    d.setColor(middleLineColor_);
    d.drawLine(sampleStartX_, lcenter_, sampleEndX_, lcenter_);
    d.drawLine(sampleStartX_, rcenter_, sampleEndX_, rcenter_);
    d.setColor(black_);
    d.drawLine(sampleStartX_ - 1, lcenter_ - halfHeight, sampleEndX_ + 1, lcenter_ - halfHeight);
    d.drawLine(sampleStartX_ - 1, lcenter_ + halfHeight, sampleEndX_ + 1, lcenter_ + halfHeight);
    d.drawLine(sampleStartX_ - 1, lcenter_ - halfHeight, sampleStartX_ - 1, lcenter_ + halfHeight);
    d.drawLine(sampleEndX_ + 1, lcenter_ - halfHeight, sampleEndX_ + 1, lcenter_ + halfHeight);

    d.drawLine(sampleStartX_ - 1, rcenter_ - halfHeight, sampleEndX_ + 1, rcenter_ - halfHeight);
    d.drawLine(sampleStartX_ - 1, rcenter_ + halfHeight, sampleEndX_ + 1, rcenter_ + halfHeight);
    d.drawLine(sampleStartX_ - 1, rcenter_ + halfHeight, sampleStartX_ - 1, rcenter_ - halfHeight);
    d.drawLine(sampleEndX_ + 1, rcenter_ + halfHeight, sampleEndX_ + 1, rcenter_ - halfHeight);

    drawTimeLine(d);
    trackManager_->update(toc, minSample_, maxSample_, sampleWidthX_);
    trackManager_->select(selectedTrack_, selectedIndex_);
    drawTrackLine(d);
}

void SampleDisplay::drawSamples()
{
    if (!tocEdit_ || !draw_me_)
        return;

    SampleDrawer d(this);

    Toc *toc = tocEdit_->toc();

    gint halfHeight = chanHeight_ / 2;

    d.setColor(white_);
    d.drawRectangle(0, 0, width_, height_);

    if (progressSet_ && draw_samples_ && progressSample_ >= minSample_) {
        gint progressX =
            (progressSample_ > maxSample_) ? sampleEndX_ : sample2pixel(progressSample_);
        if (progressX >= sampleStartX_) {
            d.setColor(progressBackgroundColor_);
            d.drawRectangle(sampleStartX_, lcenter_ - halfHeight, progressX - sampleStartX_ + 1,
                            chanHeight_);
            d.drawRectangle(sampleStartX_, rcenter_ - halfHeight, progressX - sampleStartX_ + 1,
                            chanHeight_);
        }
    }

    if (!draw_samples_)
        return;

    long res = (maxSample_ - minSample_ + 1) / sampleWidthX_;
    long bres = res / tocEdit_->sampleManager()->blocking();
    gint i;
    double pos;
    long j;
    unsigned long s;
    short lnegsum, lpossum, rnegsum, rpossum;
    gint regionStart = -1;
    gint regionEnd = -1;
    int regionActive = 0;

    if (regionSet_) {
        if (regionStartSample_ <= maxSample_ && regionEndSample_ >= minSample_) {

            if (regionStartSample_ > minSample_)
                regionStart = sample2pixel(regionStartSample_);
            else
                regionStart = sampleStartX_;

            if (regionEndSample_ < maxSample_)
                regionEnd = sample2pixel(regionEndSample_);
            else
                regionEnd = sampleEndX_;
        }

        if (regionStart >= 0 && regionEnd >= regionStart) {
            d.setColor(selectionBackgroundColor_);
            d.drawRectangle(regionStart, lcenter_ - halfHeight, regionEnd - regionStart + 1,
                            chanHeight_);
            d.drawRectangle(regionStart, rcenter_ - halfHeight, regionEnd - regionStart + 1,
                            chanHeight_);
        }
    }

    // Waveform colour for the column/segment starting at 'sample': progress wins over the
    // selection region, which wins over the normal colour. Only touches the drawer on change.
    const Gdk::RGBA *curColor = &sampleColor_;
    d.setColor(*curColor);
    auto applyColor = [&](unsigned long sample) {
        const Gdk::RGBA *want = &sampleColor_;
        if (progressSet_ && sample < progressSample_)
            want = &progressColor_;
        else if (regionActive == 1)
            want = &markerColor_;
        if (want != curColor) {
            curColor = want;
            d.setColor(*curColor);
        }
    };

    if (bres > 0) {
        for (s = minSample_, i = sampleStartX_; s < maxSample_ && i <= sampleEndX_; s += res, i++) {
            lnegsum = lpossum = rnegsum = rpossum = 0;

            if (regionStart != -1 && i >= regionStart && regionActive == 0)
                regionActive = 1;
            else if (regionActive == 1 && i > regionEnd)
                regionActive = 2;
            applyColor(s);

            tocEdit_->sampleManager()->getPeak(s, s + res, &lnegsum, &lpossum, &rnegsum, &rpossum);

            pos = double(lnegsum) * halfHeight;
            pos /= SHRT_MAX;
            if (pos != 0)
                d.drawLine(i, lcenter_, i, lcenter_ - (gint)pos);

            pos = double(lpossum) * halfHeight;
            pos /= SHRT_MAX;
            if (pos != 0)
                d.drawLine(i, lcenter_, i, lcenter_ - (gint)pos);

            pos = double(rnegsum) * halfHeight;
            pos /= SHRT_MAX;
            if (pos != 0)
                d.drawLine(i, rcenter_, i, rcenter_ - (gint)pos);

            pos = double(rpossum) * halfHeight;
            pos /= SHRT_MAX;
            if (pos != 0)
                d.drawLine(i, rcenter_, i, rcenter_ - (gint)pos);
        }
    } else if (maxSample_ > 0 && res >= 1) {

        TocReader reader(toc);

        if (reader.openData() == 0) {
            Sample *sampleBuf = new Sample[tocEdit_->sampleManager()->blocking()];
            double dres = double(maxSample_ - minSample_ + 1) / double(sampleWidthX_);
            double ds;

            for (ds = minSample_, i = sampleStartX_; ds < maxSample_ && i <= sampleEndX_;
                 ds += dres, i++) {

                lnegsum = lpossum = rnegsum = rpossum = 0;

                if (reader.seekSample((long)ds) == 0 && reader.readSamples(sampleBuf, res) == res) {
                    for (j = 0; j < res; j++) {
                        if (sampleBuf[j].left() < lnegsum)
                            lnegsum = sampleBuf[j].left();

                        if (sampleBuf[j].left() > lpossum)
                            lpossum = sampleBuf[j].left();

                        if (sampleBuf[j].right() < rnegsum)
                            rnegsum = sampleBuf[j].right();

                        if (sampleBuf[j].right() > rpossum)
                            rpossum = sampleBuf[j].right();
                    }
                }

                if (regionStart != -1 && i >= regionStart && regionActive == 0)
                    regionActive = 1;
                else if (regionActive == 1 && i > regionEnd)
                    regionActive = 2;
                applyColor((unsigned long)ds);

                pos = double(lnegsum) * halfHeight;
                pos /= SHRT_MAX;
                if (pos != 0)
                    d.drawLine(i, lcenter_, i, lcenter_ - (gint)pos);

                pos = double(lpossum) * halfHeight;
                pos /= SHRT_MAX;
                if (pos != 0)
                    d.drawLine(i, lcenter_, i, lcenter_ - (gint)pos);

                pos = double(rnegsum) * halfHeight;
                pos /= SHRT_MAX;
                if (pos != 0)
                    d.drawLine(i, rcenter_, i, rcenter_ - (gint)pos);

                pos = double(rpossum) * halfHeight;
                pos /= SHRT_MAX;
                if (pos != 0)
                    d.drawLine(i, rcenter_, i, rcenter_ - (gint)pos);
            }

            delete[] sampleBuf;
            reader.closeData();
        }
    } else if (toc != NULL && maxSample_ > minSample_ + 1) {

        TocReader reader(toc);

        if (reader.openData() == 0) {
            long len = maxSample_ - minSample_ + 1;
            Sample *sampleBuf = new Sample[len];

            double pres = double(sampleWidthX_ - 1) / double(len - 1);
            double di;
            gint pos1;
            gint lastPosLeft, lastPosRight;

            if (reader.seekSample(minSample_) == 0 && reader.readSamples(sampleBuf, len) == len) {

                for (j = 1, di = sampleStartX_ + pres; j < len && di < sampleEndX_ + 1;
                     j++, di += pres) {
                    if (regionStart != -1 && regionActive == 0 &&
                        minSample_ + j - 1 >= regionStartSample_ &&
                        minSample_ + j <= regionEndSample_) {
                        regionActive = 1;
                    } else if (regionActive == 1 && minSample_ + j > regionEndSample_) {
                        regionActive = 2;
                    }
                    applyColor(minSample_ + j - 1);

                    pos = sampleBuf[j - 1].left() * halfHeight;
                    pos /= SHRT_MAX;

                    pos1 = sampleBuf[j].left() * halfHeight;
                    pos1 /= SHRT_MAX;
                    lastPosLeft = pos1;

                    if (pos != 0 || pos1 != 0)
                        d.drawLine(long(di - pres), lcenter_ - (gint)pos, long(di),
                                   lcenter_ - pos1);

                    pos = sampleBuf[j - 1].right() * halfHeight;
                    pos /= SHRT_MAX;

                    pos1 = sampleBuf[j].right() * halfHeight;
                    pos1 /= SHRT_MAX;
                    lastPosRight = pos1;

                    if (pos != 0 || pos1 != 0)
                        d.drawLine(long(di - pres), rcenter_ - (gint)pos, long(di),
                                   rcenter_ - pos1);
                }

                if (0 && (gint)di < sampleEndX_) {
                    pos = sampleBuf[len - 1].left() * halfHeight;
                    pos /= SHRT_MAX;
                    if (pos != 0 || lastPosLeft != 0)
                        d.drawLine(long(di), lcenter_ - lastPosLeft, sampleEndX_,
                                   lcenter_ - (gint)pos);

                    pos = sampleBuf[len - 1].right() * halfHeight;
                    pos /= SHRT_MAX;
                    if (pos != 0 || lastPosRight != 0)
                        d.drawLine(long(di), rcenter_ - lastPosRight, sampleEndX_,
                                   rcenter_ - (gint)pos);
                }
            }
            delete[] sampleBuf;
        }
    }
}

void SampleDisplay::draw_cursor(Drawer &d)
{
    if (!hoverMarkerSet_)
        return;

    d.setColor(cursorColor_);
    d.drawLine(cursorX_, trackLineY_, cursorX_, height_ - 1);
}

void SampleDisplay::set_cursor(gint x)
{
    if (x < sampleStartX_ || x > sampleEndX_)
        return;

    bool moved = !hoverMarkerSet_ || cursorX_ != x;
    hoverMarkerSet_ = true;
    cursorX_ = x;
    if (!moved)
        return;

    queue_draw();
    cursorMoved.emit(pixel2sample(x));
}

void SampleDisplay::unset_cursor()
{
    if (!hoverMarkerSet_)
        return;

    hoverMarkerSet_ = false;
    queue_draw();
}

void SampleDisplay::drawTimeTick(Drawer &d, gint x, gint y, unsigned long sample)
{
    char buf[50];

    unsigned long min = sample / (60 * 44100);
    sample %= 60 * 44100;

    unsigned long sec = sample / 44100;
    sample %= 44100;

    unsigned long frame = sample / 588;
    sample %= 588;

    snprintf(buf, sizeof(buf), "%lu:%02lu:%02lu.%03lu", min, sec, frame, sample);

    d.setColor(black_);
    d.drawLine(x, y - timeLineHeight_, x, y);
    d.drawText(buf, x + 3, y - timeLineHeight_);
}

void SampleDisplay::drawTimeLine(Drawer &d)
{
    if (tocEdit_ == NULL)
        return;

    Toc *toc = tocEdit_->toc();

    if (toc->length().lba() == 0)
        return;

    gint sep = timeTickWidth_ + timeTickSep_;
    unsigned long maxNofTicks = (sampleWidthX_ + timeTickSep_) / sep;
    gint x;

    unsigned long len = maxSample_ - minSample_ + 1;
    unsigned long dt;
    unsigned long dtx;
    unsigned long startSample;
    unsigned long s;

    if ((s = len / (60 * 44100)) > 1) {
        dt = 60 * 44100;
    } else if ((s = len / 44100) > 1) {
        dt = 44100;
    } else if ((s = len / 588) > 1) {
        dt = 588;
    } else {
        dt = 1;
        s = len;
    }

    if (s > maxNofTicks) {
        dtx = s / maxNofTicks;
        if (s % maxNofTicks != 0)
            dtx++;
        dtx *= dt;
    } else {
        dtx = dt;
    }

    if (dt > 1) {
        if (minSample_ % dt == 0) {
            startSample = minSample_;
        } else {
            startSample = minSample_ / dt;
            startSample = startSample * dt + dt;
        }
    } else {
        startSample = minSample_;
    }

    for (s = startSample; s < maxSample_; s += dtx) {
        x = sample2pixel(s);

        if (x + timeTickWidth_ <= sampleEndX_)
            drawTimeTick(d, x, timeLineY_, s);
    }
}

// Draws track marker.
// mode: 0: draw on 'surface_'
//       1: draw on window
//       2: redraw region at given position
void SampleDisplay::drawTrackMarker(Drawer &d, gint x, int trackNr, int indexNr, int selected,
                                    int extend)
{
    char buf[20];
    snprintf(buf, sizeof(buf), "%d.%d", trackNr, indexNr);

    Glib::RefPtr<Gdk::Pixbuf> marker;

    if (extend) {
        marker = (indexNr == 1 ? trackExtendPixmap_ : indexExtendPixmap_);
    } else {
        if (selected)
            marker = (indexNr == 1 ? trackMarkerSelectedPixmap_ : indexMarkerSelectedPixmap_);
        else
            marker = (indexNr == 1 ? trackMarkerPixmap_ : indexMarkerPixmap_);
    }

    if (selected)
        d.setColor(markerColor_);
    else
        d.setColor(white_);

    d.drawRectangle(x - 4, trackLineY_ - trackLineHeight_, trackMarkerWidth_, trackLineHeight_);

    d.setColor(black_);
    d.drawPixmap(marker, x - 4, trackLineY_ - TRACK_MARKER_XPM_HEIGHT);
    d.setColor(black_);
    d.drawText(buf, x + TRACK_MARKER_XPM_WIDTH / 2 + 2, trackLineY_ - trackLineHeight_ + 2);
}

void SampleDisplay::drawTrackLine(Drawer &d)
{
    const TrackManager::Entry *run;
    const TrackManager::Entry *selected = NULL;

    for (run = trackManager_->first(); run != NULL; run = trackManager_->next()) {
        if (run->selected != 0 && run->extend == 0) {
            selected = run;
        } else if (run->indexNr != 1 || run->extend != 0) {
            drawTrackMarker(d, sampleStartX_ + run->xpos, run->trackNr, run->indexNr, 0,
                            run->extend);
        }
    }

    for (run = trackManager_->first(); run != NULL; run = trackManager_->next()) {
        if (run->indexNr == 1 && run->selected == 0 && run->extend == 0) {
            drawTrackMarker(d, sampleStartX_ + run->xpos, run->trackNr, run->indexNr, 0,
                            run->extend);
        }
    }

    if (selected != NULL)
        drawTrackMarker(d, sampleStartX_ + selected->xpos, selected->trackNr, selected->indexNr, 1,
                        0);
}

void SampleDisplay::updateTrackMarks()
{
    if (tocEdit_ == NULL)
        return;

    trackManager_->update(tocEdit_->toc(), minSample_, maxSample_, sampleWidthX_);
    trackManager_->select(selectedTrack_, selectedIndex_);

    queue_draw();
}

// ---------------------------------------------------------------
//
//
//  Draw functions.
//

void SampleDisplay::Drawer::setColor(Gdk::RGBA c)
{
    cr_->set_source_rgb(c.get_red(), c.get_green(), c.get_blue());
}

void SampleDisplay::Drawer::setColor(double r, double g, double b, double a)
{
    cr_->set_source_rgba(r, g, b, a);
}

void SampleDisplay::Drawer::drawLine(gint x1, gint y1, gint x2, gint y2)
{
    cr_->set_line_width(1.0);
    cr_->move_to(x1, y1);
    cr_->line_to(x2, y2);
    cr_->stroke();
}

void SampleDisplay::Drawer::drawRectangle(gint x1, gint y1, gint w, gint h)
{
    cr_->rectangle((double)x1, (double)y1, (double)w, (double)h);
    cr_->fill();
}

void SampleDisplay::Drawer::drawPixmap(Glib::RefPtr<Gdk::Pixbuf> pixbuf, gint x, gint y)
{
    cr_->save();
    Gdk::Cairo::set_source_pixbuf(cr_, pixbuf, x, y);
    cr_->paint();
    cr_->restore();
}

void SampleDisplay::Drawer::drawText(const char *text, gint x, gint y)
{
    Pango::FontDescription font;
    font.set_family("Monospace");

    auto layout = sd_->create_pango_layout(text);
    layout->set_font_description(font);
    cr_->move_to(x, y);
    layout->show_in_cairo_context(cr_);
}
