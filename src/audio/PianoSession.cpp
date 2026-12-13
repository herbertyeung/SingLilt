// Piano output and timed key events shared by the editor and performance dialog.
// Copyright (c) 2026 Herbert Yeung
// SPDX-License-Identifier: MIT

#include "audio/PianoSession.h"
#include "i18n/LanguageManager.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <unordered_map>
#include <utility>

#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
#include <QAudioDevice>
#include <QAudioSink>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QIODevice>
#include <QLibrary>
#include <QMediaDevices>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThread>
#include <atomic>
#include <cmath>
#include <cstring>
#include <htpiano.h>
#include <numbers>
#ifdef Q_OS_WIN
#include <objbase.h>
#endif
#else
#include "audio/InstrumentOutput.h"
#include <QTimer>
#endif

namespace singlilt
{
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
namespace
{
constexpr qint64 BytesPerFrame = 2 * sizeof(std::int16_t);
constexpr qint64 FramesPerRender = 256;
constexpr qsizetype OutputBufferBytes = HP_SAMPLE_RATE * BytesPerFrame * 40 / 1'000;
constexpr int ClickFrames = HP_SAMPLE_RATE / 40;

class PianoPcmSource final : public QIODevice
{
  public:
    PianoPcmSource(hp_session *session, decltype(&hp_render_i16) render, std::atomic_bool &failed,
                   std::atomic<int> &pendingClick)
        : session_(session), render_(render), failed_(failed), pendingClick_(pendingClick)
    {
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }

    bool isSequential() const override
    {
        return true;
    }

    qint64 bytesAvailable() const override
    {
        // The Windows sink caps each pull at this value, not at the render block size.
        return failed() ? 0 : OutputBufferBytes;
    }

    bool failed() const
    {
        return failed_.load(std::memory_order_relaxed);
    }

  protected:
    qint64 readData(char *destination, qint64 capacity) override
    {
        if (failed())
            return -1;

        const qint64 fromTail = std::min(capacity, tailBytes_);
        if (fromTail > 0)
        {
            std::memcpy(destination, tail_.data(), fromTail);
            tailBytes_ -= fromTail;
            std::memmove(tail_.data(), tail_.data() + fromTail, tailBytes_);
        }

        std::array<std::int16_t, 2 * FramesPerRender> samples;
        qint64 written = fromTail;
        while (written < capacity)
        {
            const qint64 remaining = capacity - written;
            const auto frames = std::min((remaining + BytesPerFrame - 1) / BytesPerFrame, FramesPerRender);
            if (render_(session_, samples.data(), static_cast<std::uint32_t>(frames)) != HP_OK)
            {
                failed_.store(true, std::memory_order_relaxed);
                return written > 0 ? written : -1;
            }
            mixClick(samples.data(), static_cast<int>(frames));
            const auto *pcm = reinterpret_cast<const char *>(samples.data());
            const qint64 rendered = frames * BytesPerFrame;
            const qint64 copied = std::min(remaining, rendered);
            std::memcpy(destination + written, pcm, copied);
            written += copied;
            tailBytes_ = rendered - copied;
            if (tailBytes_ > 0)
                std::memcpy(tail_.data(), pcm + copied, tailBytes_);
        }
        return written;
    }

    qint64 writeData(const char *, qint64) override
    {
        return -1;
    }

  private:
    void mixClick(std::int16_t *samples, int frames)
    {
        // Mix after SDK rendering so the metronome never enters the recorded key events.
        if (const int frequency = pendingClick_.exchange(0, std::memory_order_relaxed))
        {
            clickFrequency_ = frequency;
            clickFrame_ = 0;
        }
        for (int i = 0; i < frames && clickFrame_ < ClickFrames; ++i, ++clickFrame_)
        {
            const double phase = 2 * std::numbers::pi * clickFrequency_ * clickFrame_ / HP_SAMPLE_RATE;
            const double level = 1.0 - double(clickFrame_) / ClickFrames;
            const int click = int(6000 * level * level * std::sin(phase));
            for (int channel = 0; channel < 2; ++channel)
            {
                auto &sample = samples[2 * i + channel];
                sample = static_cast<std::int16_t>(std::clamp(sample + click, -32768, 32767));
            }
        }
    }

