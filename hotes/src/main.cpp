#include <QCoreApplication>
#include <QString>
#include <QStringConverter>
#include <QStringList>
#include <QTextStream>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nimbus/hotes/Scenes.hpp"

namespace {

void printUsage(QTextStream& out) {
    out << "hotes — simulateur d'infrastructure Nimbus (scènes 1 à 4)\n"
        << "\n"
        << "Usage: hotes [--scene <1|2|3|4|all|liste>] [--seed <entier>]\n"
        << "\n"
        << "  --scene all     exécute les quatre scènes (défaut)\n"
        << "  --scene 1..4    exécute une scène précise\n"
        << "  --seed N        graine de rejeu (défaut 20261209)\n"
        << "  --liste         affiche les scènes disponibles\n"
        << "  --help          affiche cette aide\n";
}

void printReport(QTextStream& out, const nimbus::hotes::SceneReport& report) {
    out << "\n=== " << QString::fromStdString(report.title) << " (graine "
        << static_cast<qulonglong>(report.seed) << ") ===\n";
    if (!report.decisions.empty()) {
        out << "-- décisions --\n";
        for (const std::string& decision : report.decisions) {
            out << "  " << QString::fromStdString(decision) << '\n';
        }
    }
    if (!report.events.empty()) {
        out << "-- événements --\n";
        for (const auto& event : report.events) {
            out << "  [t=" << static_cast<qlonglong>(event.at) << " #"
                << static_cast<qulonglong>(event.sequence) << "] "
                << QString::fromStdString(event.type);
            if (!event.subject.empty()) {
                out << " " << QString::fromStdString(event.subject);
            }
            if (!event.detail.empty()) {
                out << " " << QString::fromStdString(event.detail);
            }
            out << '\n';
        }
    }
    out << "-- contrôles --\n";
    for (const auto& check : report.checks) {
        out << "  [" << (check.passed ? "OK" : "ÉCHEC") << "] "
            << QString::fromStdString(check.label);
        if (!check.passed && !check.detail.empty()) {
            out << " — " << QString::fromStdString(check.detail);
        }
        out << '\n';
    }
    out << "-- bilan: " << static_cast<qulonglong>(report.passed()) << "/"
        << static_cast<qulonglong>(report.checks.size()) << " contrôles, "
        << static_cast<qulonglong>(report.violations()) << " échec(s) --\n";
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    QTextStream err(stderr);
    out.setEncoding(QStringConverter::Utf8);
    err.setEncoding(QStringConverter::Utf8);

    const QStringList arguments = app.arguments();
    std::uint64_t seed = 20261209ULL;
    std::string sceneArgument = "all";
    bool showList = false;

    for (int index = 1; index < arguments.size(); ++index) {
        const QString& argument = arguments.at(index);
        if (argument == "--help" || argument == "-h") {
            printUsage(out);
            return 0;
        }
        if (argument == "--liste" || argument == "--list") {
            showList = true;
            continue;
        }
        if (argument == "--scene" || argument == "--seed") {
            if (index + 1 >= arguments.size()) {
                err << "hotes: valeur manquante pour " << argument << '\n';
                return 2;
            }
            const QString value = arguments.at(++index);
            if (argument == "--scene") {
                sceneArgument = value.toStdString();
            } else {
                bool ok = false;
                const qulonglong parsed = value.toULongLong(&ok);
                if (!ok) {
                    err << "hotes: graine invalide: " << value << '\n';
                    return 2;
                }
                seed = static_cast<std::uint64_t>(parsed);
            }
            continue;
        }
        err << "hotes: argument inconnu: " << argument << '\n';
        return 2;
    }

    if (showList || sceneArgument == "liste" || sceneArgument == "list") {
        for (int number = 1; number <= 4; ++number) {
            const auto scene = nimbus::hotes::sceneFromString(std::to_string(number));
            if (!scene.has_value()) continue;
            out << number << "  " << QString::fromStdString(nimbus::hotes::sceneKey(*scene))
                << "  " << nimbus::hotes::sceneTitle(*scene) << '\n';
        }
        return 0;
    }

    std::vector<nimbus::hotes::SceneId> scenes;
    if (sceneArgument == "all" || sceneArgument == "toutes") {
        scenes = {nimbus::hotes::SceneId::RegionOpening, nimbus::hotes::SceneId::FirstClients,
                  nimbus::hotes::SceneId::Failure, nimbus::hotes::SceneId::LoadSpike};
    } else {
        const auto scene = nimbus::hotes::sceneFromString(sceneArgument);
        if (!scene.has_value()) {
            err << "hotes: scène inconnue: " << QString::fromStdString(sceneArgument) << '\n';
            return 2;
        }
        scenes.push_back(*scene);
    }

    std::size_t failures = 0;
    for (const auto scene : scenes) {
        const nimbus::hotes::SceneReport report = nimbus::hotes::runScene(scene, seed);
        printReport(out, report);
        failures += report.violations();
    }

    if (failures > 0) {
        err << "\nhotes: " << static_cast<qulonglong>(failures)
            << " contrôle(s) en échec — aucune fonctionnalité non vérifiée n'est annoncée.\n";
        return 1;
    }
    out << "\nhotes: toutes les scènes exécutées avec succès (graine "
        << static_cast<qulonglong>(seed) << ").\n";
    return 0;
}
