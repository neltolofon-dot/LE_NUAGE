#include <QCoreApplication>
#include <QCommandLineParser>
#include <QTextStream>
#include "nimbus/demo/Runner.hpp"
#include "nimbus/demo/CryptoThreadScope.hpp"

int main(int argc, char** argv) {
    nimbus::demo::CryptoThreadScope cryptoThread;
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"scene", "Scene 1..7 or all", "scene", "all"});
    parser.addOption({"seed", "Engine seed", "seed", "20261209"});
    parser.addOption({"flavor", "Gabarit used by scenes 2 and later", "flavor", "standard-1"});
    parser.addOption({"fault-host", "Host the jury wants to fail (scene 3)", "fault-host", ""});
    parser.addOption({"summary", "Print reproducible check summaries instead of random audit metadata"});
    parser.process(app);
    bool valid = false;
    const auto seed = parser.value("seed").toULongLong(&valid);
    if (!valid) return 2;
    const auto flavor = parser.value("flavor").trimmed();
    if (flavor.isEmpty() || flavor.size() > 64) return 2;
    const auto faultHost = parser.value("fault-host").trimmed();
    if (faultHost.size() > 128) return 2;
    const nimbus::demo::Options options{seed, flavor.toStdString(), faultHost.toStdString()};
    QTextStream out(stdout);
    const auto print = [&](const nimbus::demo::Evidence& e) {
        if (parser.isSet("summary")) return;
        out << (e.passed ? "OK " : "FAIL ") << QString::fromStdString(e.category)
            << " | " << QString::fromStdString(e.label) << " | "
            << QString::fromStdString(e.detail) << '\n';
        out.flush();
    };
    const auto summarize = [&](const nimbus::demo::SceneReport& scene) {
        out << "scene=" << scene.scene << " seed=" << seed
            << " passed=" << (scene.passed ? 1 : 0)
            << " checks=" << scene.evidence.size()
            << " limitations=" << scene.limitations.size() << '\n';
    };
    if (parser.value("scene") == "all") {
        const auto report = nimbus::demo::runAll(options, print);
        for (const auto& scene : report.scenes) summarize(scene);
        return report.passed ? 0 : 1;
    }
    const auto scene = parser.value("scene").toInt(&valid);
    if (!valid || scene < 1 || scene > 7) return 2;
    const auto report = nimbus::demo::runScene(scene, options, print);
    summarize(report);
    return report.passed ? 0 : 1;
}