    hp_session *session_;
    decltype(&hp_render_i16) render_;
    std::atomic_bool &failed_;
    std::atomic<int> &pendingClick_;
    int clickFrequency_ = 0;
    int clickFrame_ = ClickFrames;
    // The sink has one pull consumer; preserve the final frame across unaligned reads.
    std::array<char, BytesPerFrame> tail_{};
    qint64 tailBytes_ = 0;
};

class PianoAudioOutput final : private QThread
{
  public:
    PianoAudioOutput(const QAudioDevice &device, const QAudioFormat &format, hp_session *session,
                     decltype(&hp_render_i16) render)
        : device_(device), format_(format), session_(session), render_(render)
    {
    }

    ~PianoAudioOutput() override
    {
        quit();
        wait();
    }

    bool startPlayback()
    {
        start();
        if (!isRunning())
            return false;
        started_.acquire();
        return !failed();
    }

    bool failed() const
    {
        return failed_.load(std::memory_order_relaxed);
    }

    void click(bool accent)
    {
        pendingClick_.store(accent ? 1680 : 1120, std::memory_order_relaxed);
    }

  private:
    void run() override
    {
#ifdef Q_OS_WIN
        const HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(status) && status != RPC_E_CHANGED_MODE)
        {
            failed_.store(true, std::memory_order_relaxed);
            started_.release();
            return;
        }
        const auto apartment = qScopeGuard(
            [status]
            {
                if (SUCCEEDED(status))
                    CoUninitialize();
            });
#endif
        // The Qt Windows sink refills PCM on its owning thread's event loop, not on a driver thread.
        PianoPcmSource source(session_, render_, failed_, pendingClick_);
        QAudioSink sink(device_, format_);
        sink.setBufferSize(OutputBufferBytes);
        sink.start(&source);
        if (sink.state() == QtAudio::StoppedState || sink.state() == QtAudio::SuspendedState ||
            sink.error() != QtAudio::NoError)
            failed_.store(true, std::memory_order_relaxed);
        const auto stateChanged = QObject::connect(&sink, &QAudioSink::stateChanged, &sink,
                                                   [this](QtAudio::State state)
                                                   {
                                                       // A continuous PCM source has no normal transition to idle.
                                                       if (state != QtAudio::ActiveState)
                                                           failed_.store(true, std::memory_order_relaxed);
                                                   });
        started_.release();
        if (!failed())
            exec();
        QObject::disconnect(stateChanged);
        sink.reset();
    }

    QAudioDevice device_;
    QAudioFormat format_;
    hp_session *session_;
    decltype(&hp_render_i16) render_;
    QSemaphore started_;
    std::atomic_bool failed_{false};
    std::atomic<int> pendingClick_{0};
};

template <typename Function> bool resolve(QLibrary &library, Function &function, const char *symbol)
{
    function = reinterpret_cast<Function>(library.resolve(symbol));
    return function != nullptr;
}
} // namespace
#endif

struct PianoSession::Impl
{
    using Clock = std::chrono::steady_clock;
    struct HeldKey
    {
        int midi;
        PianoHand hand;
        std::size_t noteIndex;
    };

    QString error;
    bool silent = false;
    bool pedalDown = false;
    std::uint64_t nextId = 0;
    std::unordered_map<std::uint64_t, HeldKey> keys;
    std::optional<Clock::time_point> recordingStart;
    std::optional<std::uint64_t> silentFrame;
    std::vector<PianoRecordedNote> notes;

    std::uint64_t frame() const
    {
        using Frames = std::chrono::duration<std::uint64_t, std::ratio<1, 48000>>;
        if (!recordingStart)
            return 0;
        if (silent && silentFrame)
            return *silentFrame;
        return std::chrono::duration_cast<Frames>(Clock::now() - *recordingStart).count();
    }

