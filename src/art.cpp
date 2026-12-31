#include "art.h"
#include "backend.h"

#include <QBuffer>
#include <QColor>
#include <QFile>
#include <QFutureWatcher>
#include <QIcon>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QtConcurrentRun>
#include <array>
#ifdef Q_OS_WIN
#include "windows/apps.h"
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
constexpr int limit = 4 * 1024 * 1024;

#ifdef Q_OS_WIN
QByteArray readCover(const QString &) { return {}; } // Windows hands covers over in memory.
#else
QByteArray readCover(const QString &path)
{
    const auto name = QFile::encodeName(path);
    struct stat status {};
    if (::stat(name.constData(), &status) || !S_ISREG(status.st_mode) || status.st_size > limit)
        return {};
    // Recheck the opened descriptor: never block on a FIFO swapped in after stat.
    const int fd = ::open(name.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    if (fd < 0)
        return {};
    QFile file;
    if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return {};
    }
    if (::fstat(fd, &status) || !S_ISREG(status.st_mode) || status.st_size > limit)
        return {};
    return file.read(limit + 1);
}
#endif

// The color that stands out, not the most common one: that is usually a black,
// white or grey background. Returns the background only for colorless covers.
QColor coverTint(const QImage &image)
{
    constexpr int hues = 36;
    struct Sum { double weight = 0, red = 0, green = 0, blue = 0; };
    std::array<Sum, hues> wheel {};
    std::array<int, 512> counts {};
    int top = 0, visible = 0, vivid = 0;
    QColor common;
    const auto sample = image.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    for (int y = 0; y < sample.height(); ++y) {
        for (int x = 0; x < sample.width(); ++x) {
            const auto color = sample.pixelColor(x, y);
            if (color.alpha() < 128)
                continue;
            ++visible;
            const int red = color.red(), green = color.green(), blue = color.blue();
            if (int &count = counts[64 * (red / 32) + 8 * (green / 32) + blue / 32]; ++count > top) {
                top = count;
                common = color;
            }
            // Chroma ignores the false saturation of nearly black or white pixels.
            const double chroma = (qMax(red, qMax(green, blue)) - qMin(red, qMin(green, blue))) / 255.;
            if (chroma < 0.12)
                continue;
            ++vivid;
            auto &sum = wheel[qBound(0, int(color.hueF() * hues), hues - 1)];
            const double weight = chroma * chroma;
            sum.weight += weight;
            sum.red += weight * red;
            sum.green += weight * green;
            sum.blue += weight * blue;
        }
    }
    if (vivid * 100 < visible)
        return common; // Under 1% is compression noise, not a color.
    // Neighboring hues belong together, also across red where the wheel wraps.
    Sum best;
    for (int i = 0; i < hues; ++i) {
        Sum near;
        for (int offset : {hues - 1, 0, 1}) {
            const auto &sum = wheel[(i + offset) % hues];
            near.weight += sum.weight;
            near.red += sum.red;
            near.green += sum.green;
            near.blue += sum.blue;
        }
        if (near.weight > best.weight)
            best = near;
    }
    return QColor(qRound(best.red / best.weight), qRound(best.green / best.weight), qRound(best.blue / best.weight));
}

QString png(const QImage &image)
{
    QBuffer buffer;
    if (image.isNull() || !buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return {};
    return "data:image/png;base64," + QString::fromLatin1(buffer.data().toBase64());
}
}

Art::Art(Backend &owner) : b(owner)
{
    connect(&b, &Backend::changed, this, &Art::sync);
    sync();
}

void Art::sync()
{
    const auto next = b.data.value("media").toMap();
    const auto cfg = b.data.value("cfg").toMap();
    // Audio frames emit the same signal; unchanged maps share their storage.
    if (next == media && cfg == config)
        return;
    const auto old = media;
    const auto consent = [](const QVariantMap &settings) {
        const auto value = settings.value("https");
        return value.typeId() == QMetaType::Bool && value.toBool();
    };
    const bool remote = consent(cfg);
    const bool consentChanged = remote != consent(config);
    media = next;
    config = cfg;
    if (media.value("desktop") != old.value("desktop")) {
#ifdef Q_OS_WIN
        const auto image = appFor(media.value("id").toString()).icon;
        b.put("logo", png(image.isNull() ? QIcon(":/hum.svg").pixmap(48).toImage() : image));
#else
        static const QRegularExpression safeName("\\A[A-Za-z0-9_][A-Za-z0-9._-]{0,254}\\z");
        const auto name = media.value("desktop").toString();
        QIcon icon(":/hum.svg");
        if (safeName.match(name).hasMatch())
            icon = QIcon::fromTheme(name, icon);
        b.put("logo", png(icon.pixmap(48).toImage()));
#endif
    }
    if (!consentChanged && media.value("url") == old.value("url") && media.value("id") == old.value("id")
        && media.value("track") == old.value("track") && media.value("title") == old.value("title"))
        return;
    ++generation;
    if (pending)
        pending->abort();
    b.put("art", QVariantMap {});
    retries = 0;
    loadCover();
}

