// Numbered-score brace recognition, cloud decoding and JPP round trips.
// Copyright (c) 2026 Herbert Yeung
// Author: Herbert Yeung
// SPDX-License-Identifier: MIT

#include "domain/NumberedPerformance.h"
#include "i18n/LanguageManager.h"
#include "platform/RuntimePaths.h"
#include "recognition/CloudRecognizer.h"
#include "recognition/WindowsOcr.h"
#include "storage/ProjectStore.h"
#include "ui/NotationRenderer.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>

// Supply deterministic digit OCR boxes; grouping still reads the actual raster.
namespace singlilt
{
OcrText recognizeText(const QImage &image, const QString &)
{
    OcrText result;
    if (image.size() != QSize(700, 600))
        return result;
    for (const int baseline : {130, 240, 400, 510})
        for (int i = 0; i < 8; ++i)
        {
            int left = image.width(), right = -1, top = image.height(), bottom = -1;
            for (int y = baseline - 29; y <= baseline && y < image.height(); ++y)
                for (int x = 110 + i * 65; x < 138 + i * 65 && x < image.width(); ++x)
                    if (qGray(image.pixel(x, y)) < 128)
                    {
                        left = std::min(left, x);
                        right = std::max(right, x);
                        top = std::min(top, y);
                        bottom = std::max(bottom, y);
                    }
            if (right >= left)
                result.words.push_back({QString::number(i % 7 + 1),
                                        QRectF(QPoint(left, top), QSize(right - left + 1, bottom - top + 1)), 0});
        }
    return result;
}
} // namespace singlilt