    void releaseHeldNotes()
    {
        if (!recordingStart)
            return;
        const auto end = frame();
        for (const auto &[id, key] : keys)
        {
            auto &note = notes[key.noteIndex];
            note.endFrame = end;
            note.held = false;
        }
    }

#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    QLibrary library;
    decltype(&hp_create) create = nullptr;
    decltype(&hp_destroy) destroy = nullptr;
    decltype(&hp_note_on) noteOn = nullptr;
    decltype(&hp_note_off) noteOff = nullptr;
    decltype(&hp_pedal) pedal = nullptr;
    decltype(&hp_all_off) allOff = nullptr;
    decltype(&hp_render_i16) render = nullptr;
    decltype(&hp_begin_take) beginTake = nullptr;
    decltype(&hp_end_take) endTake = nullptr;
    decltype(&hp_take_count) count = nullptr;
    decltype(&hp_take_read) read = nullptr;
    decltype(&hp_take_free) free = nullptr;
    hp_session *session = nullptr;
    std::unique_ptr<PianoAudioOutput> output;
    bool recoveredTake = false;

    ~Impl()
    {
        close();
    }

    bool bind(const QDir &directory)
    {
#ifdef Q_OS_WIN
        const QString libraryPath = directory.filePath("htpiano.dll");
#else
        const QString libraryPath = directory.filePath("libhtpiano.so.1");
#endif
        if (!QFileInfo(libraryPath).isFile())
            return false;
        library.setFileName(libraryPath);
        decltype(&hp_abi_version) version = nullptr;
        return resolve(library, version, "hp_abi_version") && version() == HP_ABI_VERSION &&
               resolve(library, create, "hp_create") && resolve(library, destroy, "hp_destroy") &&
               resolve(library, noteOn, "hp_note_on") && resolve(library, noteOff, "hp_note_off") &&
               resolve(library, pedal, "hp_pedal") && resolve(library, allOff, "hp_all_off") &&
               resolve(library, render, "hp_render_i16") && resolve(library, beginTake, "hp_begin_take") &&
               resolve(library, endTake, "hp_end_take") && resolve(library, count, "hp_take_count") &&
               resolve(library, read, "hp_take_read") && resolve(library, free, "hp_take_free");
    }

    void close()
    {
        // Stop the only PCM consumer before releasing the SDK session or unloading its code.
        output.reset();
        if (session)
        {
            destroy(session);
            session = nullptr;
        }
        if (library.isLoaded())
            library.unload();
        recoveredTake = false;
    }

    bool audioFailed() const
    {
        return recoveredTake || (session && (!output || output->failed()));
    }

    bool check(hp_result status)
    {
        if (status == HP_OK)
        {
            error.clear();
            return true;
        }
        error = trText("ui.piano.native_failed").arg(status);
        return false;
    }

    bool checkRelease(hp_result status)
    {
        if (check(status))
            return true;
        // Silence stuck keys immediately. Keep the recorder alive until endTake reads its events.
        output.reset();
        return false;
    }

    std::optional<std::vector<PianoRecordedNote>> readNativeTake();
#else
    InstrumentOutput sampled;
    std::array<std::array<bool, 128>, 2> sustained{};
    bool interrupted = false;
    int clickPitch = -1;
    QTimer clickOff;

    Impl()
    {
        clickOff.setSingleShot(true);
        QObject::connect(&clickOff, &QTimer::timeout, &clickOff, [this] { stopClick(); });
    }

    static int samplerChannel(PianoHand hand)
    {
        // Opposite hands can play and release the same pitch independently.
        return hand == PianoHand::Left ? 1 : 0;
    }

    void close()
    {
        clickOff.stop();
        clickPitch = -1;
        interrupted = false;
        sustained = {};
        sampled.close();
    }

    bool audioFailed() const
    {
        return interrupted;
    }

    bool checkSampled(bool accepted)
    {
        if (accepted)
        {
            error.clear();
            return true;
        }
        error = sampled.errorString();
        const bool wasPlaying = interrupted || sampled.isOpen();
        close();
        interrupted = wasPlaying;
        return false;
    }

    bool stopClick()
    {
        clickOff.stop();
        if (clickPitch < 0)
            return true;
        const int pitch = std::exchange(clickPitch, -1);
        return checkSampled(sampled.noteOff(9, pitch));
    }
#endif

