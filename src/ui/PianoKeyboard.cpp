// Pitch entry and live piano keys.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "PianoKeyboard.h"
#include "i18n/LanguageManager.h"
#include <QPushButton>
#include <QResizeEvent>

namespace singlilt
{
PianoKeyboard::PianoKeyboard(QWidget *parent) : QWidget(parent)
{
    setObjectName("pianoKeyboard");
    setMinimumHeight(100);
    setMaximumHeight(124);
    setFocusPolicy(Qt::StrongFocus);
    for (int octave = -2; octave <= 2; ++octave)
        for (int degree = 1; degree <= 7; ++degree)
        {
            const int index = (octave + 2) * 7 + degree - 1;
            auto makeKey = [this, octave, degree, index](bool black)
            {
                constexpr int offsets[] = {0, 2, 4, 5, 7, 9, 11};
                const int midi = 60 + octave * 12 + offsets[degree - 1] + int(black);
                auto *key = new QPushButton(this);
                key->setObjectName(QString("piano_%1_%2_%3").arg(octave).arg(degree).arg(black ? 1 : 0));
                key->setProperty("pianoBlack", black);
                key->setFocusPolicy(Qt::TabFocus);
                connect(key, &QPushButton::pressed, this,
                        [this, midi]
                        {
                            if (performing_ && played)
                                played(midi, true);
                        });
                connect(key, &QPushButton::released, this,
                        [this, midi]
                        {
                            if (performing_ && played)
                                played(midi, false);
                        });
                connect(key, &QPushButton::clicked, this,
                        [this, octave, degree, black]
                        {
                            if (!performing_ && noteRequested)
                                noteRequested(degree, octave, black ? 1 : 0);
                        });
                keys_.push_back({key, index, midi, black});
            };
            makeKey(false);
            if (degree != 3 && degree != 7)
                makeKey(true);
        }
    for (const auto &key : keys_)
        if (key.black)
            key.button->raise();
    retranslate();
    layoutKeys();
}

void PianoKeyboard::setPerformanceMode(bool enabled)
{
    if (performing_ == enabled)
        return;
    performing_ = enabled;
    retranslate();
    layoutKeys();
}

void PianoKeyboard::highlight(int midi, bool down)
{
    for (const auto &key : keys_)
        if (key.midi == midi)
            key.button->setDown(down);
}

void PianoKeyboard::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    layoutKeys();
}

void PianoKeyboard::layoutKeys()
{
    const int count = performing_ ? 35 : 21;
    const double width = this->width() / double(count);
    for (const auto &key : keys_)
    {
        const int index = key.whiteIndex - (performing_ ? 0 : 7);
        key.button->setVisible(index >= 0 && index < count);
        if (key.black)
            key.button->setGeometry(int((index + .67) * width), 0, int(width * .64), height() * 3 / 5);
        else
            key.button->setGeometry(int(index * width), 0, int(width) + 1, height());
    }
}
void PianoKeyboard::retranslate()
{
    for (const auto &key : keys_)
    {
        const QString registerText = trText(key.whiteIndex < 14   ? "ui.editor.low"
                                            : key.whiteIndex < 21 ? "ui.editor.middle"
                                                                  : "ui.editor.high");
        const QString sharp = key.black ? QStringLiteral("♯") : QString();
        const QString degree = sharp + QString::number(key.whiteIndex % 7 + 1);
        const QString pitch =
            QString("CDEFGAB").mid(key.whiteIndex % 7, 1) + sharp + QString::number(key.whiteIndex / 7 + 2);
        const QString label = performing_ ? pitch : registerText + " " + degree;
        key.button->setText(key.black ? degree : degree + "\n" + (performing_ ? pitch : registerText));
        key.button->setAccessibleName(label);
        key.button->setToolTip(label);
    }
}
} // namespace singlilt
