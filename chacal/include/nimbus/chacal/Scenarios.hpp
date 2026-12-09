#pragma once

// Nimbus — local hostile scenario generator. Owner: TOLOFON Nelkaël.
// Every request goes through IApiClient; no direct DB/core access.

#include <cstdint>
#include <string>
#include <vector>

#include <QByteArray>
#include <QString>

#include "nimbus/contracts/Api.hpp"

namespace nimbus::chacal {

struct Attempt {
    std::string scenario;
    std::string label;
    std::uint16_t status = 0;
    nimbus::contracts::ErrorCode code = nimbus::contracts::ErrorCode::Ok;
    std::string requestId;
    bool expected = false;
};

struct Config {
    quint16 port = 4545;
    QByteArray keyId;
    QByteArray secretHex;
    std::uint64_t seed = 20261209;
    int enumerationCount = 12;
    int burstCount = 12;
};

/// Génère et exécute les scénarioslocaux. Ne journalise ni jeton ni secret.
[[nodiscard]] std::vector<Attempt> run(const Config& config,
                                       const std::vector<std::string>& scenarios);

/// Noms de scénarios acceptés (sans dépendance réseau).
[[nodiscard]] std::vector<std::string> availableScenarios();

/// Rapport texte ou JSON expurgé : aucun secret ni jeton.
[[nodiscard]] QByteArray reportJson(const std::vector<Attempt>& attempts);

}  // namespace nimbus::chacal