namespace
{
void check(bool passed, const char *message)
{
    if (!passed)
        throw std::runtime_error(message);
}

void checkPrintedAccidentals()
{
    using namespace singlilt;
    for (const int accidental : {0, 1, -1})
    {
        Score score;
        for (int i = 0; i < 16; ++i)
        {
            Note note;
            note.id = i;
            note.degree = i % 4 + 1;
            note.accidental = i == 7 ? accidental : 0;
            score.notes.push_back(note);
        }
        const auto rendered = renderNumberedScore(score);
        // Leave enough page height for the OCR-free printed-digit detector.
        QImage page(rendered.width(), 900, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter(&page).drawImage(0, 0, rendered);
        const auto recognized = LocalRecognizer::recognize(page, "printed.png");
        check(recognized.score.notes.size() == 16, "An accidental must not add or remove a digit");
        std::cout << "Written alteration " << accidental << ", recognized MIDI "
                  << midiPitch(recognized.score.notes[7], 0) << ", confidence "
                  << recognized.score.notes[7].confidence.value_or(1.0) << '\n';
        for (std::size_t i = 0; i < score.notes.size(); ++i)
        {
            const auto &note = recognized.score.notes[i];
            check(note.degree == score.notes[i].degree && note.durationTicks == TicksPerQuarter &&
                      note.octave == 0,
                  "Printed marks must preserve the surrounding digits, rhythm and octave");
            if (i == 7 && accidental != 0)
            {
                if (note.accidental != accidental || note.confidence >= NumberedReviewThreshold)
                {
                    const auto &digit = note.source;
                    std::cerr << "Printed mark and digit: " << digit.width << 'x' << digit.height << '\n';
                    for (int y = int(digit.y) - 6; y < digit.y + digit.height; ++y)
                    {
                        for (int x = int(digit.x) - 24; x < digit.x + digit.width; ++x)
                            std::cerr << "##+."[qGray(page.pixel(x, y)) / 64];
                        std::cerr << '\n';
                    }
                }
                check(midiPitch(note, 0) == 65 + accidental && note.confidence < NumberedReviewThreshold,
                      "A printed sharp or flat must sound correctly and be flagged for review");
                check(recognized.warnings.contains(trText("messages.recognition.accidentals")),
                      "Explain the limits of local accidental recognition");
            }
            else
                check(note.accidental == 0 && note.confidence >= NumberedReviewThreshold,
                      "Plain printed notes must stay unaltered and out of the review queue");
        }
        if (accidental == 1)
        {
            // Simulate an antialiased sharp whose thin stems break at the page threshold.
            const auto &box = score.notes[7].source;
            const QRect area(int(box.x) - 20, int(box.y), 19, int(box.height));
            QRect ink;
            for (int y = area.top(); y <= area.bottom(); ++y)
                for (int x = area.left(); x <= area.right(); ++x)
                    if (qGray(page.pixel(x, y)) < 160)
                        ink |= QRect(x, y, 1, 1);
            check(ink.isValid(), "The printed fixture must contain a sharp");
            for (int x = ink.left(); x <= ink.right(); ++x)
                if (qGray(page.pixel(x, ink.center().y())) < 160)
                    page.setPixel(x, ink.center().y(), qRgb(175, 175, 175));
            const auto faint = LocalRecognizer::recognize(page, "faint-sharp.png");
            check(faint.score.notes.size() == 16 && midiPitch(faint.score.notes[7], 0) == 66 &&
                      faint.score.notes[7].confidence < NumberedReviewThreshold,
                  "A sharp with faint stems must stay audible and flagged for review");
        }
    }
}

// Synthetic single-voice pages measure recognition independently of repeat expansion and OCR services.
void checkPrintedPages()
{
    using namespace singlilt;
    std::mt19937 random(20261212);
    for (const std::string group : {"clean", "resized", "eighths"})
    {
        int expected = 0, detected = 0, matches = 0, unflaggedErrors = 0;
        for (int page = 0; page < 10; ++page)
        {
            Score original;
            for (int beat = 0; beat < 48; ++beat)
            {
                const int count = group == "eighths" && random() % 2 ? 2 : 1;
                for (int i = 0; i < count; ++i)
                {
                    Note note;
                    note.id = int(original.notes.size());
                    note.degree = 1 + int(random() % 7);
                    note.durationTicks = TicksPerQuarter / count;
                    original.notes.push_back(note);
                }
            }
            const auto rendered = renderNumberedScore(original);
            QImage image(rendered.width(), std::max(rendered.height(), 900), QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter(&image).drawImage(0, 0, rendered);
            if (group == "resized")
                image = image.scaledToWidth(image.width() * 3 / 4, Qt::SmoothTransformation);
            const auto result = LocalRecognizer::recognize(image, "synthetic.png");
            const auto reference = buildTimeline(original);
            const auto actual = buildTimeline(result.score);
            check(reference.valid() && actual.valid() && !result.staffPerformance,
                  "A printed single melody needs a playable single-voice timeline");
            expected += int(reference.events.size());
            detected += int(actual.events.size());
            auto target = reference.events.begin();
            for (const auto &event : actual.events)
            {
                while (target != reference.events.end() && target->startTick < event.startTick)
                    ++target;
                if (target != reference.events.end() && target->startTick == event.startTick &&
                    target->durationTicks == event.durationTicks && target->midiPitch == event.midiPitch)
                {
                    ++matches;
                    ++target;
                }
                else if (result.score.notes[event.sourceNoteIndex].confidence >= NumberedReviewThreshold)
                    ++unflaggedErrors;
            }
        }
        const double f1 = 2.0 * matches / (expected + detected);
        std::cout << "Synthetic " << group << " pages=10 expected=" << expected << " detected=" << detected
                  << " matched=" << matches << " unflagged=" << unflaggedErrors << " F1=" << f1 << '\n';
        check(unflaggedErrors == 0, "Incorrect numbered events must be flagged for review");
        check(f1 >= 0.95, "Synthetic numbered notation event F1 fell below 95 percent");
    }
}

QImage scoreImage(bool brace, bool splitBrace = false)
{
    QImage image(700, 600, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setPen(QPen(Qt::black, 2));
    QFont font("Times New Roman");
    font.setPixelSize(26);
    font.setBold(true);
    painter.setFont(font);
    for (const int baseline : {130, 240, 400, 510})
    {
        for (int i = 0; i < 8; ++i)
            painter.drawText(110 + i * 65, baseline, QString::number(i % 7 + 1));
        for (const int x : {80, 350, 640})
            painter.drawLine(x, baseline - 30, x, baseline + 12);
    }
    if (brace)
        for (const int top : {100, 370})
        {
            QPainterPath upper;
            upper.moveTo(67, top);
            upper.cubicTo(48, top + 12, 70, top + 55, 55, top + 65);
            painter.drawPath(upper);
            QPainterPath lower;
            lower.moveTo(55, top + (splitBrace ? 74 : 65));
            lower.cubicTo(70, top + 85, 48, top + 130, 67, top + 142);
            painter.drawPath(lower);
        }
    // A vertically stacked left-hand pitch shares the lower digit's onset.
    if (brace)
        painter.drawText(110, 210, "5");
    return image;
}

void checkRhythmAndVoices()
{
    using namespace singlilt;
    auto image = scoreImage(true);
    {
        QPainter painter(&image);
        painter.setPen(QPen(Qt::black, 2));
        // Eighth, quarter, eighth against straight quarters in the lower voice.
        for (int x : {110, 240})
            painter.drawLine(x, 134, x + 15, 134);
        painter.drawLine(370, 134, 515, 134);
        painter.drawLine(376, 94, 431, 94);
        painter.drawLine(452, 94, 506, 94);
        QFont font("Times New Roman");
        font.setPixelSize(16);
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(QRect(432, 83, 19, 22), Qt::AlignCenter, "3");
    }
    const auto result = LocalRecognizer::recognize(image, "syncopation-triplet.png");
    check(result.staffPerformance && result.score.notes.size() >= 8, "Recognize two rhythmic voices");
    const auto &notes = result.score.notes;
    check(notes[0].durationTicks == 240 && notes[1].durationTicks == 480 && notes[2].durationTicks == 240,
          "Syncopation starts the sustained note on the offbeat");
    const auto &parts = result.staffPerformance->notes;
    for (int i = 0; i < 3; ++i)
        check(std::ranges::any_of(
                  parts, [i](const auto &n)
                  { return n.staff == 1 && n.startTick == 1920 + i * 160 && n.durationTicks == 160; }),
              "Three bracketed eighths occupy exactly one quarter");
    check(std::ranges::any_of(parts, [](const auto &n)
                              { return n.staff == 2 && n.startTick == 1920 && n.durationTicks == 480; }),
          "The second voice keeps its own rhythm on the shared barline");
    check(std::ranges::all_of(parts, [](const auto &n) { return n.confidence.has_value(); }),
          "Both hands retain template match confidence");
}

void checkReadOnlyReview()
{
    using namespace singlilt;
    Score guide;
    Note upper;
    upper.source = {100, 50, 12, 20};
    Note lower = upper;
    lower.id = 1;
    lower.line = 1;
    lower.source.y = 100;
    lower.confidence = .68;
    guide.notes = {upper, lower};
    std::vector<int> readOnlyMeasures;
    const auto performance = buildNumberedPerformance(guide, {{0, 1, {}}}, &readOnlyMeasures);
    check(performance.notes.size() == 2 && performance.notes[1].sourceNoteIndex == -1 && guide.notes.size() == 1 &&
              !needsReview(guide.notes.front().confidence) && readOnlyMeasures == std::vector<int>{0},
          "An uncertain lower-hand sound belongs to the read-only measure list, not the editable guide");

    auto image = scoreImage(true);
    {
        QPainter painter(&image);
        painter.setPen(QPen(Qt::black, 1));
        // A small sharp immediately before the fourth digit of the lower row.
        painter.drawLine(295, 223, 295, 232);
        painter.drawLine(299, 222, 299, 231);
        painter.drawLine(293, 226, 301, 224);
        painter.drawLine(293, 230, 301, 228);
    }
    const auto recognized = LocalRecognizer::recognize(image, "lower.png");
    check(recognized.staffPerformance && recognized.staffPerformance->notes.size() == 33 &&
              recognized.score.notes.size() == 16,
          "A lower-hand mark must not change the guide or add a sound");
    check(recognized.warnings.contains(trText("messages.recognition.read_only_review").arg(1).arg(1)) &&
              !recognized.warnings.contains(trText("messages.recognition.uncertain_notes").arg(1)),
          "A read-only lower note must point to its measure without claiming an editable review item");
}

void servePayload(QTcpServer &server, const QJsonObject &payload)
{
    const auto body =
        QJsonDocument(
            QJsonObject{{"choices",
                         QJsonArray{QJsonObject{
                             {"finish_reason", "stop"},
                             {"message", QJsonObject{{"content", QString::fromUtf8(QJsonDocument(payload).toJson(
                                                                     QJsonDocument::Compact))}}}}}}})
            .toJson(QJsonDocument::Compact);
    QObject::connect(&server, &QTcpServer::newConnection, &server,
                     [&server, body]
                     {
                         auto *socket = server.nextPendingConnection();
                         QObject::connect(
                             socket, &QTcpSocket::readyRead, socket,
                             [socket, body]
                             {
                                 auto request = socket->property("request").toByteArray();
                                 request += socket->readAll();
                                 socket->setProperty("request", request);
                                 const int headerEnd = request.indexOf("\r\n\r\n");
                                 if (headerEnd < 0)
                                     return;
                                 int length = 0;
                                 for (const auto &line : request.left(headerEnd).split('\n'))
                                     if (line.toLower().startsWith("content-length:"))
                                         length = line.mid(15).trimmed().toInt();
                                 if (request.size() < headerEnd + 4 + length)
                                     return;
                                 socket->write(
                                     "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                     QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                                 socket->disconnectFromHost();
                             });
                     });
}

singlilt::RecognitionResult cloudResult(const QImage &image, const QJsonObject &payload)
{
    QTcpServer server;
    check(server.listen(QHostAddress::LocalHost), "Mock vision endpoint must start");
    servePayload(server, payload);
    singlilt::VisionConfig config;
    config.endpoint = QString("http://127.0.0.1:%1/v1/chat/completions").arg(server.serverPort());
    config.model = "fixture";
    config.apiKey = "fixture";
    config.timeoutSeconds = 30;
    return singlilt::recognizeCloud(image, "synthetic.png", config);
}

singlilt::Project cliResult(const QString &executable, const QImage &image, const QJsonObject &payload)
{
    QTcpServer server;
    check(server.listen(QHostAddress::LocalHost), "CLI vision endpoint must start");
    servePayload(server, payload);
    QTemporaryDir temporary;
    check(temporary.isValid(), "CLI fixture directory must exist");
    const auto input = temporary.filePath("single-hand.png");
    const auto output = temporary.filePath("single-hand.jpp");
    check(image.save(input), "CLI fixture image must save");
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("OPENAI_API_KEY", "fixture");
#ifdef Q_OS_MACOS
    // The child uses deployed Qt; inheriting this test's Homebrew plugins loads two Qt copies.
    environment.remove("QT_PLUGIN_PATH");
    environment.remove("QT_QPA_PLATFORM_PLUGIN_PATH");
    environment.insert("QT_QPA_PLATFORM", "cocoa");
#else
    environment.insert("QT_PLUGIN_PATH", QCoreApplication::libraryPaths().join(QDir::listSeparator()));
#endif
    process.setProcessEnvironment(environment);
    QEventLoop loop;
    QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, &QEventLoop::quit);
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop,
                     [&]
                     {
                         process.kill();
                         loop.quit();
                     });
    QFile report(output + ".json");
    process.start(executable, {"--recognize", input, "--report", report.fileName(), "--vision-endpoint",
                               QString("http://127.0.0.1:%1/v1/chat/completions").arg(server.serverPort()),
                               "--vision-model", "fixture", "--out", output, "--language", "en_US"});
    deadline.start(30000);
    loop.exec();
    if (process.state() != QProcess::NotRunning)
    {
        process.kill();
        process.waitForFinished(5000);
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        std::cerr << "CLI stderr: " << process.readAllStandardError().toStdString()
                  << " CLI stdout: " << process.readAllStandardOutput().toStdString() << '\n';
    check(process.state() == QProcess::NotRunning && process.exitStatus() == QProcess::NormalExit &&
              process.exitCode() == 0,
          "CLI recognition must accept the single-hand fixture");
    const auto project = singlilt::loadProject(output);
    check(report.open(QIODevice::ReadOnly), "Read CLI recognition report");
    const auto values = QJsonDocument::fromJson(report.readAll()).object().value("confidence").toArray();
    check(values.size() == int(project.score.notes.size()), "CLI reports confidence for every guide note");
    for (int i = 0; i < values.size(); ++i)
        check(values[i].toDouble(-1) == project.score.notes[std::size_t(i)].confidence.value_or(1.0),
              "CLI confidence order matches JPP guide order");
    return project;
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication application(argc, argv);
    using namespace singlilt;
    try
    {
        check(argc > 1, "The recognition regression requires the application executable argument");
        {
            LanguageManager languages(
                runtimeResourceDirectory(QFileInfo(QString::fromLocal8Bit(argv[1])).absolutePath()) + "/language");
            check(languages.setLanguage("en_US"), "Load recognition warning translations");
            checkPrintedAccidentals();
            checkPrintedPages();
            checkReadOnlyReview();
            checkRhythmAndVoices();
        }
        const auto plain = LocalRecognizer::recognize(scoreImage(false), "plain.png");
        std::cout << "Plain notes=" << plain.score.notes.size() << " polyphony=" << bool(plain.staffPerformance)
                  << '\n';
        check(!plain.staffPerformance && plain.score.notes.size() == 32,
              "Unbraced lines and straight barlines must remain sequential");
        const auto image = scoreImage(true);
        const auto braced = LocalRecognizer::recognize(image, "braced.png");
        check(braced.staffPerformance.has_value(), "A curved brace must produce a polyphonic performance");
        const auto &performance = *braced.staffPerformance;
        check(performance.durationTicks == 7680 && braced.score.notes.size() == 16 &&
                  performance.notes.size() == 33,
              "Two braced systems must play in parallel and retain a stacked chord pitch");
        const auto lower = std::find_if(performance.notes.begin(), performance.notes.end(),
                                        [](const StaffPerformanceNote &note) { return note.staff == 2; });
        check(lower != performance.notes.end() && performance.notes[0].startTick == lower->startTick,
              "The two hands must start together");
        const auto split = LocalRecognizer::recognize(scoreImage(true, true), "split.png");
        check(split.staffPerformance && split.staffPerformance->durationTicks == performance.durationTicks,
              "A small raster gap must not disconnect a brace's two halves");
        Project project{braced.score, image, braced.warnings};
        project.staffPerformance = performance;
        project.practiceMix.accompanimentEnabled = true;
        QTemporaryDir temporary;
        check(temporary.isValid(), "Temporary JPP directory must exist");
        const auto path = temporary.filePath("two-hands.jpp");
        saveProject(path, project);
        const auto reopened = loadProject(path);
        check(reopened.score.notes.front().confidence == braced.score.notes.front().confidence &&
                  reopened.score.notes.front().confidence.has_value(),
              "JPP preserves guide confidence");
        auto oldGuide = braced.score;
        auto oldPerformance = performance;
        const auto linked =
            std::ranges::find_if(oldPerformance.notes, [](const auto &note) { return note.sourceNoteIndex >= 0; });
        check(linked != oldPerformance.notes.end(), "Fixture has a linked performance note");
        const auto position = std::size_t(linked - oldPerformance.notes.begin());
        oldGuide.notes[std::size_t(linked->sourceNoteIndex)].confidence = 0.5;
        linked->confidence.reset();
        const auto restored = staffPerformanceFromJson(staffPerformanceToJson(oldPerformance), oldGuide);
        check(restored.notes[position].confidence == 0.5, "Legacy guide-only review flags survive loading");
        linked->confidence = 1.0;
        const auto confirmed = staffPerformanceFromJson(staffPerformanceToJson(oldPerformance), oldGuide);
        check(!needsReview(confirmed.notes[position].confidence), "Explicit staff confirmation takes precedence");
        auto legacy = scoreToJson(braced.score);
        auto entries = legacy.value("notes").toArray();
        auto entry = entries.first().toObject();
        entry.remove("confidence");
        entries[0] = entry;
        legacy.insert("notes", entries);
        const auto migrated = scoreFromJson(legacy);
        check(!needsReview(migrated.notes.front().confidence), "Missing confidence defaults to confirmed");
        check(reopened.notationStyle == NotationStyle::Numbered && reopened.practiceMix.accompanimentEnabled &&
                  reopened.staffPerformance &&
                  staffPerformanceToJson(*reopened.staffPerformance) == staffPerformanceToJson(performance),
              "JPP round trip must retain both hands and the numbered view");
        auto replacement = project.score.notes[0];
        replacement.degree = 6;
        replacement.durationTicks /= 2;
        replacement.verseLyrics = {"corrected"};
        auto correction = correctedNumberedGuide(project.score, *project.staffPerformance, 0, replacement);
        project.score = std::move(correction.score);
        project.staffPerformance = std::move(correction.performance);
        saveProject(path, project);
        const auto reopenedEdit = loadProject(path);
        check(reopenedEdit.notationStyle == NotationStyle::Numbered && reopenedEdit.score.notes[0].degree == 6 &&
                  reopenedEdit.score.notes[0].verseLyrics[0] == "corrected" && reopenedEdit.staffPerformance &&
                  std::any_of(reopenedEdit.staffPerformance->notes.begin(),
                              reopenedEdit.staffPerformance->notes.end(),
                              [](const StaffPerformanceNote &note) { return note.staff == 2; }) &&
                  buildStaffPerformancePlan(reopenedEdit.score, buildTimeline(reopenedEdit.score),
                                            *reopenedEdit.staffPerformance)
                      .valid(),
              "Edited numbered guide and synchronized performance survive JPP save/reload");
        auto timedProject = project;
        timedProject.score.keyChanges = {{480, 2, -1}};
        for (auto &note : timedProject.staffPerformance->notes)
            if (note.startTick >= 480)
                note.midiPitch += 2;
        timedProject.staffPerformance->timingFingerprint = staffTimingFingerprint(timedProject.score);
        saveProject(path, timedProject);
        const auto reopenedKey = loadProject(path);
        check(reopenedKey.score.keyChanges.size() == 1 && reopenedKey.score.keyChanges[0].startTick == 480 &&
                  reopenedKey.score.keyChanges[0].tonic == 2 &&
                  reopenedKey.score.keyChanges[0].sourceNoteIndex == -1 &&
                  staffPerformanceToJson(*reopenedKey.staffPerformance) ==
                      staffPerformanceToJson(*timedProject.staffPerformance) &&
                  buildStaffPerformancePlan(reopenedKey.score, buildTimeline(reopenedKey.score),
                                            *reopenedKey.staffPerformance)
                      .valid(),
              "JPP preserves independently timed key changes and their performed pitches");
        auto badPickup = scoreToJson(timedProject.score);
        badPickup.insert("pickupTicks", ticksPerBar(timedProject.score));
        bool invalidPickup = false;
        try
        {
            scoreFromJson(badPickup);
        }
        catch (const std::runtime_error &error)
        {
            invalidPickup = error.what() == trText("ui.editor.invalid_structure").toStdString();
        }
        check(invalidPickup, "Reject a full bar encoded as a pickup");
        auto duplicateKeyJson = scoreToJson(timedProject.score);
        duplicateKeyJson.insert(
            "keyChanges", QJsonArray{QJsonObject{{"startTick", 480}, {"tonic", 2}, {"sourceNoteIndex", -1}},
                                     QJsonObject{{"startTick", 480}, {"tonic", 2}, {"sourceNoteIndex", -1}}});
        check(buildTimeline(scoreFromJson(duplicateKeyJson)).valid(),
              "Cloud JSON accepts agreeing same-tick key changes");
        for (const QJsonValue invalidTick :
             {QJsonValue(-1), QJsonValue(1.5), QJsonValue(1000000001), QJsonValue("bad")})
        {
            auto badKeyJson = duplicateKeyJson;
            badKeyJson.insert("keyChanges", QJsonArray{QJsonObject{{"startTick", invalidTick}, {"tonic", 2}}});
            bool keySpecific = false;
            try
            {
                scoreFromJson(badKeyJson);
            }
            catch (const std::runtime_error &error)
            {
                keySpecific = error.what() == trText("messages.domain.key_change_range").toStdString();
            }
            check(keySpecific, "Invalid key-change ticks report the key-specific error");
        }
        auto payload = scoreToJson(braced.score);
        payload.insert("numberedLayout", "braced");
        payload.insert("staffPerformance", staffPerformanceToJson(performance));
        const auto cloud = cloudResult(image, payload);
        check(!cloud.staffNotation && cloud.staffPerformance &&
                  cloud.staffPerformance->notes.size() == performance.notes.size(),
              "Numbered cloud recognition must not discard a valid performance");
        auto missingMeasures = payload;
        missingMeasures.remove("writtenMeasures");
        bool rejectedMissingMeasures = false;
        try
        {
            cloudResult(image, missingMeasures);
        }
        catch (const std::runtime_error &)
        {
            rejectedMissingMeasures = true;
        }
        check(rejectedMissingMeasures, "Editable numbered cloud performances require written measure boundaries");
        auto unlinked = staffPerformanceToJson(performance);
        auto unlinkedNotes = unlinked.value("notes").toArray();
        auto unlinkedNote = unlinkedNotes[0].toObject();
        unlinkedNote.insert("sourceNoteIndex", -1);
        unlinkedNotes[0] = unlinkedNote;
        unlinked.insert("notes", unlinkedNotes);
        auto unlinkedPayload = payload;
        unlinkedPayload.insert("staffPerformance", unlinked);
        bool rejectedGuideLink = false;
        try
        {
            cloudResult(image, unlinkedPayload);
        }
        catch (const std::runtime_error &)
        {
            rejectedGuideLink = true;
        }
        check(rejectedGuideLink,
              "Numbered cloud parts require one correctly linked primary event per sounding guide note");
        for (const QString layout : {QString("braced"), QString("polyphonic"), QString("missing")})
        {
            auto incomplete = scoreToJson(braced.score);
            if (layout != "missing")
                incomplete.insert("numberedLayout", layout);
            bool rejectedMissingParts = false;
            try
            {
                cloudResult(image, incomplete);
            }
            catch (const std::runtime_error &)
            {
                rejectedMissingParts = true;
            }
            check(rejectedMissingParts,
                  "Undeclared layout or declared polyphony without performance must be rejected");
        }
        auto single = performance;
        single.staffCount = 1;
        std::erase_if(single.notes, [](const StaffPerformanceNote &note) { return note.staff != 1; });
        auto singlePayload = scoreToJson(braced.score);
        singlePayload.insert("numberedLayout", "single");
        singlePayload.insert("staffPerformance", staffPerformanceToJson(single));
        const auto cli = cliResult(QString::fromLocal8Bit(argv[1]), image, singlePayload);
        check(cli.staffPerformance && cli.staffPerformance->staffCount == 1 &&
                  !cli.practiceMix.accompanimentEnabled,
              "CLI single-hand recognition must keep the other-hand mix disabled");
        auto invalid = staffPerformanceToJson(performance);
        auto notes = invalid.value("notes").toArray();
        auto note = notes[0].toObject();
        note.insert("bbox", QJsonArray{10000, 0, 20, 20});
        notes[0] = note;
        invalid.insert("notes", notes);
        payload.insert("staffPerformance", invalid);
        bool rejected = false;
        try
        {
            cloudResult(image, payload);
        }
        catch (const std::runtime_error &)
        {
            rejected = true;
        }
        check(rejected, "Cloud performance anchors outside the image must be rejected");
        std::cout << "PASS numbered braces, chords, JPP round trip and cloud decoding\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "FAIL numbered recognition: " << error.what() << '\n';
        return 1;
    }
}