    bool ready()
    {
        if (silent)
            return true;
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
        if (session && !audioFailed())
            return true;
        if (audioFailed())
            error = trText("ui.piano.audio_interrupted");
        else if (error.isEmpty())
            error = trText("ui.piano.native_unavailable");
#else
        if (sampled.isOpen())
            return true;
        if (error.isEmpty())
            error = trText("messages.audio.sampled_not_open");
#endif
        return false;
    }
};

PianoSession::PianoSession() : impl_(std::make_unique<Impl>()) {}
PianoSession::~PianoSession() = default;

bool PianoSession::audioInterrupted() const
{
    return impl_->audioFailed();
}

QString PianoSession::errorString() const
{
    if (audioInterrupted() && impl_->error.isEmpty())
        return trText("ui.piano.audio_interrupted");
    return impl_->error;
}

void PianoSession::close()
{
    impl_->close();
    impl_->silent = false;
    impl_->pedalDown = false;
    impl_->keys.clear();
    impl_->notes.clear();
    impl_->recordingStart.reset();
    impl_->error.clear();
}

bool PianoSession::openSilentForCheck()
{
    close();
    impl_->silent = true;
    return true;
}

bool PianoSession::setSilentFrameForCheck(std::uint64_t frame)
{
    if (!impl_->silent || !impl_->recordingStart || (impl_->silentFrame && frame < *impl_->silentFrame) ||
        (!impl_->silentFrame && !impl_->notes.empty()))
        return false;
    impl_->silentFrame = frame;
    return true;
}

bool PianoSession::open()
{
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    if (impl_->session && !impl_->audioFailed())
        return true;

    close();
    const QDir directory(QDir(QCoreApplication::applicationDirPath()).filePath("piano"));
    if (!impl_->bind(directory))
    {
        impl_->error = trText("ui.piano.native_unavailable");
        return false;
    }

    const QString bankPath = directory.filePath("instruments.htbank");
    if (!QFileInfo(bankPath).isFile())
    {
        impl_->error = trText("ui.piano.bank_missing");
        return false;
    }

    QAudioFormat format;
    format.setChannelCount(2);
    format.setSampleFormat(QAudioFormat::Int16);
    format.setSampleRate(HP_SAMPLE_RATE);
    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull() || !device.isFormatSupported(format))
    {
        impl_->error = trText("ui.piano.audio_unavailable");
        return false;
    }
    if (!impl_->check(impl_->create(bankPath.toUtf8().constData(), &impl_->session)))
        return false;

    impl_->output = std::make_unique<PianoAudioOutput>(device, format, impl_->session, impl_->render);
    if (!impl_->output->startPlayback())
    {
        impl_->close();
        impl_->error = trText("ui.piano.audio_unavailable");
        return false;
    }

    return true;
#else
    if (impl_->sampled.isOpen())
        return true;
    close();
    return impl_->checkSampled(impl_->sampled.setBackend(AudioBackend::SampledPiano) && impl_->sampled.open() &&
                               impl_->sampled.setProgram(0, 0) && impl_->sampled.setProgram(1, 0));
#endif
}

std::optional<std::uint64_t> PianoSession::noteOn(int midi, PianoHand hand)
{
    if (!impl_->ready())
        return std::nullopt;
    if (midi < 0 || midi > 127)
    {
        impl_->error = trText("messages.audio.invalid_sample_pitch");
        return std::nullopt;
    }
    if (impl_->recordingStart && impl_->notes.size() == MaximumScoreNotes)
    {
        impl_->error = trText("ui.editor.piano_take_too_long");
        return std::nullopt;
    }
    if (hand == PianoHand::Unspecified)
        hand = PianoHand::Right;
    const auto start = impl_->frame();
    std::uint64_t id = 0;
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    if (!impl_->silent)
    {
        const auto zone = hand == PianoHand::Left ? HP_MAIN : HP_RIGHT;
        if (!impl_->check(impl_->noteOn(impl_->session, zone, static_cast<std::uint32_t>(midi), 100, &id)))
            return std::nullopt;
    }
    else
        id = ++impl_->nextId;
#else
    const int channel = Impl::samplerChannel(hand);
    if (!impl_->silent && !impl_->checkSampled(impl_->sampled.noteOn(channel, midi, 100)))
        return std::nullopt;
    impl_->sustained[channel][midi] = false;
    id = ++impl_->nextId;
#endif
    impl_->keys.emplace(id, Impl::HeldKey{midi, hand, impl_->notes.size()});
    if (impl_->recordingStart)
        impl_->notes.push_back({midi, start, start, true, hand});
    return id;
}

