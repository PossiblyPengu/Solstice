#include "gamestream.h"

#include "address.h"

#include <QDateTime>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QHostInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#ifndef Q_OS_WIN
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#endif

namespace {

constexpr int kHostPort = 47989;
constexpr int kSecurePort = 47984;
constexpr int kRequestMs = 10000;
constexpr int kMaxAnswer = 1024 * 1024;
constexpr int kMaxPicture = 24 * 1024 * 1024;
constexpr int kCloseGameMs = 30000;

QString pairMessage(const QString &reason) {
  if (reason == QLatin1String("unreachable")) return QStringLiteral("The PC does not answer. Make sure Solstice is running on it.");
  if (reason == QLatin1String("denied")) return QStringLiteral("The PC turned the request down.");
  if (reason == QLatin1String("expired")) return QStringLiteral("Nobody typed the PIN on the PC in time.");
  if (reason == QLatin1String("busy")) return QStringLiteral("The PC is still busy with an earlier request. Try again in a few minutes.");
  if (reason == QLatin1String("pin")) return QStringLiteral("The PIN typed on the PC was not the one shown here.");
  if (reason == QLatin1String("twice")) return QStringLiteral("The PC knew this Deck already, and now turns it away. On the PC, unpair it under Devices, then pair again.");
  if (reason == QLatin1String("cancelled")) return QStringLiteral("Pairing cancelled.");
  return QStringLiteral("The PC did not finish the pairing.");
}

QString refusalReason(const QString &text) {
  if (QRegularExpression(QStringLiteral("cancel"), QRegularExpression::CaseInsensitiveOption).match(text).hasMatch()) {
    return QStringLiteral("denied");
  }
  if (QRegularExpression(QStringLiteral("expired"), QRegularExpression::CaseInsensitiveOption).match(text).hasMatch()) {
    return QStringLiteral("expired");
  }
  if (QRegularExpression(QStringLiteral("exists|too many"), QRegularExpression::CaseInsensitiveOption).match(text).hasMatch()) {
    return QStringLiteral("busy");
  }
  return QStringLiteral("failed");
}

QString xmlValue(const QString &xml, const QString &tag) {
  const QRegularExpression re(QStringLiteral("<%1>([^<]*)</%1>").arg(tag));
  const auto match = re.match(xml);
  if (!match.hasMatch()) return QString();
  QString value = match.captured(1);
  value.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
  value.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
  value.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
  value.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
  value.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
  return value.trimmed();
}

int statusCode(const QString &text) {
  const auto match = QRegularExpression(QStringLiteral("<root\\b[^>]*\\bstatus_code=\"(\\d+)\"")).match(text);
  return match.hasMatch() ? match.captured(1).toInt() : 0;
}

QString statusMessage(const QString &text) {
  const auto match = QRegularExpression(QStringLiteral("<root\\b[^>]*\\bstatus_message=\"([^\"]*)\"")).match(text);
  return match.hasMatch() ? match.captured(1) : QString();
}

QByteArray randomBytes(int count) {
  QByteArray out(count, '\0');
  for (int i = 0; i < count; ++i) out[i] = static_cast<char>(QRandomGenerator::system()->bounded(256));
  return out;
}

QByteArray sha256(const QByteArray &data) {
  return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

struct Fetched {
  bool ok = false;
  int status = 0;
  QByteArray body;
  QString error;
};

Fetched fetch(const QUrl &url, const QSslConfiguration *ssl, const QByteArray &expectedCertificate,
              int timeoutMs, const std::function<bool()> &cancelled, int limit) {
  Fetched out;
  QEventLoop loop;
  QNetworkAccessManager manager;
  QNetworkRequest request(url);
  request.setRawHeader("User-Agent", "solstice-native");
  if (ssl) request.setSslConfiguration(*ssl);
  QNetworkReply *reply = manager.get(request);
  QTimer timeout;
  timeout.setSingleShot(true);
  bool aborted = false;
  bool timedOut = false;
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  QObject::connect(&timeout, &QTimer::timeout, &loop, [&]() {
    timedOut = true;
    reply->abort();
  });
  if (timeoutMs > 0) timeout.start(timeoutMs);
  QTimer tick;
  if (cancelled) {
    tick.setInterval(200);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&]() {
      if (cancelled()) {
        aborted = true;
        reply->abort();
      }
    });
    tick.start();
  }
  if (!reply->isFinished()) loop.exec();
  timeout.stop();
  tick.stop();
  out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  out.body = reply->readAll();
  if (aborted) out.error = QStringLiteral("cancelled");
  else if (timedOut) out.error = QStringLiteral("No answer in time");
  else if (reply->error() != QNetworkReply::NoError) out.error = reply->errorString();
  else if (!expectedCertificate.isEmpty()) {
    const QSslCertificate expected(expectedCertificate, QSsl::Pem);
    const QSslCertificate peer = reply->sslConfiguration().peerCertificate();
    if (peer.isNull() || expected.isNull() || peer.toDer() != expected.toDer()) {
      out.error = QStringLiteral("Another PC answers at this address");
    }
  }
  if (out.body.size() > limit && out.error.isEmpty()) {
    out.body.truncate(limit);
    out.error = QStringLiteral("The answer is too long");
  }
  out.ok = out.error.isEmpty();
  reply->deleteLater();
  return out;
}

