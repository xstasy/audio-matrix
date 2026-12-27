#include "visual_art.h"
#include <QBuffer>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <sys/stat.h>

namespace {
QUrl artwork(QColor color, int width = 32, int height = 32) {
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(color);
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QUrl::fromEncoded("data:image/png;base64," + buffer.data().toBase64());
}
} // namespace

class VisualArtTest : public QObject {
    Q_OBJECT

  private slots:
    void localAndRepeated() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("Album cover.jpg");
        QImage source(800, 400, QImage::Format_RGB32);
        source.fill(Qt::blue);
        QVERIFY(source.save(path));
        Viz::CoverArt art;
        QSignalSpy changes(&art, &Viz::CoverArt::changed);
        art.setUrl(QUrl::fromLocalFile(path));
        QTRY_COMPARE(art.image().size(), QSize(384, 192));
        QCOMPARE(changes.count(), 1);
        QVERIFY(QFile::remove(path));
        art.setUrl(QUrl::fromLocalFile(path));
        QCOMPARE(art.image().size(), QSize(384, 192));
        QCOMPARE(changes.count(), 1);
        art.setUrl({});
        QVERIFY(art.image().isNull());
        QCOMPARE(changes.count(), 2);
    }

    void latestOnly() {
        Viz::CoverArt art;
        QSignalSpy changes(&art, &Viz::CoverArt::changed);
        const auto red = artwork(Qt::red);
        const auto blue = artwork(Qt::blue);
        for (int i = 0; i < 40; ++i)
            art.setUrl(i % 2 ? red : blue);
        art.setUrl(artwork(Qt::green));
        QTRY_VERIFY(!art.image().isNull());
        QCOMPARE(art.image().pixelColor(0, 0), QColor(Qt::green));
        QCOMPARE(changes.count(), 1);
        art.setUrl(red);
        art.setUrl({});
        QVERIFY(QThreadPool::globalInstance()->waitForDone(2000));
        QCoreApplication::processEvents();
        QVERIFY(art.image().isNull());
        QCOMPARE(changes.count(), 2);
    }

    void invalidSources() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto pipe = dir.filePath("fifo");
        QVERIFY(::mkfifo(QFile::encodeName(pipe).constData(), 0600) == 0);
        QFile oversized(dir.filePath("huge.png"));
        QVERIFY(oversized.open(QIODevice::WriteOnly));
        QVERIFY(oversized.resize(9 * 1024 * 1024));
        oversized.close();
        QList<QUrl> inputs{QUrl::fromLocalFile(pipe), QUrl::fromLocalFile(oversized.fileName()),
                           QUrl("file://elsewhere/path.png"), QUrl("file:relative.png"),
                           QUrl("http://127.0.0.1/file.jpg"), QUrl("https://127.0.0.1/file.jpg"),
                           QUrl("https://[::1]/file.jpg"), QUrl("https://user:password@127.0.0.1/file.jpg"),
                           QUrl("data:image/png;base64,not-base64!"), artwork(Qt::red, 9000, 1),
                           QUrl::fromEncoded("data:image/png;base64," +
                                             QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='32' "
                                                        "height='32'><rect width='32' height='32'/></svg>")
                                                 .toBase64())};
        for (const auto &input : inputs) {
            Viz::CoverArt art;
            QSignalSpy changes(&art, &Viz::CoverArt::changed);
            art.setUrl(input);
            QVERIFY(QThreadPool::globalInstance()->waitForDone(2000));
            QCoreApplication::processEvents();
            QVERIFY(art.image().isNull());
            QCOMPARE(changes.count(), 0);
        }
    }
};

QTEST_GUILESS_MAIN(VisualArtTest)
#include "visual_art.moc"
