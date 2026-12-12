// Pitch entry and live piano keys.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#pragma once
#include <QWidget>
#include <functional>
#include <vector>
class QPushButton;
namespace singlilt
{
class PianoKeyboard final : public QWidget
{
  public:
    explicit PianoKeyboard(QWidget *parent = nullptr);
    void retranslate();
    void setPerformanceMode(bool enabled);
    void highlight(int midi, bool down);
    std::function<void(int, int, int)> noteRequested;
    std::function<void(int, bool)> played;

  protected:
    void resizeEvent(QResizeEvent *event) override;

  private:
    struct Key
    {
        QPushButton *button;
        int whiteIndex;
        int midi;
        bool black;
    };
    void layoutKeys();
    bool performing_ = false;
    std::vector<Key> keys_;
};
} // namespace singlilt