bool clientConfiguration(const Gamestream::Known &known, QSslConfiguration *config) {
  const QSslCertificate certificate(known.certificate, QSsl::Pem);
  const QSslKey key(known.key, QSsl::Rsa, QSsl::Pem);
  if (certificate.isNull() || key.isNull()) return false;
  *config = QSslConfiguration::defaultConfiguration();
  config->setPeerVerifyMode(QSslSocket::VerifyNone);
  config->setLocalCertificate(certificate);
  config->setPrivateKey(key);
  return true;
}

struct Asked {
  bool ok = false;
  QString text;
  QString refusal;
  QString error;
};

Asked askUrl(const QString &address, int port, const QString &path, const QList<QPair<QString, QString>> &query,
             const Gamestream::Known *known, int timeoutMs, const std::function<bool()> &cancelled,
             int limit = kMaxAnswer) {
  Asked out;
  QUrl url;
  url.setScheme(known ? QStringLiteral("https") : QStringLiteral("http"));
  url.setHost(Address::split(address).host);
  url.setPort(port);
  url.setPath(QStringLiteral("/") + path);
  QUrlQuery params;
  for (const auto &entry : query) params.addQueryItem(entry.first, entry.second);
  params.addQueryItem(QStringLiteral("uuid"), QString::fromLatin1(randomBytes(16).toHex()));
  url.setQuery(params);
  QSslConfiguration ssl;
  const QSslConfiguration *sslPtr = nullptr;
  if (known) {
    if (!clientConfiguration(*known, &ssl)) {
      out.error = QStringLiteral("This machine's certificate could not be read.");
      return out;
    }
    sslPtr = &ssl;
  }
  const Fetched got = fetch(url, sslPtr, known ? known->serverCertificate : QByteArray(), timeoutMs, cancelled, limit);
  if (!got.ok) {
    out.error = got.error;
    return out;
  }
  const QString text = QString::fromUtf8(got.body);
  if (statusCode(text) == 200) {
    out.ok = true;
    out.text = text;
    return out;
  }
  out.refusal = statusMessage(text);
  if (out.refusal.isEmpty()) out.refusal = QStringLiteral("HTTP %1").arg(got.status ? got.status : statusCode(text));
  return out;
}

#ifndef Q_OS_WIN

