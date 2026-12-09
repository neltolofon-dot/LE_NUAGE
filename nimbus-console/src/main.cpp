#include <QApplication>

#include "nimbus/console/MainWindow.hpp"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    nimbus::console::MainWindow window;
    window.show();
    return app.exec();
}
