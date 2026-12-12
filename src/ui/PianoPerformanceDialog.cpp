// Qt piano surface, HtPiano typing-key layout, and take-to-editor workflow.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "PianoPerformanceDialog.h"
#include "PianoTakeView.h"
#include "i18n/LanguageManager.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <exception>
#include <span>
#include <string_view>

namespace singlilt
{
namespace
{
constexpr int FirstMidi = 36; // C2
constexpr int LastMidi = 93;  // A6; the last shifted typing key is G-sharp 6.

struct KeyboardBinding
{
    int key;
    quint32 scan;
    int midi;
};

// Windows Set-1 scan codes preserve physical positions across keyboard layouts and Num Lock states.
constexpr KeyboardBinding MainKeys[] = {
    {Qt::Key_1, 0x02, 72},         {Qt::Key_2, 0x03, 74},           {Qt::Key_3, 0x04, 76},
    {Qt::Key_4, 0x05, 77},         {Qt::Key_5, 0x06, 79},           {Qt::Key_6, 0x07, 81},
    {Qt::Key_7, 0x08, 83},         {Qt::Key_8, 0x09, 84},           {Qt::Key_9, 0x0a, 86},
    {Qt::Key_0, 0x0b, 88},         {Qt::Key_Minus, 0x0c, 89},       {Qt::Key_Equal, 0x0d, 91},
    {Qt::Key_Q, 0x10, 60},         {Qt::Key_W, 0x11, 62},           {Qt::Key_E, 0x12, 64},
    {Qt::Key_R, 0x13, 65},         {Qt::Key_T, 0x14, 67},           {Qt::Key_Y, 0x15, 69},
    {Qt::Key_U, 0x16, 71},         {Qt::Key_I, 0x17, 72},           {Qt::Key_O, 0x18, 74},
    {Qt::Key_P, 0x19, 76},         {Qt::Key_BracketLeft, 0x1a, 77}, {Qt::Key_BracketRight, 0x1b, 79},
    {Qt::Key_A, 0x1e, 48},         {Qt::Key_S, 0x1f, 50},           {Qt::Key_D, 0x20, 52},
    {Qt::Key_F, 0x21, 53},         {Qt::Key_G, 0x22, 55},           {Qt::Key_H, 0x23, 57},
    {Qt::Key_J, 0x24, 59},         {Qt::Key_K, 0x25, 60},           {Qt::Key_L, 0x26, 62},
    {Qt::Key_Semicolon, 0x27, 64}, {Qt::Key_Apostrophe, 0x28, 65},  {Qt::Key_Z, 0x2c, 36},
    {Qt::Key_X, 0x2d, 38},         {Qt::Key_C, 0x2e, 40},           {Qt::Key_V, 0x2f, 41},
    {Qt::Key_B, 0x30, 43},         {Qt::Key_N, 0x31, 45},           {Qt::Key_M, 0x32, 47},
    {Qt::Key_Comma, 0x33, 48},     {Qt::Key_Period, 0x34, 50},      {Qt::Key_Slash, 0x35, 52},
};
constexpr KeyboardBinding NavigationKeys[] = {
    {Qt::Key_Insert, 0xe052, 77}, {Qt::Key_Home, 0xe047, 79}, {Qt::Key_PageUp, 0xe049, 81},
    {Qt::Key_Delete, 0xe053, 72}, {Qt::Key_End, 0xe04f, 74},  {Qt::Key_PageDown, 0xe051, 76},
    {Qt::Key_Up, 0xe048, 53},     {Qt::Key_Left, 0xe04b, 48}, {Qt::Key_Down, 0xe050, 50},
    {Qt::Key_Right, 0xe04d, 52},
};
constexpr KeyboardBinding NumberPad[] = {
    {Qt::Key_NumLock, 0x45, 77}, {Qt::Key_Slash, 0xe035, 79}, {Qt::Key_Asterisk, 0x37, 81},
    {Qt::Key_Minus, 0x4a, 83},   {Qt::Key_7, 0x47, 71},       {Qt::Key_8, 0x48, 72},
    {Qt::Key_9, 0x49, 74},       {Qt::Key_Plus, 0x4e, 76},    {Qt::Key_4, 0x4b, 65},
    {Qt::Key_5, 0x4c, 67},       {Qt::Key_6, 0x4d, 69},       {Qt::Key_1, 0x4f, 60},
    {Qt::Key_2, 0x50, 62},       {Qt::Key_3, 0x51, 64},       {Qt::Key_Enter, 0xe01c, 59},
    {Qt::Key_0, 0x52, 55},       {Qt::Key_Period, 0x53, 57},
};

struct KeyGroup
{
    std::span<const KeyboardBinding> keys;
    PianoHand hand;
    bool keypad;
};

constexpr KeyGroup KeyGroups[] = {
    {MainKeys, PianoHand::Left, false},
    {NavigationKeys, PianoHand::Right, false},
    {NumberPad, PianoHand::Right, true},
};

int logicalKey(int key, bool keypad)
{
    if (keypad)
    {
        switch (key)
        {
        case Qt::Key_Insert:
            return Qt::Key_0;
        case Qt::Key_End:
            return Qt::Key_1;
        case Qt::Key_Down:
            return Qt::Key_2;
        case Qt::Key_PageDown:
            return Qt::Key_3;
        case Qt::Key_Left:
            return Qt::Key_4;
        case Qt::Key_Clear:
            return Qt::Key_5;
        case Qt::Key_Right:
            return Qt::Key_6;
        case Qt::Key_Home:
            return Qt::Key_7;
        case Qt::Key_Up:
            return Qt::Key_8;
        case Qt::Key_PageUp:
            return Qt::Key_9;
        case Qt::Key_Delete:
        case Qt::Key_Comma:
            return Qt::Key_Period;
        default:
            return key;
        }
    }
    // The non-Windows fallback uses Qt characters; identify both cases of a shifted key.
    constexpr std::string_view shifted = "!@#$%^&*()_+{}:\"<>?";
    constexpr std::string_view plain = "1234567890-=[];',./";
    if (key >= 0x20 && key < 0x7f)
    {
        const auto index = shifted.find(static_cast<char>(key));
        if (index != std::string_view::npos)
            return plain[index];
    }
    return key;
}

const KeyboardBinding *bindingFor(const QKeyEvent &event)
{
    // Print Screen and Pause can share the base scans of keypad * and Num Lock.
    if (event.key() == Qt::Key_Print || event.key() == Qt::Key_SysReq || event.key() == Qt::Key_ScrollLock ||
        event.key() == Qt::Key_Pause)
        return nullptr;
#ifdef Q_OS_WIN
    if (const quint32 native = event.nativeScanCode())
    {
        const quint32 scan = native == 0xe045 ? 0x45 : native;
        for (const auto &group : KeyGroups)
            for (const auto &binding : group.keys)
                if (binding.scan == scan)
                    return &binding;
        return nullptr;
    }
#endif
    const bool keypad = event.modifiers().testFlag(Qt::KeypadModifier) || event.key() == Qt::Key_Enter ||
                        event.key() == Qt::Key_NumLock;
    const int key = logicalKey(event.key(), keypad);
    for (const auto &group : KeyGroups)
    {
        if (group.keypad != keypad)
            continue;
        for (const auto &binding : group.keys)
            if (binding.key == key)
                return &binding;
    }
    return nullptr;
}

bool isBlackKey(int midi)
{
    constexpr bool Black[] = {false, true, false, true, false, false, true, false, true, false, true, false};
    return Black[midi % 12];
}

QString pitchName(int midi)
{
    constexpr const char *Names[] = {"C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"};
    return QString::fromUtf8(Names[midi % 12]) + QString::number(midi / 12 - 1);
}

QString shortcutsFor(int midi)
{
    QStringList names;
    const auto add = [&](const KeyboardBinding &binding, bool keypad)
    {
        const bool shifted = isBlackKey(midi);
        if (binding.midi + int(shifted) != midi)
            return;
        auto name = QKeySequence(binding.key).toString(QKeySequence::NativeText);
        if (keypad && binding.key != Qt::Key_NumLock)
            name = trText("ui.piano.pad_key").arg(name);
        if (shifted)
            name = trText("ui.piano.shift_key").arg(name);
        names.append(name);
    };
    for (const auto &group : KeyGroups)
        for (const auto &binding : group.keys)
            add(binding, group.keypad);
    return names.join(QStringLiteral(", "));
}

QString keycapName(int key)
{
    switch (key)
    {
    case Qt::Key_PageUp:
        return QStringLiteral("PgUp");
    case Qt::Key_PageDown:
        return QStringLiteral("PgDn");
    case Qt::Key_Left:
        return QStringLiteral("←");
    case Qt::Key_Up:
        return QStringLiteral("↑");
    case Qt::Key_Down:
        return QStringLiteral("↓");
    case Qt::Key_Right:
        return QStringLiteral("→");
    default:
        return QKeySequence(key).toString(QKeySequence::NativeText);
    }
}

void addGuideKey(QGridLayout &layout, const KeyboardBinding &binding, int row, int column, int rows = 1,
                 int columns = 1)
{
    const auto key = keycapName(binding.key);
    const auto note = pitchName(binding.midi);
    auto *label = new QLabel(key + '\n' + note);
    label->setObjectName(QString("pianoBinding%1").arg(binding.scan, 0, 16));
    label->setTextFormat(Qt::PlainText);
    label->setAlignment(Qt::AlignCenter);
    label->setMargin(3);
    label->setMinimumSize(41, 35);
    label->setFrameShape(QFrame::StyledPanel);
    label->setBackgroundRole(QPalette::Base);
    label->setAutoFillBackground(true);
    label->setToolTip(key + QStringLiteral(" · ") + note + QStringLiteral(" / ") +
                      trText("ui.piano.shift_key").arg(pitchName(binding.midi + 1)));
    layout.addWidget(label, row, column, rows, columns);
}

QGridLayout &guideGroup(QBoxLayout &layout, const char *title)
{
    auto *group = new QGroupBox(trText(title));
    auto *grid = new QGridLayout(group);
    grid->setSpacing(4);
    layout.addWidget(group);
    return *grid;
}

void addGuideRows(QVBoxLayout &layout)
{
    auto &main = guideGroup(layout, "ui.piano.guide_main");
    constexpr std::array startScans{0x02u, 0x10u, 0x1eu, 0x2cu};
    constexpr std::array endScans{0x0du, 0x1bu, 0x28u, 0x35u};
    for (int row = 0; row < int(startScans.size()); ++row)
        for (const auto &binding : MainKeys)
            if (binding.scan >= startScans[row] && binding.scan <= endScans[row])
                addGuideKey(main, binding, row, row + 2 * int(binding.scan - startScans[row]), 1, 2);

    auto *otherKeys = new QHBoxLayout;
    layout.addLayout(otherKeys);
    otherKeys->addStretch();
    auto &navigation = guideGroup(*otherKeys, "ui.piano.guide_navigation");
    constexpr quint32 navigationScans[5][3] = {
        {0xe052, 0xe047, 0xe049}, {0xe053, 0xe04f, 0xe051}, {}, {0, 0xe048, 0}, {0xe04b, 0xe050, 0xe04d}};
    navigation.setRowMinimumHeight(2, 6);
    for (int row = 0; row < 5; ++row)
        for (int column = 0; column < 3; ++column)
            for (const auto &binding : NavigationKeys)
                if (binding.scan == navigationScans[row][column])
                    addGuideKey(navigation, binding, row, column);

    auto &pad = guideGroup(*otherKeys, "ui.piano.guide_numpad");
    constexpr quint32 padScans[5][4] = {{0x45, 0xe035, 0x37, 0x4a},
                                        {0x47, 0x48, 0x49, 0x4e},
                                        {0x4b, 0x4c, 0x4d, 0},
                                        {0x4f, 0x50, 0x51, 0xe01c},
                                        {0x52, 0, 0x53, 0}};
    for (int row = 0; row < 5; ++row)
        for (int column = 0; column < 4; ++column)
            for (const auto &binding : NumberPad)
                if (binding.scan == padScans[row][column])
                    addGuideKey(pad, binding, row, column, column == 3 && row > 0 ? 2 : 1,
                                binding.key == Qt::Key_0 ? 2 : 1);
    otherKeys->addStretch();
}
} // namespace

class PianoPerformanceKeyboard final : public QWidget
{
  public:
    explicit PianoPerformanceKeyboard(QWidget *parent) : QWidget(parent)
    {
        setObjectName("pianoKeyboard"); // Reuse the editor's piano colors in every theme.
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(trText("ui.piano.keyboard"));
        setAccessibleDescription(trText("ui.piano.hint"));
        setMinimumHeight(110);
        setMaximumHeight(150);
        for (int midi = FirstMidi; midi <= LastMidi; ++midi)
        {
            const bool black = isBlackKey(midi);
            const QString pitch = pitchName(midi);
            auto *key = new QPushButton(black ? QStringLiteral("♯") : pitch, this);
            key->setObjectName(QString("pianoMidi%1").arg(midi));
            key->setProperty("pianoBlack", black);
            key->setAccessibleName(pitch);
            const QString shortcuts = shortcutsFor(midi);
            key->setToolTip(shortcuts.isEmpty() ? pitch : pitch + QStringLiteral(" · ") + shortcuts);
            key->setAccessibleDescription(shortcuts);
            key->setFocusPolicy(Qt::NoFocus);
            key->setAutoDefault(false);
            keys_[std::size_t(midi - FirstMidi)] = key;
            if (!black)
                ++whiteKeyCount_;
        }
        for (int midi = FirstMidi; midi <= LastMidi; ++midi)
            if (isBlackKey(midi))
                keyFor(midi)->raise();
    }