QByteArray aesEcb(bool encrypt, const QByteArray &key, const QByteArray &data) {
  if (key.size() != 16 || data.isEmpty() || data.size() % 16 != 0) return QByteArray();
  QByteArray out(data.size() + 16, '\0');
  EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
  if (!ctx) return QByteArray();
  int first = 0;
  int second = 0;
  bool ok = EVP_CipherInit_ex(ctx, EVP_aes_128_ecb(), nullptr,
                              reinterpret_cast<const unsigned char *>(key.constData()), nullptr,
                              encrypt ? 1 : 0) == 1;
  if (ok) ok = EVP_CIPHER_CTX_set_padding(ctx, 0) == 1;
  if (ok) ok = EVP_CipherUpdate(ctx, reinterpret_cast<unsigned char *>(out.data()), &first,
                                reinterpret_cast<const unsigned char *>(data.constData()), data.size()) == 1;
  if (ok) ok = EVP_CipherFinal_ex(ctx, reinterpret_cast<unsigned char *>(out.data()) + first, &second) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (!ok) return QByteArray();
  out.resize(first + second);
  return out;
}

struct DerValue {
  int start = 0;
  int end = 0;
  bool ok = false;
};

DerValue derValue(const QByteArray &der, int at) {
  DerValue value;
  if (at + 2 > der.size()) return value;
  int length = static_cast<unsigned char>(der.at(at + 1));
  int start = at + 2;
  if (length & 0x80) {
    const int size = length & 0x7f;
    if (size > 4 || start + size > der.size()) return value;
    length = 0;
    for (int i = 0; i < size; ++i) length = (length << 8) | static_cast<unsigned char>(der.at(start + i));
    start += size;
  }
  if (length < 0 || start + length > der.size()) return value;
  value.start = start;
  value.end = start + length;
  value.ok = true;
  return value;
}

QByteArray signatureOf(const QByteArray &pem) {
  const QSslCertificate certificate(pem, QSsl::Pem);
  const QByteArray der = certificate.toDer();
  const DerValue outer = derValue(der, 0);
  if (!outer.ok) return QByteArray();
  const DerValue body = derValue(der, outer.start);
  if (!body.ok) return QByteArray();
  const DerValue algorithm = derValue(der, body.end);
  if (!algorithm.ok) return QByteArray();
  const DerValue signature = derValue(der, algorithm.end);
  if (!signature.ok || signature.start + 1 > signature.end) return QByteArray();
  return der.mid(signature.start + 1, signature.end - signature.start - 1);
}

QByteArray rsaSign(const QByteArray &keyPem, const QByteArray &data) {
  BIO *bio = BIO_new_mem_buf(keyPem.constData(), keyPem.size());
  if (!bio) return QByteArray();
  EVP_PKEY *key = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
  BIO_free(bio);
  if (!key) return QByteArray();
  QByteArray signature;
  EVP_MD_CTX *md = EVP_MD_CTX_new();
  if (md && EVP_DigestSignInit(md, nullptr, EVP_sha256(), nullptr, key) == 1
      && EVP_DigestSignUpdate(md, data.constData(), data.size()) == 1) {
    size_t size = 0;
    if (EVP_DigestSignFinal(md, nullptr, &size) == 1) {
      signature.resize(static_cast<int>(size));
      if (EVP_DigestSignFinal(md, reinterpret_cast<unsigned char *>(signature.data()), &size) == 1) {
        signature.resize(static_cast<int>(size));
      } else {
        signature.clear();
      }
    }
  }
  if (md) EVP_MD_CTX_free(md);
  EVP_PKEY_free(key);
  return signature;
}

bool rsaVerify(const QByteArray &certificatePem, const QByteArray &data, const QByteArray &signature) {
  BIO *bio = BIO_new_mem_buf(certificatePem.constData(), certificatePem.size());
  if (!bio) return false;
  X509 *cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
  BIO_free(bio);
  if (!cert) return false;
  EVP_PKEY *key = X509_get_pubkey(cert);
  EVP_MD_CTX *md = EVP_MD_CTX_new();
  bool ok = false;
  if (key && md && EVP_DigestVerifyInit(md, nullptr, EVP_sha256(), nullptr, key) == 1
      && EVP_DigestVerifyUpdate(md, data.constData(), data.size()) == 1
      && EVP_DigestVerifyFinal(md, reinterpret_cast<const unsigned char *>(signature.constData()),
                               static_cast<size_t>(signature.size())) == 1) {
    ok = true;
  }
  if (md) EVP_MD_CTX_free(md);
  if (key) EVP_PKEY_free(key);
  X509_free(cert);
  return ok;
}

