// Checks playback through Qt Multimedia without the UI.
//
// Usage: play_test <audio-file> [--buffer]
// --buffer checks decoded audio on the FFmpeg backend without an audio device.

#include <QApplication>
#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QAudioOutput>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTextStream out(stdout);
    const auto args = app.arguments();
    const bool requireBuffer = args.size() == 3 && args.at(2) == QStringLiteral("--buffer");
    if (args.size() != 2 && !requireBuffer) {
        out << "usage: play_test <file> [--buffer]\n";
        return 2;
    }
    QAudioOutput audio;
    QAudioBufferOutput buffers;
    QMediaPlayer player;
    if (requireBuffer) {
        player.setAudioBufferOutput(&buffers);
        QObject::connect(&buffers, &QAudioBufferOutput::audioBufferReceived, [&](const QAudioBuffer& buffer) {
            if (buffer.isValid() && buffer.frameCount() > 0) {
                out << "Decoded " << buffer.frameCount() << " frames at " << buffer.format().sampleRate() << " Hz\n";
                app.exit(0);
            }
        });
    } else {
        audio.setVolume(0.0f);
        player.setAudioOutput(&audio);
        QObject::connect(&player, &QMediaPlayer::positionChanged, [&](qint64 position) {
            if (position >= 250 && player.playbackState() == QMediaPlayer::PlayingState) {
                out << "Playback reached " << position << " ms\n";
                app.exit(0);
            }
        });
    }
    QObject::connect(&player, &QMediaPlayer::errorOccurred, [&](QMediaPlayer::Error, const QString& e) {
        out << "error: " << e << '\n';
        app.exit(1);
    });
    QTimer::singleShot(0, [&] {
        player.setSource(QUrl::fromLocalFile(QFileInfo(args.at(1)).absoluteFilePath()));
        player.play();
    });
    QTimer::singleShot(10000, [&] {
        out << "Timed out at " << player.position() << " ms (status " << player.mediaStatus() << ")\n";
        app.exit(1);
    });
    return app.exec();
}
