// Reusable score metadata and meter fields.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "ScorePropertiesPanel.h"
#include "i18n/LanguageManager.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace singlilt
{
ScorePropertiesPanel::ScorePropertiesPanel(Presentation presentation, QWidget *parent)
    : QWidget(parent), presentation_(presentation)
{
    const bool dialog = presentation == Presentation::NewScore;
    setObjectName("scorePropertiesPanel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(dialog ? QMargins(0, 0, 0, 0) : QMargins(16, 16, 16, 16));
    layout->setSpacing(dialog ? 10 : 14);
    if (!dialog)
    {
        auto *heading = new QLabel(trText("ui.editor.properties"));
        heading->setObjectName("editorHeading");
        heading->setProperty("_ui_text", QByteArray("ui.editor.properties"));
        layout->addWidget(heading);
    }
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(dialog ? QFormLayout::WrapLongRows : QFormLayout::WrapAllRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setSpacing(10);
    auto field = [this](QFormLayout *form, const char *key, const char *name)
    {
        auto *edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setMaxLength(512);
        edit->setAccessibleName(trText(key));
        edit->setProperty("_ui_accessibleName", QByteArray(key));
        form->addRow(trText(key), edit);
        form->labelForField(edit)->setProperty("_ui_text", QByteArray(key));
        connect(edit, &QLineEdit::editingFinished, this,
                [this]
                {
                    if (!loading_ && edited)
                        edited();
                });
        return edit;
    };
    title_ = field(form, "ui.editor.title", "editorTitle");
    if (!dialog)
        subtitle_ = field(form, "ui.editor.subtitle", "editorSubtitle");
    key_ = new QComboBox;
    key_->setObjectName("editorKey");
    for (int i = 0; i < 12; ++i)
    {
        const auto key = QString("ui.key.%1").arg(i).toUtf8();
        key_->addItem(trText(key.constData()), i);
        key_->setItemData(i, key, Qt::UserRole + 1);
    }
    form->addRow(trText("ui.option.key"), key_);
    form->labelForField(key_)->setProperty("_ui_text", QByteArray("ui.option.key"));
    auto *meter = new QWidget;
    auto *row = new QHBoxLayout(meter);
    row->setContentsMargins(0, 0, 0, 0);
    beats_ = new QSpinBox;
    beats_->setObjectName("editorBeats");
    beats_->setRange(1, MaximumBeatsPerBar);
    beatUnit_ = new QComboBox;
    beatUnit_->setObjectName("editorBeatUnit");
    for (int unit = 1; unit <= MaximumBeatUnit; unit *= 2)
        beatUnit_->addItem(QString::number(unit), unit);
    row->addWidget(beats_);
    row->addWidget(new QLabel("/"));
    row->addWidget(beatUnit_);
    form->addRow(trText("ui.option.meter"), meter);
    form->labelForField(meter)->setProperty("_ui_text", QByteArray("ui.option.meter"));
    tempo_ = new QDoubleSpinBox;
    tempo_->setObjectName("editorTempo");
    tempo_->setRange(MinimumScoreBpm, MaximumScoreBpm);
    tempo_->setDecimals(1);
    form->addRow(trText("ui.option.tempo"), tempo_);
    form->labelForField(tempo_)->setProperty("_ui_text", QByteArray("ui.option.tempo"));
    layout->addLayout(form);
    if (dialog)
    {
        auto *toggle = new QToolButton;
        toggle->setObjectName("newScoreDetails");
        toggle->setText(trText("ui.editor.optional_metadata"));
        toggle->setCheckable(true);
        toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        toggle->setArrowType(Qt::RightArrow);
        layout->addWidget(toggle, 0, Qt::AlignLeft);
        auto *details = new QWidget;
        auto *fields = new QFormLayout(details);
        fields->setContentsMargins(0, 0, 0, 0);
        fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        subtitle_ = field(fields, "ui.editor.subtitle", "editorSubtitle");
        lyricist_ = field(fields, "ui.editor.lyricist", "editorLyricist");
        composer_ = field(fields, "ui.editor.composer", "editorComposer");
        layout->addWidget(details);
        details->hide();
        connect(toggle, &QToolButton::toggled, this,
                [toggle, details](bool open)
                {
                    toggle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
                    details->setVisible(open);
                });
    }
    else
    {
        lyricist_ = field(form, "ui.editor.lyricist", "editorLyricist");
        composer_ = field(form, "ui.editor.composer", "editorComposer");
        auto *hint = new QLabel(trText("ui.editor.properties_hint"));
        hint->setWordWrap(true);
        hint->setProperty("_ui_text", QByteArray("ui.editor.properties_hint"));
        layout->addWidget(hint);
        layout->addStretch();
    }
    auto changed = [this]
    {
        if (!loading_ && edited)
            edited();
    };
    connect(key_, &QComboBox::currentIndexChanged, this, changed);
    connect(beatUnit_, &QComboBox::currentIndexChanged, this, changed);
    connect(beats_, &QSpinBox::editingFinished, this, changed);
    connect(tempo_, &QDoubleSpinBox::editingFinished, this, changed);
    setScore(Score{});
}

void ScorePropertiesPanel::setScore(const Score &score)
{
    loading_ = true;
    title_->setText(QString::fromStdString(score.title));
    subtitle_->setText(QString::fromStdString(score.subtitle));
    lyricist_->setText(QString::fromStdString(score.lyricist));
    composer_->setText(QString::fromStdString(score.composer));
    key_->setCurrentIndex(key_->findData(score.tonic));
    beats_->setValue(score.beatsPerBar);
    beatUnit_->setCurrentIndex(beatUnit_->findData(score.beatUnit));
    tempo_->setValue(score.bpm);
    loading_ = false;
}

Score ScorePropertiesPanel::editedScore(const Score &base) const
{
    auto score = base;
    score.title = title_->text().trimmed().toStdString();
    if (score.title.empty())
        score.title =
            trText(presentation_ == Presentation::NewScore ? "ui.editor.untitled" : "messages.storage.untitled")
                .toStdString();
    score.subtitle = subtitle_->text().toStdString();
    score.lyricist = lyricist_->text().toStdString();
    score.composer = composer_->text().toStdString();
    score.tonic = key_->currentData().toInt();
    score.beatsPerBar = beats_->value();
    score.beatUnit = beatUnit_->currentData().toInt();
    score.bpm = tempo_->value();
    return score;
}
} // namespace singlilt
