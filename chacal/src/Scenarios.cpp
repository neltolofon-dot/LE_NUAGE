#include "nimbus/chacal/Scenarios.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QTcpSocket>
#include <QElapsedTimer>
#include <algorithm>
#include <QJsonDocument>
#include <QJsonObject>

#include "nimbus/api/Protocol.hpp"
#include "nimbus/api/Server.hpp"
#include "nimbus/contracts/Clock.hpp"

namespace nimbus::chacal {
using namespace nimbus::contracts;

namespace {

struct Generator {
    std::uint64_t state;
    explicit Generator(std::uint64_t seed) : state(seed) {}
    std::uint64_t next() {
        state += 0x9e3779b97f4a7c15ULL;
        auto z = state;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    QByteArray nonce() {
        return QByteArray::number(next(), 16).rightJustified(16, '0') +
               QByteArray::number(next(), 16).rightJustified(16, '0');
    }
};

ApiRequest makeRequest(const Config& config, const char* method, const QByteArray& path,
                       const QByteArray& body, Tick timestamp, const QByteArray& nonce) {
    ApiRequest request;
    request.method = method;
    request.path = path.toStdString();
    request.body = body.toStdString();
    request.keyId = config.keyId.toStdString();
    request.timestamp = timestamp;
    request.nonce = nonce.toStdString();
    return request;
}

Attempt callOne(const Config& config, const ApiRequest& request, const std::string& scenario,
                const std::string& label, bool expected) {
    nimbus::api::TcpApiClient client(config.port, QByteArray::fromHex(config.secretHex), 3000);
    Attempt attempt;
    attempt.scenario = scenario;
    attempt.label = label;
    attempt.expected = expected;
    const auto result = client.call(request);
    if (!result) {
        attempt.code = result.code();
        return attempt;
    }
    attempt.status = result.value().status;
    attempt.code = result.value().code;
    attempt.requestId = result.value().requestId;
    return attempt;
}

Attempt callRawForged(const Config& config, const ApiRequest& request,
                      const std::string& scenario, const std::string& label) {
    nimbus::api::Json params;
    (void)nimbus::api::parse(QByteArray::fromStdString(request.body), params);
    nimbus::api::Json::Object envelope;
    envelope.emplace("method", QByteArray::fromStdString(request.method));
    envelope.emplace("path", QByteArray::fromStdString(request.path));
    envelope.emplace("params", params);
    envelope.emplace("keyId", QByteArray::fromStdString(request.keyId));
    envelope.emplace("timestamp", static_cast<std::int64_t>(request.timestamp));
    envelope.emplace("nonce", QByteArray::fromStdString(request.nonce));
    envelope.emplace("signatureHex", QByteArray(64, '0'));
    envelope.emplace("idempotencyKey", std::int64_t{0});
    const auto wire = nimbus::api::frame(nimbus::api::canonical(nimbus::api::Json(envelope)));
    Attempt attempt;
    attempt.scenario = scenario;
    attempt.label = label;
    attempt.expected = false;
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, config.port);
    if (!socket.waitForConnected(3000)) return attempt;
    if (socket.write(wire) != wire.size()) return attempt;
    QElapsedTimer timer; timer.start();
    while (socket.bytesAvailable() < 4 && timer.elapsed() < 3000) socket.waitForReadyRead(100);
    if (socket.bytesAvailable() < 4) return attempt;
    const auto header = socket.read(4);
    std::uint32_t size = 0;
    for (const auto byte : header) size = (size << 8) | static_cast<unsigned char>(byte);
    if (size == 0 || size > nimbus::api::MaxFrame) return attempt;
    while (socket.bytesAvailable() < qsizetype(size) && timer.elapsed() < 3000)
        socket.waitForReadyRead(100);
    const auto doc = QJsonDocument::fromJson(socket.read(size));
    if (!doc.isObject()) return attempt;
    const auto object = doc.object();
    attempt.status = static_cast<std::uint16_t>(object.value(QStringLiteral("status")).toInt());
    attempt.code = static_cast<ErrorCode>(object.value(QStringLiteral("code")).toInt());
    attempt.requestId = object.value(QStringLiteral("requestId")).toString().toStdString();
    return attempt;
}

QByteArray login(const Config& config, Generator& gen, Tick now) {
    const auto request = makeRequest(config, "POST", "/sessions", R"({"durationMs":60000})", now, gen.nonce());
    nimbus::api::TcpApiClient client(config.port, QByteArray::fromHex(config.secretHex), 3000);
    const auto result = client.call(request);
    if (!result || result.value().status != 201) return {};
    const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(result.value().body));
    return doc.object().value(QStringLiteral("sessionToken")).toString().toUtf8();
}

QByteArray params(const QByteArray& token) {
    QJsonObject object;
    if (!token.isEmpty()) object.insert(QStringLiteral("sessionToken"), QString::fromUtf8(token));
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

}  // namespace

std::vector<std::string> availableScenarios() {
    return {"auth", "isolation", "rate", "malformed", "all"};
}

std::vector<Attempt> run(const Config& config, const std::vector<std::string>& scenarios) {
    std::vector<Attempt> attempts;
    if (config.keyId.isEmpty() || config.secretHex.isEmpty()) return attempts;
    Generator gen(config.seed);
    const Tick now = QDateTime::currentMSecsSinceEpoch();
    const bool all = std::find(scenarios.begin(), scenarios.end(), "all") != scenarios.end();
    const auto enabled = [&](const char* name) {
        return all || std::find(scenarios.begin(), scenarios.end(), name) != scenarios.end();
    };

    if (enabled("auth")) {
        auto valid = makeRequest(config, "POST", "/sessions", R"({"durationMs":60000})", now, gen.nonce());
        attempts.push_back(callOne(config, valid, "auth", "signature valide", true));
        auto forged = valid;
        forged.nonce = gen.nonce().toStdString();
        attempts.push_back(callRawForged(config, forged, "auth", "signature falsifiée"));
        auto replay = valid;
        attempts.push_back(callOne(config, replay, "auth", "rejeu de nonce", false));
        auto stale = makeRequest(config, "POST", "/sessions", R"({"durationMs":60000})", now - 60000, gen.nonce());
        attempts.push_back(callOne(config, stale, "auth", "horodatage ancien", false));
    }

    const auto token = login(config, gen, now);
    if (!token.isEmpty()) {
        if (enabled("isolation")) {
            const auto anonymous = params({});
            for (int i = 0; i < config.enumerationCount; ++i) {
                const auto id = QByteArray::number(gen.next(), 16).rightJustified(32, '0');
                auto request = makeRequest(config, "GET", "/resources/" + id, anonymous, now, gen.nonce());
                attempts.push_back(callOne(config, request, "isolation",
                                           "identifiant inexistant/étranger", false));
            }
            auto valid = makeRequest(config, "GET", "/resources", params(token), now,
                                     gen.nonce());
            attempts.push_back(callOne(config, valid, "isolation", "liste autorisée", true));
        }
        if (enabled("malformed")) {
            auto unknownField = QJsonDocument(QJsonObject{{QStringLiteral("sessionToken"),
                                                           QString::fromUtf8(token)},
                                                          {QStringLiteral("hostile"), true}})
                                    .toJson(QJsonDocument::Compact);
            auto request = makeRequest(config, "GET", "/resources", unknownField, now,
                                       gen.nonce());
            attempts.push_back(callOne(config, request, "malformed", "champ inconnu", false));
            const QByteArray oversized(70000, 'x');
            auto big = makeRequest(config, "GET", "/resources", oversized, now, gen.nonce());
            attempts.push_back(callOne(config, big, "malformed", "corps démesuré", false));
        }
        if (enabled("rate")) {
            for (int i = 0; i < config.burstCount; ++i) {
                auto request = makeRequest(config, "GET", "/resources", params(token), now, gen.nonce());
                attempts.push_back(callOne(config, request, "rate", "rafale", true));
            }
        }
    }

    return attempts;
}

QByteArray reportJson(const std::vector<Attempt>& attempts) {
    QJsonArray array;
    for (const auto& attempt : attempts) {
        QJsonObject object;
        object.insert(QStringLiteral("scenario"), QString::fromStdString(attempt.scenario));
        object.insert(QStringLiteral("test"), QString::fromStdString(attempt.label));
        object.insert(QStringLiteral("status"), attempt.status);
        object.insert(QStringLiteral("code"), static_cast<int>(attempt.code));
        object.insert(QStringLiteral("requestId"), QString::fromStdString(attempt.requestId));
        object.insert(QStringLiteral("expected"), attempt.expected);
        array.append(object);
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

}  // namespace nimbus::chacal
