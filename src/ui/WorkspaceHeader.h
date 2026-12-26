// Document identity, shared file actions, and workspace mode selection.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include <QWidget>
#include <functional>
class QAction;
class QLabel;
class QPushButton;
class QToolBar;

namespace singlilt
{
class WorkspaceHeader final : public QWidget
{
  public:
    explicit WorkspaceHeader(QWidget *parent = nullptr);
    void setActions(QAction *open, QAction *create, QAction *save, QAction *undo, QAction *redo);
    void setScoreContext(QWidget *controls);
    void setDocument(const QString &title, const QString &path, bool modified, bool limitedUndo);
    void setAuthoring(bool authoring);
    void setPracticing(bool practicing);
    void retranslate();
    QLabel *titleLabel() const
    {
        return title_;
    }
    QLabel *identityLabel() const
    {
        return identity_;
    }
    QPushButton *editButton() const
    {
        return edit_;
    }
    QPushButton *previewButton() const
    {
        return preview_;
    }
    std::function<void(bool)> modeRequested;

  protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    void updateTitle();
    QWidget *document_;
    QLabel *title_;
    QLabel *identity_;
    QPushButton *edit_;
    QPushButton *preview_;
    QToolBar *commands_;
    QString titleText_;
    QString path_;
    bool limitedUndo_ = false, modified_ = false;
    bool authoring_ = false;
};
} // namespace singlilt
