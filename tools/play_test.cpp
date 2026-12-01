// Plays a file through Qt Multimedia for a few seconds and reports what
// happened. Checks that playback works (plugins, codecs) without the UI.
//
// Usage: play_test <audio-file>

#include <QApplication>
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTextStream out(stdout);
    if (argc < 2) {
        out << "usage: play_test <file>\n";
        return 2;
    }
    QMediaPlayer player;
    QAudioOutput audio;
    audio.setVolume(0.0f);  // silent test
    player.setAudioOutput(&audio);
    QObject::connect(&player, &QMediaPlayer::errorOccurred, [&](QMediaPlayer::Error, const QString& e) {
        out << "error: " << e << '\n';
        out.flush();
    });
    player.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
    player.play();
    QTimer::singleShot(2500, [&] {
        out << "state=" << player.playbackState() << " status=" << player.mediaStatus()
            << " position=" << player.position() << "ms duration=" << player.duration() << "ms\n";
        app.quit();
    });
    return app.exec();
}