bool PianoSession::noteOff(std::uint64_t id)
{
    const auto held = impl_->keys.find(id);
    if (held == impl_->keys.end())
        return impl_->ready();
    const auto key = held->second;
    if (impl_->recordingStart)
    {
        auto &note = impl_->notes[key.noteIndex];
        note.endFrame = impl_->frame();
        note.held = false;
    }
    impl_->keys.erase(held);
    if (impl_->silent)
        return true;
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    if (!impl_->session)
        return impl_->ready();
    const hp_result status = impl_->noteOff(impl_->session, id);
    return impl_->checkRelease(status == HP_NOT_FOUND ? HP_OK : status);
#else
    // The mouse and typing keys can share a single sampler pitch.
    if (std::ranges::any_of(impl_->keys, [&key](const auto &other)
                            { return other.second.midi == key.midi && other.second.hand == key.hand; }))
        return true;
    const int channel = Impl::samplerChannel(key.hand);
    if (impl_->pedalDown)
    {
        impl_->sustained[channel][key.midi] = true;
        return true;
    }
    return impl_->checkSampled(impl_->sampled.noteOff(channel, key.midi));
#endif
}

bool PianoSession::setPedal(bool down)
{
    if (!impl_->silent)
    {
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
        // Permit removing sustain even after device loss.
        if (!impl_->session)
            return impl_->ready();
        if (down && !impl_->ready())
            return false;
        const hp_result status = impl_->pedal(impl_->session, down);
        const bool accepted = down ? impl_->check(status) : impl_->checkRelease(status);
        if (!accepted)
            return false;
#else
        if (!impl_->ready())
            return false;
        if (!down)
        {
            for (int channel = 0; channel < 2; ++channel)
                for (int pitch = 0; pitch < 128; ++pitch)
                    if (impl_->sustained[channel][pitch] &&
                        !impl_->checkSampled(impl_->sampled.noteOff(channel, pitch)))
                        return false;
            impl_->sustained = {};
        }
#endif
    }
    impl_->pedalDown = down;
    return true;
}

bool PianoSession::allOff()
{
    impl_->releaseHeldNotes();
    impl_->keys.clear();
    impl_->pedalDown = false;
    if (impl_->silent)
        return true;
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    return impl_->session ? impl_->checkRelease(impl_->allOff(impl_->session)) : impl_->ready();
#else
    impl_->sustained = {};
    return impl_->ready() &&
           impl_->checkSampled(impl_->sampled.silenceChannel(0) && impl_->sampled.silenceChannel(1));
#endif
}

bool PianoSession::click(bool accent)
{
    if (!impl_->ready())
        return false;
    if (impl_->silent)
        return true;
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    impl_->output->click(accent);
#else
    const int pitch = accent ? 76 : 77;
    if (!impl_->stopClick() || !impl_->checkSampled(impl_->sampled.noteOn(9, pitch, accent ? 110 : 80)))
        return false;
    impl_->clickPitch = pitch;
    impl_->clickOff.start(35);
#endif
    return true;
}

bool PianoSession::beginTake()
{
    if (!impl_->ready())
        return false;
    if (impl_->recordingStart || !impl_->keys.empty() || impl_->pedalDown)
    {
        impl_->error = trText("ui.editor.piano_invalid_take");
        return false;
    }
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    if (!impl_->silent && !impl_->check(impl_->beginTake(impl_->session)))
        return false;
#endif
    impl_->notes.clear();
    impl_->error.clear();
    impl_->silentFrame.reset();
    impl_->recordingStart = Impl::Clock::now();
    return true;
}

std::vector<PianoRecordedNote> PianoSession::liveNotes() const
{
    if (!impl_->recordingStart)
        return {};
    auto snapshot = impl_->notes;
    const auto end = impl_->frame();
    for (const auto &[id, key] : impl_->keys)
        snapshot[key.noteIndex].endFrame = end;
    return snapshot;
}

