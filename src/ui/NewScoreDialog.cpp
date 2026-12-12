// New numbered-score setup without mutating the current document.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "NewScoreDialog.h"
#include "ScorePropertiesPanel.h"
#include "i18n/LanguageManager.h"
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace singlilt
{
NewScoreDialog::NewScoreDialog(QWidget *parent) : QDialog(parent)
{
    setObjectName("newScoreDialog");
    setWindowTitle(trText("ui.editor.new"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(14);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    properties_ = new ScorePropertiesPanel(ScorePropertiesPanel::Presentation::NewScore);
    properties_->setMinimumWidth(390);
    properties_->setScore(initialScore());
    layout->addWidget(properties_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(trText("ui.editor.create"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setText(trText("ui.button.cancel"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *title = properties_->findChild<QLineEdit *>("editorTitle");
    title->setFocus();
    title->selectAll();
}
Score NewScoreDialog::initialScore()
{
    Score score;
    score.title = trText("ui.editor.untitled").toStdString();
    score.bpm = 120;
    score.editorMinimumBars = 4;
    return score;
}
Score NewScoreDialog::score() const
{
    return properties_->editedScore(initialScore());
}
} // namespace singlilt
