// Local staff-image recognition and candidate application.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "ClassroomDialog.h"
#include "MainWindow.h"
#include "RecognitionPreviewDialog.h"
#include "i18n/LanguageManager.h"
#include <QAction>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <exception>

namespace singlilt
{
void MainWindow::createLocalStaffTaskBanner(QVBoxLayout *layout)
{
    localStaffBanner_ = new QWidget;
    localStaffBanner_->setObjectName("localStaffTaskBanner");
    auto *row = new QHBoxLayout(localStaffBanner_);
    row->setContentsMargins(10, 6, 10, 6);
    localStaffStatus_ = new QLabel;
    localStaffStatus_->setObjectName("localStaffTaskStatus");
    localStaffStatus_->setTextFormat(Qt::PlainText);
    localStaffStatus_->setWordWrap(true);
    row->addWidget(localStaffStatus_, 1);
    localStaffPreviewButton_ = button("ui.local_staff.preview", row);
    localStaffPreviewButton_->setObjectName("localStaffPreview");
    localStaffCancelButton_ = button("ui.cloud.cancel", row);
    localStaffCancelButton_->setObjectName("localStaffCancel");
    localStaffDiscardButton_ = button("ui.cloud.discard", row);
    localStaffDiscardButton_->setObjectName("localStaffDiscard");
    connect(localStaffPreviewButton_, &QPushButton::clicked, this, [this] { previewLocalStaffResult(); });
    connect(localStaffCancelButton_, &QPushButton::clicked, this, [this] { recognition_.staff().cancel(); });
    connect(localStaffDiscardButton_, &QPushButton::clicked, this, [this] { discardLocalStaffResult(); });
    layout->addWidget(localStaffBanner_);
    localStaffBanner_->hide();
}

bool MainWindow::startLocalStaffRecognition(QImage image, QString path, LocalStaffRecognitionOptions options)
{
    if (busy_ || audioLoading_ || notePreviewLoading_ || !recognition_.canStartStaff() || !resolveNoteDraft())
        return false;
    const QString label = path == "clipboard" || QFileInfo(path).fileName().isEmpty()
                              ? trText("ui.local_staff.clipboard")
                              : QFileInfo(path).fileName();
    if (localStaffPreview_)
        localStaffPreview_->close();
    options.inferenceBackend = settings_.inferenceBackend;
    if (!recognition_.startStaff(std::move(image), std::move(path), label, std::move(options)))
        return false;
    previewLocalStaffResult();
    setStatus("ui.local_staff.started");
    return true;
}

void MainWindow::refreshLocalStaffTaskUi()
{
    if (!localStaffBanner_)
        return;
    using State = LocalStaffRecognitionTask::State;
    const auto state = recognition_.staff().state();
    const bool ready = state == State::Ready;
    const bool canApply = !busy_ && !audioLoading_ && !notePreviewLoading_ && !classroom_ &&
                          !recognition_.cloud().isRunning() && !recognition_.audio().isRunning();
    localStaffBanner_->setVisible(state != State::Idle);
    localStaffPreviewButton_->setVisible(ready || recognition_.staff().isRunning());
    localStaffPreviewButton_->setEnabled(!busy_ && !audioLoading_);
    localStaffCancelButton_->setVisible(recognition_.staff().isRunning());
    localStaffCancelButton_->setEnabled(state == State::Running);
    localStaffDiscardButton_->setVisible(ready || state == State::Failed || state == State::Cancelled);
    if (localStaffPreview_)
        localStaffPreview_->setApplyEnabled(canApply && ready);
    if (auto *action = findChild<QAction *>("menuImportStaffImage"))
        action->setEnabled(canApply && !recognition_.staff().isRunning() && !ready);
    const auto &source = recognition_.staff().sourceLabel();
    switch (state)
    {
    case State::Running:
        localStaffStatus_->setText(trText("ui.local_staff.running").arg(source));
        break;
    case State::Cancelling:
        localStaffStatus_->setText(trText("ui.local_staff.cancelling").arg(source));
        break;
    case State::Ready:
        localStaffStatus_->setText(
            trText("ui.local_staff.ready")
                .arg(source)
                .arg(recognition_.staff().result()->project->staffPerformance->notes.size()));
        break;
    case State::Failed:
        localStaffStatus_->setText(
            trText("ui.local_staff.failed").arg(source, localizeMessage(recognition_.staff().errorString())));
        break;
    case State::Cancelled:
        localStaffStatus_->setText(trText("ui.local_staff.cancelled").arg(source));
        break;
    case State::Idle:
        localStaffStatus_->clear();
        break;
    }
    if (localStaffPreview_ && localStaffPreview_->property("rawLocalStaffPreview").toBool() && !ready)
        if (auto *warnings = localStaffPreview_->findChild<QPlainTextEdit *>("previewWarnings"))
            warnings->setPlainText(localStaffStatus_->text());
}

void MainWindow::previewLocalStaffResult()
{
    using State = LocalStaffRecognitionTask::State;
    const bool ready = recognition_.staff().state() == State::Ready;
    if ((!ready && !recognition_.staff().isRunning()) || busy_ || audioLoading_)
        return;
    if (localStaffPreview_)
    {
        localStaffPreview_->show();
        localStaffPreview_->raise();
        localStaffPreview_->activateWindow();
        return;
    }
    auto candidate = recognition_.staffCandidate(trText("ui.local_staff.original_pending"));
    auto *preview = new RecognitionPreviewDialog(std::move(candidate), recognition_.staff().sourceLabel(), this,
                                                 ready ? recognition_.staff().image() : QImage{});
    localStaffPreview_ = preview;
    preview->setObjectName("localStaffRecognitionPreview");
    preview->setProperty("rawLocalStaffPreview", !ready);
    preview->setAttribute(Qt::WA_DeleteOnClose);
    preview->setApplyEnabled(ready && !classroom_ && !recognition_.cloud().isRunning() &&
                             !recognition_.audio().isRunning());
    preview->applyRequested = [this, preview]
    {
        if (localStaffPreview_ == preview)
            applyLocalStaffResult();
    };
    connect(preview, &QDialog::finished, this,
            [this, preview]
            {
                if (localStaffPreview_ == preview)
                    localStaffPreview_ = nullptr;
            });
    preview->show();
}

void MainWindow::applyLocalStaffResult()
{
    const auto *result = recognition_.staff().result();
    if (!result || !result->valid() || busy_ || audioLoading_ || notePreviewLoading_ || classroom_ ||
        recognition_.cloud().isRunning() || recognition_.audio().isRunning())
        return;
    const auto originalProcessing = result->project->processing;
    const auto reviewed = localStaffPreview_ ? localStaffPreview_->projectForApply() : result->project;
    if (!reviewed || (reviewed->processing.value("tempoNeedsConfirmation").toBool()))
    {
        setStatus("ui.fidelity.tempo_required");
        return;
    }
    Project candidate = *reviewed;
    const QImage original = result->originalImage;
    const QString log = result->engineLog;
    QMessageBox confirmation(QMessageBox::Question, trText("ui.local_staff.replace_title"),
                             trText("ui.local_staff.replace_message").arg(recognition_.staff().sourceLabel()),
                             QMessageBox::Yes | QMessageBox::No, localStaffPreview_);
    confirmation.setObjectName("localStaffReplaceConfirmation");
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::No);
    if (confirmation.exec() != QMessageBox::Yes || !confirmDiscard())
        return;
    if (!recognition_.staff().result() ||
        recognition_.staff().result()->project->processing != originalProcessing || busy_ || audioLoading_ ||
        notePreviewLoading_ || classroom_)
        return;
    try
    {
        setProject(std::move(candidate), true);
        setCorrectionMode(true);
    }
    catch (const std::exception &error)
    {
        showError(QString::fromUtf8(error.what()));
        return;
    }
    localStaffOriginalImage_ = original;
    debugText_ = log;
    discardLocalStaffResult();
    setStatus("ui.local_staff.applied", {QString::number(session_.project().staffPerformance->notes.size())});
}

void MainWindow::discardLocalStaffResult()
{
    if (recognition_.staff().isRunning())
        return;
    if (localStaffPreview_)
        localStaffPreview_->close();
    recognition_.staff().discard();
}
} // namespace singlilt