void Art::retryCover()
{
    // Some players publish file URLs before the writer has finished. Limit
    // retries to the current track and cancel on URL or permission changes.
    if (retries >= 2)
        return;
    const int delay = retries++ == 0 ? 350 : 1500;
    QTimer::singleShot(delay, this, [this, job = generation] {
        if (job == generation)
            loadCover();
    });
}

void Art::loadCover()
{
    const QUrl url(media.value("url").toString());
    if (url.scheme() == "memory") {
        work({}, b.cover);
        return;
    }
    const auto https = config.value("https");
    if (!allowed(url, https.typeId() == QMetaType::Bool && https.toBool()))
        return;
    if (url.isLocalFile())
        work(url.toLocalFile(), {});
    else
        fetch(url);
}

QNetworkReply *Art::get(const QNetworkRequest &request)
{
    if (!network)
        network = new QNetworkAccessManager(this);
    return network->get(request);
}

void Art::fetch(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setTransferTimeout(4000);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    auto *reply = get(request);
    pending = reply;
    reply->setReadBufferSize(limit + 1);
    // Transfer timeout only measures inactivity. Also cap total lifetime and body size.
    QTimer::singleShot(4000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, job = generation] {
        reply->deleteLater();
        if (reply == pending)
            pending.clear();
        if (job != generation || reply->bytesAvailable() > limit)
            return;
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto error = reply->error();
        if (error != QNetworkReply::NoError || status != 200) {
            if (status == 408 || status == 500 || status == 502 || status == 503 || status == 504
                || error == QNetworkReply::TimeoutError || error == QNetworkReply::TemporaryNetworkFailureError
                || error == QNetworkReply::RemoteHostClosedError || error == QNetworkReply::OperationCanceledError)
                retryCover();
            return;
        }
        work({}, reply->read(limit + 1));
    });
}

void Art::work(const QString &path, const QByteArray &bytes)
{
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, job = generation] {
        watcher->deleteLater();
        if (job != generation)
            return;
        const auto art = watcher->result();
        if (art.isEmpty())
            retryCover();
        else
            b.put("art", art);
    });
    watcher->setFuture(QtConcurrent::run([path, bytes] {
        return decode(path.isEmpty() ? bytes : readCover(path));
    }));
}

bool Art::allowed(const QUrl &url, bool remote)
{
    if (!url.isValid() || !url.userInfo().isEmpty())
        return false;
    if (url.isLocalFile()) {
        const auto path = url.toLocalFile();
        return url.authority().isEmpty() && path.startsWith('/') && !path.startsWith("//") && !path.contains(QChar::Null);
    }
    return remote && url.scheme() == "https" && !url.host().isEmpty() && url.port(443) == 443;
}

QVariantMap Art::decode(const QByteArray &bytes)
{
    if (bytes.isEmpty() || bytes.size() > limit)
        return {};
    // Do not hand arbitrary player data to other plugins, in particular the SVG loader.
    QByteArray format;
    if (bytes.startsWith("\x89PNG\r\n\x1a\n"))
        format = "png";
    else if (bytes.startsWith("\xff\xd8\xff"))
        format = "jpeg";
    else if (bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WEBP")
        format = "webp";
    else
        return {};
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, format);
    reader.setAutoDetectImageFormat(false);
    const auto size = reader.size();
    if (size.isEmpty() || qint64(size.width()) * size.height() > 16000000)
        return {};
    const auto target = size.scaled(128, 128, Qt::KeepAspectRatio);
    if (target.isEmpty())
        return {};
    reader.setScaledSize(target);
    const auto image = reader.read();
    if (image.isNull())
        return {};
    const auto tint = coverTint(image);
    if (!tint.isValid())
        return {};
    return { { "image", png(image) }, { "tint", tint }, { "aspect", double(image.width()) / image.height() } };
}