    QPushButton *keyFor(int midi) const
    {
        return keys_[std::size_t(midi - FirstMidi)];
    }

  protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        const double keyWidth = double(width()) / whiteKeyCount_;
        int whiteIndex = 0;
        for (int midi = FirstMidi; midi <= LastMidi; ++midi)
        {
            auto *key = keyFor(midi);
            if (isBlackKey(midi))
                key->setGeometry(int((whiteIndex - 0.32) * keyWidth), 0, int(0.64 * keyWidth), height() * 3 / 5);
            else
            {
                const int left = int(whiteIndex * keyWidth);
                ++whiteIndex;
                key->setGeometry(left, 0, int(whiteIndex * keyWidth) - left + 1, height());
            }
        }
    }

  private:
    std::array<QPushButton *, LastMidi - FirstMidi + 1> keys_{};
    int whiteKeyCount_ = 0;
};

PianoPerformanceDialog::PianoPerformanceDialog(const Score &defaults, QWidget *parent) : QDialog(parent)
{
    setObjectName("pianoPerformanceDialog");
    setWindowTitle(trText("ui.piano.title"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(12);

    auto *hint = new QLabel(trText("ui.piano.hint"), this);
    hint->setWordWrap(true);
    auto *introduction = new QHBoxLayout;
    introduction->addWidget(hint, 1);
    auto *more = new QPushButton(trText("ui.piano.more"), this);
    more->setObjectName("pianoKeyboardHelp");
    more->setAccessibleDescription(trText("ui.piano.guide_title"));
    more->setAutoDefault(false);
    introduction->addWidget(more, 0, Qt::AlignTop);
    layout->addLayout(introduction);
    connect(more, &QPushButton::clicked, this, &PianoPerformanceDialog::showKeyboardGuide);

    auto *settings = new QGroupBox(trText("ui.piano.settings"), this);
    auto *fields = new QHBoxLayout(settings);
    const auto addField = [fields](const char *key, QWidget *widget)
    {
        auto *label = new QLabel(trText(key));
        label->setBuddy(widget);
        widget->setAccessibleName(label->text());
        fields->addWidget(label);
        fields->addWidget(widget);
    };
    tempo_ = new QDoubleSpinBox(settings);
    tempo_->setObjectName("pianoTempo");
    tempo_->setRange(MinimumScoreBpm, MaximumScoreBpm);
    tempo_->setDecimals(1);
    tempo_->setValue(defaults.bpm);
    addField("ui.option.tempo", tempo_);
    tonic_ = new QComboBox(settings);
    tonic_->setObjectName("pianoTonic");
    for (int pitch = 0; pitch < 12; ++pitch)
    {
        const auto key = QString("ui.key.%1").arg(pitch).toUtf8();
        tonic_->addItem(trText(key.constData()), pitch);
    }
    tonic_->setCurrentIndex(std::clamp(defaults.tonic, 0, 11));
    addField("ui.option.key", tonic_);
    beats_ = new QSpinBox(settings);
    beats_->setObjectName("pianoMeterTop");
    beats_->setRange(1, MaximumBeatsPerBar);
    beats_->setValue(defaults.beatsPerBar);
    addField("ui.option.meter", beats_);
    beats_->setAccessibleName(trText("ui.editor.structure_beats"));
    fields->addWidget(new QLabel(QStringLiteral("/"), settings));
    beatUnit_ = new QComboBox(settings);
    beatUnit_->setObjectName("pianoMeterBottom");
    beatUnit_->setAccessibleName(trText("ui.editor.structure_unit"));
    for (int unit = 1; unit <= MaximumBeatUnit; unit *= 2)
        beatUnit_->addItem(QString::number(unit), unit);
    const int defaultUnit = beatUnit_->findData(defaults.beatUnit);
    beatUnit_->setCurrentIndex(defaultUnit < 0 ? beatUnit_->findData(4) : defaultUnit);
    fields->addWidget(beatUnit_);
    grid_ = new QComboBox(settings);
    grid_->setObjectName("pianoGrid");
    grid_->addItem(trText("ui.editor.eighth"), TicksPerQuarter / 2);
    grid_->addItem(trText("ui.editor.sixteenth"), TicksPerQuarter / 4);
    grid_->addItem(trText("ui.editor.thirty_second"), TicksPerQuarter / 8);
    grid_->setCurrentIndex(1);
    addField("ui.piano.grid", grid_);
    fields->addStretch();
    layout->addWidget(settings);

    auto *options = new QHBoxLayout;
    auto *heading = new QLabel(trText("ui.piano.preview"), this);
    QFont titleFont = heading->font();
    titleFont.setWeight(QFont::DemiBold);
    heading->setFont(titleFont);
    options->addWidget(heading);
    options->addStretch();
    countIn_ = new QCheckBox(trText("ui.piano.count_in"), this);
    countIn_->setObjectName("pianoCountIn");
    metronome_ = new QCheckBox(trText("ui.piano.metronome"), this);
    metronome_->setObjectName("pianoMetronome");
    for (auto *toggle : {countIn_, metronome_})
    {
        options->addWidget(toggle);
        connect(toggle, &QCheckBox::clicked, this, &PianoPerformanceDialog::focusPiano);
    }
    layout->addLayout(options);
    preview_ = new PianoTakeView(this);
    layout->addWidget(preview_, 1);

    keyboard_ = new PianoPerformanceKeyboard(this);
    for (int midi = FirstMidi; midi <= LastMidi; ++midi)
    {
        const int source = -1 - midi; // A mouse key and a physical key can play the same pitch.
        auto *key = keyboard_->keyFor(midi);
        connect(key, &QPushButton::pressed, this, [this, source, midi] { pressNote(source, midi); });
        connect(key, &QPushButton::released, this, [this, source] { releaseNote(source); });
    }
    layout->addWidget(keyboard_);
    for (auto *combo : {tonic_, beatUnit_, grid_})
    {
        connect(combo, &QComboBox::activated, this, &PianoPerformanceDialog::focusPiano);
        connect(combo, &QComboBox::currentIndexChanged, this, &PianoPerformanceDialog::refreshPreview);
    }
    connect(tempo_, &QDoubleSpinBox::valueChanged, this, &PianoPerformanceDialog::refreshPreview);
    connect(beats_, &QSpinBox::valueChanged, this, &PianoPerformanceDialog::refreshPreview);

    auto *footer = new QHBoxLayout;
    status_ = new QLabel(this);
    status_->setObjectName("pianoStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    footer->addWidget(status_, 1);
    record_ = new QPushButton(this);
    record_->setObjectName("pianoRecordToggle");
    record_->setAutoDefault(false);
    connect(record_, &QPushButton::clicked, this, &PianoPerformanceDialog::toggleRecording);
    footer->addWidget(record_);
    generate_ = new QPushButton(trText("ui.piano.generate"), this);
    generate_->setObjectName("pianoGenerateScore");
    generate_->setAutoDefault(false);
    connect(generate_, &QPushButton::clicked, this, &PianoPerformanceDialog::generateScore);
    footer->addWidget(generate_);
    auto *close = new QPushButton(trText("ui.piano.close"), this);
    close->setAutoDefault(false);
    connect(close, &QPushButton::clicked, this, &PianoPerformanceDialog::reject);
    footer->addWidget(close);
    layout->addLayout(footer);

    available_ = session_.open();
    if (available_)
    {
        auto *monitor = new QTimer(this);
        connect(monitor, &QTimer::timeout, this,
                [this, monitor]
                {
                    if (available_ && session_.audioInterrupted())
                        disableAudio();
                    if (!available_)
                        monitor->stop();
                    else if (recording_ && !heldNotes_.empty())
                        refreshPreview();
                });
        monitor->start(66);
    }
    status_->setText(available_ ? trText("ui.piano.ready") : session_.errorString());
    refreshControls();
    const auto area = screen()->availableGeometry();
    resize(std::min(1100, area.width() - 32), std::min(sizeHint().height() + 56, area.height() - 56));
    focusPiano();
    qApp->installEventFilter(this);
}

PianoPerformanceDialog::~PianoPerformanceDialog()
{
    beatClock_.stop();
    qApp->removeEventFilter(this);
}

Score PianoPerformanceDialog::score() const
{
    Score metadata;
    metadata.title = trText("ui.piano.score_title").toStdString();
    metadata.editorMinimumBars = 4;
    metadata.tonic = tonic_->currentData().toInt();
    metadata.bpm = tempo_->value();
    metadata.beatsPerBar = beats_->value();
    metadata.beatUnit = beatUnit_->currentData().toInt();
    return metadata;
}

void PianoPerformanceDialog::reject()
{
    if (beatClock_.countingIn())
        toggleRecording();
    if (recording_ || !take_.empty())
    {
        QMessageBox confirm(QMessageBox::Question, windowTitle(), trText("ui.piano.discard"),
                            QMessageBox::Discard | QMessageBox::Cancel, this);
        confirm.button(QMessageBox::Discard)->setText(trText("ui.button.discard"));
        confirm.button(QMessageBox::Cancel)->setText(trText("ui.button.cancel"));
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Discard)
            return;
    }
    beatClock_.stop();
    releaseAll();
    QDialog::reject();
}

std::optional<int> PianoPerformanceDialog::typingKeyMidi(const QKeyEvent &event)
{
    if (event.modifiers().testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return std::nullopt;
    if (const auto *binding = bindingFor(event))
        return binding->midi + int(event.modifiers().testFlag(Qt::ShiftModifier));
    return std::nullopt;
}

int PianoPerformanceDialog::typingKeySource(const QKeyEvent &event)
{
    // A modifier may change between the press and release of the same physical key.
    const auto *binding = bindingFor(event);
    return binding ? int(binding->scan) : -1;
}

PianoHand PianoPerformanceDialog::sourceHand(int source)
{
    // Mouse keys use -1 - midi; -1 itself denotes an unmatched typing key.
    if (source < -1)
        return PianoHand::Right;
    for (const auto &group : KeyGroups)
        for (const auto &binding : group.keys)
            if (int(binding.scan) == source)
                return group.hand;
    return PianoHand::Unspecified;
}

bool PianoPerformanceDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == this && event->type() == QEvent::WindowStateChange && isMinimized() &&
        (recording_ || beatClock_.countingIn()))
        toggleRecording();
    if (watched == this && (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide))
        releaseAll();

    if (!available_)
        return QDialog::eventFilter(watched, event);
    auto *target = qobject_cast<QWidget *>(watched);
    if (!target || (target != this && !isAncestorOf(target)))
        return QDialog::eventFilter(watched, event);

    if (event->type() == QEvent::MouseButtonPress && target->window() == this &&
        (target == this || target == preview_ || qobject_cast<QGroupBox *>(target) ||
         qobject_cast<QLabel *>(target)) &&
        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
        focusPiano();
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease &&
        event->type() != QEvent::ShortcutOverride)
        return QDialog::eventFilter(watched, event);

    const auto &key = *static_cast<QKeyEvent *>(event);
    if (event->type() == QEvent::KeyPress && (key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter))
    {
        for (auto *spin : {static_cast<QAbstractSpinBox *>(tempo_), static_cast<QAbstractSpinBox *>(beats_)})
            if (target == spin || spin->isAncestorOf(target))
            {
                spin->interpretText();
                focusPiano();
                return true;
            }
    }
    const auto *binding = bindingFor(key);
    const bool pianoFocused = target == keyboard_ || keyboard_->isAncestorOf(target);
    const bool pedal = key.key() == Qt::Key_Space;
    if (event->type() == QEvent::KeyRelease)
    {
        // A held key can be released after Tab or a mouse click moved focus to a control.
        if (key.isAutoRepeat())
            return pianoFocused && (binding || pedal);
        if (pedal && pedalDown_)
        {
            if (!session_.setPedal(false))
                disableAudio();
            pedalDown_ = false;
            return true;
        }
        if (binding && heldNotes_.contains(int(binding->scan)))
        {
            releaseNote(int(binding->scan));
            return true;
        }
    }
    if (!pianoFocused || (!binding && !pedal) ||
        key.modifiers().testAnyFlags(Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return QDialog::eventFilter(watched, event);
    if (event->type() == QEvent::ShortcutOverride)
        event->accept();
    else if (event->type() == QEvent::KeyPress && !key.isAutoRepeat())
    {
        if (pedal)
        {
            if (!pedalDown_)
            {
                pedalDown_ = session_.setPedal(true);
                if (!pedalDown_)
                    status_->setText(session_.errorString());
            }
        }
        else
        {
            const int midi = binding->midi + int(key.modifiers().testFlag(Qt::ShiftModifier));
            pressNote(int(binding->scan), midi);
        }
    }
    return true;
}

void PianoPerformanceDialog::focusPiano()
{
    if (available_)
        keyboard_->setFocus(Qt::OtherFocusReason);
}

void PianoPerformanceDialog::showKeyboardGuide()
{
    QDialog guide(this);
    guide.setWindowTitle(trText("ui.piano.guide_title"));
    auto *layout = new QVBoxLayout(&guide);
    auto *legend = new QLabel(trText("ui.piano.guide_legend"), &guide);
    legend->setWordWrap(true);
    layout->addWidget(legend);

    auto *scroll = new QScrollArea(&guide);
    scroll->setWidgetResizable(true);
    auto *content = new QWidget;
    auto *rows = new QVBoxLayout(content);
    rows->setContentsMargins(0, 0, 0, 0);
    addGuideRows(*rows);
    rows->addStretch();
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    auto *close = new QPushButton(trText("ui.piano.close"), &guide);
    layout->addWidget(close, 0, Qt::AlignRight);
    connect(close, &QPushButton::clicked, &guide, &QDialog::accept);
    close->setFocus();
    const auto area = screen()->availableGeometry();
    guide.resize(std::min(content->sizeHint().width() + 72, area.width() - 32),
                 std::min(content->sizeHint().height() + 106, area.height() - 48));
    guide.exec();
    focusPiano();
}

void PianoPerformanceDialog::pressNote(int source, int midi)
{
    focusPiano();
    if (heldNotes_.contains(source))
        return;
    const auto id = session_.noteOn(midi, sourceHand(source));
    if (!id)
    {
        status_->setText(session_.errorString());
        return;
    }
    heldNotes_.emplace(source, HeldNote{midi, *id});
    keyboard_->keyFor(midi)->setDown(true);
    if (recording_)
        refreshPreview();
}

void PianoPerformanceDialog::releaseNote(int source)
{
    const auto held = heldNotes_.find(source);
    if (held == heldNotes_.end())
        return;
    if (!session_.noteOff(held->second.id))
    {
        disableAudio();
        return;
    }
    const int midi = held->second.midi;
    heldNotes_.erase(held);
    const bool stillHeld =
        std::ranges::any_of(heldNotes_, [midi](const auto &note) { return note.second.midi == midi; });
    keyboard_->keyFor(midi)->setDown(stillHeld);
    if (recording_)
        refreshPreview();
}

bool PianoPerformanceDialog::releaseAll()
{
    if (heldNotes_.empty() && !pedalDown_)
        return true;
    if (!session_.allOff())
    {
        disableAudio();
        return false;
    }
    clearKeyHighlights();
    if (recording_)
        refreshPreview();
    return true;
}

void PianoPerformanceDialog::clearKeyHighlights()
{
    for (const auto &held : heldNotes_)
        keyboard_->keyFor(held.second.midi)->setDown(false);
    heldNotes_.clear();
    pedalDown_ = false;
}

void PianoPerformanceDialog::disableAudio()
{
    beatClock_.stop();
    available_ = false;
    clearKeyHighlights();
    if (recording_)
    {
        finishRecording(session_.endTake());
        return;
    }
    status_->setText(session_.errorString());
    refreshControls();
}

void PianoPerformanceDialog::finishRecording(std::optional<std::vector<PianoRecordedNote>> captured)
{
    beatClock_.stop();
    recording_ = false;
    if (!captured || session_.audioInterrupted())
        available_ = false;
    if (available_)
        releaseAll();
    else
        clearKeyHighlights();

    if (captured && !captured->empty())
    {
        take_ = std::move(*captured);
        status_->setText(trText(available_ ? "ui.piano.captured" : "ui.piano.recovered").arg(take_.size()));
    }
    else if (!available_)
        status_->setText(session_.errorString());
    else
        status_->setText(trText(take_.empty() ? "ui.piano.empty" : "ui.piano.empty_previous"));
    refreshPreview();
    refreshControls();
}

void PianoPerformanceDialog::toggleRecording()
{
    focusPiano();
    if (recording_)
    {
        finishRecording(session_.endTake());
        return;
    }
    if (beatClock_.countingIn())
    {
        beatClock_.stop();
        if (!releaseAll())
            return;
        status_->setText(take_.empty() ? trText("ui.piano.ready") : trText("ui.piano.captured").arg(take_.size()));
        refreshPreview();
        refreshControls();
        return;
    }
    if (!releaseAll())
        return;
    beatClock_.start(score(), countIn_->isChecked(), metronome_->isChecked(),
                     [this](int remaining, bool accent) { onBeat(remaining, accent); });
    refreshControls();
}

void PianoPerformanceDialog::onBeat(int remaining, bool accent)
{
    if (remaining > 0)
        status_->setText(trText("ui.piano.countdown").arg(remaining));
    else if (!recording_)
    {
        // Keys or the sustain pedal held during count-in must not enter the take.
        if (!releaseAll() || !session_.beginTake())
        {
            beatClock_.stop();
            status_->setText(session_.errorString());
            refreshControls();
            return;
        }
        recording_ = true;
        preview_->clear();
        status_->setText(trText("ui.piano.recording"));
        refreshControls();
    }
    if ((remaining > 0 || metronome_->isChecked()) && !session_.click(accent))
        disableAudio();
}

void PianoPerformanceDialog::refreshPreview()
{
    const int grid = grid_->currentData().toInt();
    if (recording_)
        preview_->setTake(session_.liveNotes(), score(), grid);
    else
        preview_->setTake(take_, score(), grid);
}

void PianoPerformanceDialog::refreshControls()
{
    const bool capturing = recording_ || beatClock_.countingIn();
    keyboard_->setEnabled(available_);
    record_->setText(trText(capturing ? "ui.piano.stop" : "ui.piano.record"));
    record_->setEnabled(available_);
    generate_->setEnabled(!capturing && !take_.empty());
    countIn_->setEnabled(available_ && !capturing);
    metronome_->setEnabled(available_ && !capturing);
    tempo_->setEnabled(!capturing);
    beats_->setEnabled(!capturing);
    beatUnit_->setEnabled(!capturing);
}

void PianoPerformanceDialog::generateScore()
{
    if (recording_ || beatClock_.countingIn() || take_.empty() || !importRequested)
        return;
    try
    {
        auto metadata = score();
        auto composition = transcribePianoTake(take_, metadata, grid_->currentData().toInt());
        if (importRequested(std::move(metadata), std::move(composition)))
            accept();
    }
    catch (const std::exception &error)
    {
        status_->setText(localizeMessage(QString::fromUtf8(error.what())));
    }
}
} // namespace singlilt