#endif // !Q_OS_WIN

} // namespace

namespace Gamestream {

QString machineName() {
  QString name = QHostInfo::localHostName();
  name = name.section(QLatin1Char('.'), 0, 0).left(60);
  if (name.isEmpty() || name.compare(QStringLiteral("steamdeck"), Qt::CaseInsensitive) == 0) {
    return QStringLiteral("Steam Deck");
  }
  return name;
}

ServerInfo identify(const QString &address, int timeoutMs, int port) {
  ServerInfo out;
#ifndef Q_OS_WIN
  const Address::Parts parts = Address::split(address);
  const Asked got = askUrl(address, parts.hasPort ? parts.port : port, QStringLiteral("serverinfo"),
                           {{QStringLiteral("uniqueid"), QStringLiteral("0123456789ABCDEF")}},
                           nullptr, timeoutMs, nullptr, 64 * 1024);
  if (!got.ok) return out;
  out.uid = xmlValue(got.text, QStringLiteral("uniqueid")).left(64);
  if (out.uid.isEmpty()) return out;
  out.name = xmlValue(got.text, QStringLiteral("hostname")).left(64);
  out.game = xmlValue(got.text, QStringLiteral("currentgame")).toInt();
  const int secure = xmlValue(got.text, QStringLiteral("HttpsPort")).toInt();
  out.securePort = secure > 0 ? secure : kSecurePort;
  out.valid = true;
#else
  Q_UNUSED(address);
  Q_UNUSED(timeoutMs);
  Q_UNUSED(port);
#endif
  return out;
}

bool knows(const Known &known, QString *error) {
#ifndef Q_OS_WIN
  const Asked answer = askUrl(known.address, known.securePort, QStringLiteral("pair"),
                              {{QStringLiteral("uniqueid"), QString::fromLatin1(randomBytes(8).toHex())},
                               {QStringLiteral("phrase"), QStringLiteral("pairchallenge")}},
                              &known, kRequestMs, nullptr);
  if (answer.ok) return xmlValue(answer.text, QStringLiteral("paired")) == QLatin1String("1");
  if (!answer.refusal.isEmpty()) return false;
  if (error) *error = answer.error;
  return false;
#else
  Q_UNUSED(known);
  if (error) *error = QStringLiteral("Only on Linux.");
  return false;
#endif
}

QList<Game> games(const Known &known, QString *error) {
  QList<Game> out;
#ifndef Q_OS_WIN
  const Asked answer = askUrl(known.address, known.securePort, QStringLiteral("applist"), {}, &known, kRequestMs, nullptr);
  if (!answer.ok) {
    if (error) *error = answer.refusal.isEmpty() ? answer.error : answer.refusal;
    return out;
  }
  const QRegularExpression appRe(QStringLiteral("<App>([\\s\\S]*?)</App>"));
  auto matches = appRe.globalMatch(answer.text);
  while (matches.hasNext()) {
    const QString block = matches.next().captured(1);
    const int id = xmlValue(block, QStringLiteral("ID")).toInt();
    const QString name = xmlValue(block, QStringLiteral("AppTitle")).trimmed();
    if (id > 0 && !name.isEmpty()) out.push_back(Game{id, name});
  }
#else
  Q_UNUSED(known);
  if (error) *error = QStringLiteral("Only on Linux.");
#endif
  return out;
}

QByteArray picture(const Known &known, int id, QString *error) {
#ifndef Q_OS_WIN
  QSslConfiguration ssl;
  if (!clientConfiguration(known, &ssl)) {
    if (error) *error = QStringLiteral("This machine's certificate could not be read.");
    return QByteArray();
  }
  QUrl url;
  url.setScheme(QStringLiteral("https"));
  url.setHost(Address::split(known.address).host);
  url.setPort(known.securePort);
  url.setPath(QStringLiteral("/appasset"));
  QUrlQuery params;
  params.addQueryItem(QStringLiteral("appid"), QString::number(id));
  params.addQueryItem(QStringLiteral("AssetType"), QStringLiteral("2"));
  params.addQueryItem(QStringLiteral("AssetIdx"), QStringLiteral("0"));
  params.addQueryItem(QStringLiteral("uuid"), QString::fromLatin1(randomBytes(16).toHex()));
  url.setQuery(params);
  const Fetched got = fetch(url, &ssl, known.serverCertificate, kRequestMs, nullptr, kMaxPicture);
  if (!got.ok) {
    if (error) *error = got.error;
    return QByteArray();
  }
  return got.status == 200 ? got.body : QByteArray();
#else
  Q_UNUSED(known);
  Q_UNUSED(id);
  if (error) *error = QStringLiteral("Only on Linux.");
  return QByteArray();
#endif
}

bool closeGame(const Known &known, QString *error) {
#ifndef Q_OS_WIN
  const Asked closed = askUrl(known.address, known.securePort, QStringLiteral("cancel"),
                              {{QStringLiteral("uniqueid"), QString::fromLatin1(randomBytes(8).toHex())}},
                              &known, kCloseGameMs, nullptr, 64 * 1024);
  if (!closed.ok) {
    if (error) *error = closed.refusal.isEmpty() ? closed.error : closed.refusal;
    return false;
  }
  const ServerInfo after = identify(known.address, 5000, kHostPort);
  if (after.valid && after.game) {
    if (error) *error = QStringLiteral("it is still open");
    return false;
  }
  return true;
#else
  Q_UNUSED(known);
  if (error) *error = QStringLiteral("Only on Linux.");
  return false;
#endif
}

PairResult pair(const QString &address, const QString &pin, const QByteArray &certificate,
                const QByteArray &key, const QString &name, const std::function<bool()> &cancelled,
                int settleMs) {
  auto failed = [](const QString &reason) {
    PairResult result;
    result.reason = reason;
    result.message = pairMessage(reason);
    return result;
  };
#ifndef Q_OS_WIN
  const ServerInfo info = identify(address, 5000, kHostPort);
  if (!info.valid) return failed(QStringLiteral("unreachable"));

  const QString uniqueid = QString::fromLatin1(randomBytes(8).toHex());
  auto step = [&](const QList<QPair<QString, QString>> &extra, int timeoutMs) {
    QList<QPair<QString, QString>> query;
    query.append({QStringLiteral("uniqueid"), uniqueid});
    query.append({QStringLiteral("devicename"), name});
    query.append({QStringLiteral("updateState"), QStringLiteral("1")});
    query.append(extra);
    return askUrl(address, Address::split(address).port, QStringLiteral("pair"), query, nullptr, timeoutMs, cancelled);
  };
  auto accepted = [](const Asked &answer, const QString &what, QString *refusal) {
    if (!answer.ok) {
      *refusal = answer.refusal.isEmpty() ? (answer.error.isEmpty() ? QStringLiteral("the PC did not answer") : answer.error)
                                          : answer.refusal;
      return false;
    }
    if (xmlValue(answer.text, QStringLiteral("paired")) != QLatin1String("1")) {
      *refusal = QStringLiteral("refused at %1").arg(what);
      return false;
    }
    return true;
  };
  auto hexBytes = [](const QString &answer, const QString &tag) {
    return QByteArray::fromHex(xmlValue(answer, tag).toLatin1());
  };

  const QByteArray salt = randomBytes(16);
  const QByteArray aesKey = sha256(salt + pin.toUtf8()).left(16);
  bool started = false;
  QString refusal;
  const Asked opened = step({{QStringLiteral("phrase"), QStringLiteral("getservercert")},
                             {QStringLiteral("salt"), QString::fromLatin1(salt.toHex())},
                             {QStringLiteral("clientcert"), QString::fromLatin1(certificate.toHex())}},
                            0);
  if (!accepted(opened, QStringLiteral("the first step"), &refusal)) {
    if (refusal == QLatin1String("cancelled")) return failed(QStringLiteral("cancelled"));
    return failed(refusalReason(refusal));
  }
  const QByteArray serverCertificate = hexBytes(opened.text, QStringLiteral("plaincert"));
  if (serverCertificate.isEmpty()) return failed(QStringLiteral("busy"));
  started = true;

  const QByteArray challenge = randomBytes(16);
  const QByteArray encryptedChallenge = aesEcb(true, aesKey, challenge);
  if (encryptedChallenge.isEmpty()) return failed(QStringLiteral("failed"));
  const Asked challenged = step({{QStringLiteral("clientchallenge"), QString::fromLatin1(encryptedChallenge.toHex())}}, kRequestMs);
  if (!accepted(challenged, QStringLiteral("the challenge"), &refusal)) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(refusal == QLatin1String("cancelled") ? QStringLiteral("cancelled") : refusalReason(refusal));
  }
  const QByteArray response = aesEcb(false, aesKey, hexBytes(challenged.text, QStringLiteral("challengeresponse")));
  if (response.size() < 48) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(QStringLiteral("failed"));
  }
  const QByteArray proof = response.left(32);
  const QByteArray theirChallenge = response.mid(32, 16);

  const QByteArray secret = randomBytes(16);
  const QByteArray digest = sha256(theirChallenge + signatureOf(certificate) + secret);
  const QByteArray answeredChallenge = aesEcb(true, aesKey, digest);
  if (answeredChallenge.isEmpty()) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(QStringLiteral("failed"));
  }
  const Asked responded = step({{QStringLiteral("serverchallengeresp"), QString::fromLatin1(answeredChallenge.toHex())}}, kRequestMs);
  if (!accepted(responded, QStringLiteral("the answer to its challenge"), &refusal)) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(refusal == QLatin1String("cancelled") ? QStringLiteral("cancelled") : refusalReason(refusal));
  }
  const QByteArray theirs = hexBytes(responded.text, QStringLiteral("pairingsecret"));
  if (theirs.size() <= 16 || !rsaVerify(serverCertificate, theirs.left(16), theirs.mid(16))) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(QStringLiteral("failed"));
  }
  const QByteArray theirSecret = theirs.left(16);
  if (sha256(challenge + signatureOf(serverCertificate) + theirSecret) != proof) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(QStringLiteral("pin"));
  }
  const QByteArray signature = rsaSign(key, secret);
  if (signature.isEmpty()) {
    step({{QStringLiteral("clientpairingsecret"), QStringLiteral("00")}}, kRequestMs);
    return failed(QStringLiteral("failed"));
  }
  const Asked paired = step({{QStringLiteral("clientpairingsecret"), QString::fromLatin1((secret + signature).toHex())}}, kRequestMs);
  if (!accepted(paired, QStringLiteral("the last step"), &refusal)) {
    return failed(refusal == QLatin1String("cancelled") ? QStringLiteral("cancelled") : refusalReason(refusal));
  }

  // From here on the PC knows this machine: that has to hold where it counts.
  Known settled;
  settled.address = address;
  settled.securePort = info.securePort;
  settled.uid = info.uid;
  settled.certificate = certificate;
  settled.key = key;
  settled.serverCertificate = serverCertificate;
  settled.valid = true;
  const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + settleMs;
  for (;;) {
    QString error;
    if (knows(settled, &error)) break;
    if (cancelled && cancelled()) return failed(QStringLiteral("cancelled"));
    if (!error.isEmpty()) return failed(QStringLiteral("failed"));
    if (QDateTime::currentMSecsSinceEpoch() > deadline) return failed(QStringLiteral("twice"));
    QThread::msleep(400);
  }
  PairResult out;
  out.ok = true;
  out.port = Address::split(address).port;
  out.uid = info.uid;
  out.name = info.name;
  out.certificate = serverCertificate;
  return out;
#else
  Q_UNUSED(address);
  Q_UNUSED(pin);
  Q_UNUSED(certificate);
  Q_UNUSED(key);
  Q_UNUSED(name);
  Q_UNUSED(cancelled);
  Q_UNUSED(settleMs);
  return failed(QStringLiteral("failed"));
#endif
}

} // namespace Gamestream
