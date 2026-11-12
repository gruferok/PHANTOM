#pragma once

#include <QAbstractItemView>
#include <QComboBox>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QScreen>
#include <QWidget>

// Geometry helpers for combo boxes whose items come from subscription data.
//
// A profile "name" is whatever the subscription said it was, and a malformed one carries a
// whole pasted config list: one in a real pool is 3795 characters long. That matters because
// QComboBox derives *both* sizeHint() and minimumSizeHint() from its widest item while
// minimumContentsLength is 0, QStackedLayout reports the maximum over all of its pages, and
// QLayout::activate() copies the layout's total minimum onto the window as an explicit
// minimum size. On Windows that minimum is handed to the window manager as
// MINMAXINFO::ptMinTrackSize, which is honoured when maximising and when the user drags an
// edge — but not for the programmatic resize Qt performs when the dialog opens. So a dialog
// holding such a picker looks correct until it is maximised, at which point it is tens of
// thousands of pixels wide and cannot be shrunk again.
//
// Sizing by a character count instead keeps the picker usable and leaves the one absurd entry
// to be clipped by the style.

// Make `combo` size itself from `chars` characters rather than from its widest item.
inline void ConstrainComboToContentsLength(QComboBox* combo, int chars = 32) {
    if (combo == nullptr) return;
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(chars);
}

// Widen the drop-down list so its entries are readable, without letting one long entry make a
// popup wider than the screen. Only the first `scanLimit` items are measured: a pool holds
// six figures of them, and measuring every string costs more than the extra precision is
// worth.
inline void AdjustComboPopupWidth(QComboBox* comboBox, int scanLimit = 500) {
    if (comboBox == nullptr || comboBox->view() == nullptr) return;

    const QFontMetrics fontMetrics(comboBox->font());
    const int count = qMin(comboBox->count(), scanLimit);
    int maxWidth = 0;
    for (int i = 0; i < count; ++i) {
        maxWidth = qMax(maxWidth, fontMetrics.horizontalAdvance(comboBox->itemText(i)));
    }
    maxWidth += 30;

    int cap = 800;
    if (const QScreen* screen = QGuiApplication::primaryScreen()) {
        cap = screen->availableGeometry().width() / 2;
    }
    comboBox->view()->setMinimumWidth(qMin(maxWidth, cap));
}

// Keep a top-level widget askable for less room than the display can show. Call it once the
// contents are built: it pins the value explicitly, which is also what stops QLayout::activate
// from replacing it with the layout's own total minimum on every later relayout.
inline void ClampWindowMinimumToScreen(QWidget* window, const QSize& margin = QSize(64, 64)) {
    if (window == nullptr) return;
    const QScreen* screen = window->screen() ? window->screen() : QGuiApplication::primaryScreen();
    if (screen == nullptr) return;
    const QSize room = screen->availableGeometry().size() - margin;
    const QSize wanted = window->minimumSizeHint().boundedTo(room);
    window->setMinimumSize(qMax(wanted.width(), 320), qMax(wanted.height(), 240));
}