std::optional<std::vector<PianoRecordedNote>> PianoSession::endTake()
{
    if (!impl_->recordingStart)
    {
        impl_->error = trText("ui.editor.piano_invalid_take");
        return std::nullopt;
    }
    impl_->releaseHeldNotes();
    impl_->recordingStart.reset();
#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
    if (!impl_->silent)
    {
        auto native = impl_->readNativeTake();
        if (native && native->size() >= impl_->notes.size())
        {
            impl_->notes.clear();
            return native;
        }
        // Each accepted key press has a matching SDK event. Keep one complete clock if any are missing.
        impl_->close();
        if (impl_->notes.empty())
            return std::nullopt;
        impl_->recoveredTake = true;
    }
#endif
    return std::exchange(impl_->notes, {});
}

#if defined(SINGLILT_PIANO_NATIVE) && SINGLILT_PIANO_NATIVE
std::optional<std::vector<PianoRecordedNote>> PianoSession::Impl::readNativeTake()
{
    hp_take *recording = nullptr;
    const hp_result status = endTake(session, &recording);
    if (!check(status))
        return std::nullopt;
    const std::unique_ptr<hp_take, decltype(&hp_take_free)> take(recording, free);

    std::vector<PianoRecordedNote> captured;
    std::unordered_map<std::uint64_t, std::size_t> active;
    std::array<hp_event, 128> events;
    const auto eventCount = count(take.get());
    for (std::uint32_t first = 0; first < eventCount;)
    {
        const auto copied = read(take.get(), first, events.data(), static_cast<std::uint32_t>(events.size()));
        if (copied == 0)
        {
            check(HP_INTERNAL_ERROR);
            return std::nullopt;
        }
        for (std::uint32_t i = 0; i < copied; ++i)
        {
            const hp_event &event = events[i];
            if (event.type == HP_KEY_DOWN)
            {
                active.emplace(event.note_id, captured.size());
                const auto hand = event.zone == HP_RIGHT ? PianoHand::Right : PianoHand::Left;
                captured.push_back({static_cast<int>(event.midi_note), event.frame, event.frame, false, hand});
            }
            else if (event.type == HP_KEY_UP)
            {
                // Sustain affects audible release, not the length of the physical key press.
                const auto note = active.find(event.note_id);
                if (note != active.end())
                {
                    captured[note->second].endFrame = event.frame;
                    active.erase(note);
                }
            }
        }
        first += copied;
    }
    if (!active.empty())
    {
        check(HP_INTERNAL_ERROR);
        return std::nullopt;
    }
    return captured;
}

bool PianoSession::attachNativeRecorderForCheck(bool startRecording)
{
    if (!impl_->silent || !impl_->recordingStart)
        return false;
    const QDir directory(QDir(QCoreApplication::applicationDirPath()).filePath("piano"));
    if (!impl_->bind(directory) || impl_->create(nullptr, &impl_->session) != HP_OK)
        return false;
    impl_->silent = false;
    return !startRecording || impl_->beginTake(impl_->session) == HP_OK;
}

bool PianoSession::prepareInterruptedTakeForCheck(bool twoHandUnison)
{
    if (!openSilentForCheck() || !beginTake() || !attachNativeRecorderForCheck(true))
        return false;
    std::uint64_t firstId = 0, secondId = 0;
    if (impl_->noteOn(impl_->session, HP_RIGHT, 60, 100, &firstId) != HP_OK)
        return false;
    if (twoHandUnison && impl_->noteOn(impl_->session, HP_MAIN, 60, 100, &secondId) != HP_OK)
        return false;
    if (impl_->render(impl_->session, nullptr, 24000) != HP_OK || impl_->noteOff(impl_->session, firstId) != HP_OK)
        return false;
    if (!twoHandUnison && impl_->noteOn(impl_->session, HP_RIGHT, 62, 100, &secondId) != HP_OK)
        return false;
    // The SDK closes the second key at the final frame.
    return impl_->render(impl_->session, nullptr, 12000) == HP_OK && audioInterrupted();
}
#endif
} // namespace singlilt
