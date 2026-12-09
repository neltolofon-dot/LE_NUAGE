#include <QCoreApplication>
#include <QTextStream>

#include <string>

#include "nimbus/api/api_version.hpp"

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    out << "Nimbus API " << QString::fromStdString(std::string(nimbus::api::version()))
        << " — serveur non encore implémenté (socle)\n";
    return 0;
}
