#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QDateTime>
#include <QDateTimeEdit>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

}  // namespace

BillingPage::BillingPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("billingPage"));
    auto* layout = pages::pageLayout(this);

    auto* actions = new QWidget(this);
    auto* actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    auto* refresh = ui::button(QStringLiteral("Actualiser les quotas"), QStringLiteral("secondary"),
                               QStringLiteral("refresh"), actions);
    refresh->setObjectName(QStringLiteral("billingRefreshButton"));
    actionLayout->addWidget(refresh);
    auto* pdf = ui::button(QStringLiteral("Facture PDF"), QStringLiteral("primary"),
                           QStringLiteral("download"), actions);
    pdf->setObjectName(QStringLiteral("invoicePdfButton"));
    actionLayout->addWidget(pdf);
    pages::addPageHeader(layout, QStringLiteral("Facturation"),
                         QStringLiteral("Quotas, consommation et facture calculés par le service. "
                                        "Les montants sont des unités serveur entières."),
                         {actions});

    auto* quotas = ui::card(this);
    auto* quotasLayout = new QVBoxLayout(quotas);
    quotasLayout->setContentsMargins(16, 14, 16, 14);
    quotasLayout->setSpacing(8);
    auto* quotasHeader = new QHBoxLayout;
    quotasHeader->addWidget(ui::label(QStringLiteral("Quotas et consommation"),
                                      QStringLiteral("sectionTitle"), quotas));
    quotasHeader->addStretch();
    quotaStatus_ = ui::label(QStringLiteral("Quotas non chargés."), QStringLiteral("tiny"), quotas);
    quotasHeader->addWidget(quotaStatus_);
    quotasLayout->addLayout(quotasHeader);
    quotaGrid_ = new QGridLayout;
    quotaGrid_->setHorizontalSpacing(14);
    quotaGrid_->setVerticalSpacing(8);
    struct QuotaRow final { const char* label; const char* key; };
    const QuotaRow rows[] = {{"Machines virtuelles", "Vms"},
                             {"CPU", "Cpu"},
                             {"Mémoire", "Ram"},
                             {"Stockage", "Storage"},
                             {"Réseaux", "Networks"}};
    int gridRow = 0;
    for (const auto& row : rows) {
        auto* caption = ui::label(QString::fromUtf8(row.label), QStringLiteral("detailLabel"), quotas);
        auto* bar = new QProgressBar(quotas);
        bar->setObjectName(QStringLiteral("quota%1Bar").arg(QString::fromLatin1(row.key)));
        bar->setRange(0, 1000);
        bar->setValue(0);
        bar->setTextVisible(false);
        auto* value = ui::label(QStringLiteral("—"), QStringLiteral("tiny"), quotas);
        value->setObjectName(QStringLiteral("quota%1Value").arg(QString::fromLatin1(row.key)));
        value->setMinimumWidth(150);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        quotaGrid_->addWidget(caption, gridRow, 0);
        quotaGrid_->addWidget(bar, gridRow, 1);
        quotaGrid_->addWidget(value, gridRow, 2);
        ++gridRow;
    }
    quotaGrid_->setColumnStretch(1, 1);
    quotasLayout->addLayout(quotaGrid_);
    quotasLayout->addWidget(ui::label(
        QStringLiteral("Une consommation supérieure au quota est affichée telle quelle ; la console ne la corrige pas."),
        QStringLiteral("tiny"), quotas));
    layout->addWidget(quotas);

    auto* invoice = ui::card(this);
    auto* invoiceLayout = new QVBoxLayout(invoice);
    invoiceLayout->setContentsMargins(16, 14, 16, 14);
    invoiceLayout->setSpacing(8);
    auto* invoiceHeader = new QHBoxLayout;
    invoiceHeader->addWidget(ui::label(QStringLiteral("Facture vérifiable"), QStringLiteral("sectionTitle"), invoice));
    invoiceHeader->addStretch();
    from_ = new QDateTimeEdit(QDateTime::currentDateTime().addDays(-30), invoice);
    from_->setObjectName(QStringLiteral("invoiceFrom"));
    from_->setDisplayFormat(QStringLiteral("dd/MM/yyyy HH:mm"));
    from_->setCalendarPopup(true);
    to_ = new QDateTimeEdit(QDateTime::currentDateTime(), invoice);
    to_->setObjectName(QStringLiteral("invoiceTo"));
    to_->setDisplayFormat(QStringLiteral("dd/MM/yyyy HH:mm"));
    to_->setCalendarPopup(true);
    invoiceHeader->addWidget(ui::label(QStringLiteral("Du"), QStringLiteral("detailLabel"), invoice));
    invoiceHeader->addWidget(from_);
    invoiceHeader->addWidget(ui::label(QStringLiteral("au"), QStringLiteral("detailLabel"), invoice));
    invoiceHeader->addWidget(to_);
    auto* load = ui::button(QStringLiteral("Calculer"), QStringLiteral("secondary"), {}, invoice);
    load->setObjectName(QStringLiteral("invoiceLoadButton"));
    invoiceHeader->addWidget(load);
    auto* recompute = ui::button(QStringLiteral("Recalculer"), QStringLiteral("ghost"), {}, invoice);
    recompute->setObjectName(QStringLiteral("invoiceRecomputeButton"));
    invoiceHeader->addWidget(recompute);
    invoiceLayout->addLayout(invoiceHeader);
    invoiceLines_ = pages::makeTable(4, {QStringLiteral("DÉSIGNATION"), QStringLiteral("QUANTITÉ"),
                                          QStringLiteral("PRIX UNITAIRE"), QStringLiteral("MONTANT")}, invoice);
    invoiceLines_->setObjectName(QStringLiteral("invoiceLines"));
    invoiceLines_->setMinimumHeight(150);
    invoiceLayout->addWidget(invoiceLines_, 1);
    auto* totals = new QHBoxLayout;
    totals->setSpacing(14);
    const auto totalField = [&](const QString& caption, QLabel** target, const QString& objectName) {
        auto* box = ui::softPanel(invoice);
        auto* boxLayout = new QVBoxLayout(box);
        boxLayout->setContentsMargins(12, 8, 12, 8);
        boxLayout->setSpacing(1);
        boxLayout->addWidget(ui::label(caption, QStringLiteral("detailLabel"), box));
        auto* value = ui::label(QStringLiteral("—"), QStringLiteral("kpiValueSmall"), box);
        value->setObjectName(objectName);
        boxLayout->addWidget(value);
        totals->addWidget(box, 1);
        *target = value;
    };
    totalField(QStringLiteral("Sous-total"), &invoiceSubtotal_, QStringLiteral("invoiceSubtotal"));
    totalField(QStringLiteral("Taxe"), &invoiceTax_, QStringLiteral("invoiceTax"));
    totalField(QStringLiteral("Total · unités serveur"), &invoiceTotal_, QStringLiteral("invoiceTotal"));
    invoiceLayout->addLayout(totals);
    invoiceDigest_ = ui::label(QStringLiteral("Aucune facture chargée."), QStringLiteral("mono"), invoice);
    invoiceDigest_->setWordWrap(true);
    invoiceDigest_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    invoiceLayout->addWidget(invoiceDigest_);
    recomputeStatus_ = ui::label(QStringLiteral("Le recalcul indépendant compare la facture à la consommation."),
                                 QStringLiteral("tiny"), invoice);
    recomputeStatus_->setWordWrap(true);
    invoiceLayout->addWidget(recomputeStatus_);
    layout->addWidget(invoice, 1);

    connect(refresh, &QPushButton::clicked, this, &BillingPage::loadQuotas);
    connect(load, &QPushButton::clicked, this, &BillingPage::loadInvoice);
    connect(pdf, &QPushButton::clicked, this, &BillingPage::downloadPdf);
    connect(recompute, &QPushButton::clicked, this, &BillingPage::recompute);
}

void BillingPage::ensureLoaded() {
    if (!quotasLoaded_ && !quotasLoading_) loadQuotas();
    if (invoiceTotalValue_ < 0) loadInvoice();
}

void BillingPage::reset() {
    quotasLoaded_ = false;
    quotasLoading_ = false;
    invoiceTotalValue_ = -1;
    invoiceFrom_ = 0;
    invoiceTo_ = 0;
    for (const auto* key : { "Vms", "Cpu", "Ram", "Storage", "Networks" }) {
        if (auto* bar = findChild<QProgressBar*>(QStringLiteral("quota%1Bar").arg(QString::fromLatin1(key))))
            bar->setValue(0);
        if (auto* value = findChild<QLabel*>(QStringLiteral("quota%1Value").arg(QString::fromLatin1(key))))
            value->setText(QStringLiteral("—"));
    }
    quotaStatus_->setText(QStringLiteral("Quotas non chargés."));
    invoiceLines_->setRowCount(0);
    invoiceSubtotal_->setText(QStringLiteral("—"));
    invoiceTax_->setText(QStringLiteral("—"));
    invoiceTotal_->setText(QStringLiteral("—"));
    invoiceDigest_->setText(QStringLiteral("Aucune facture chargée."));
    recomputeStatus_->setText(QStringLiteral("Le recalcul indépendant compare la facture à la consommation."));
    recomputeStatus_->setProperty("tone", QStringLiteral("muted"));
    theme::repolish(recomputeStatus_);
}

void BillingPage::loadQuotas() {
    if (quotasLoading_) return;
    quotasLoading_ = true;
    quotaStatus_->setText(QStringLiteral("Lecture des quotas…"));
    api_.call(QStringLiteral("GET"), QStringLiteral("/quotas"), {},
              [this](QByteArray body, QString error) {
                  quotasLoading_ = false;
                  if (!error.isEmpty()) {
                      quotaStatus_->setText(error);
                      return;
                  }
                  applyQuotas(body);
                  if (api_.notify) api_.notify(QStringLiteral("Quotas et consommation chargés."), false);
              });
}

void BillingPage::applyQuotas(const QByteArray& body) {
    bool ok = false;
    const auto object = pages::parseObject(body, &ok);
    if (!ok) {
        quotaStatus_->setText(QStringLiteral("Réponse de quotas illisible."));
        return;
    }
    const auto quota = object.value(QStringLiteral("quota")).toObject();
    const auto usage = object.value(QStringLiteral("usage")).toObject();
    const auto update = [this](const QString& key, qint64 used, qint64 allowed, const QString& unit) {
        auto* bar = findChild<QProgressBar*>(QStringLiteral("quota%1Bar").arg(key));
        auto* value = findChild<QLabel*>(QStringLiteral("quota%1Value").arg(key));
        if (bar == nullptr || value == nullptr) return;
        int permille = 0;
        if (allowed > 0) permille = static_cast<int>(qBound<qint64>(0, used * 1000 / allowed, qint64(1000)));
        else if (used > 0) permille = 1000;
        bar->setValue(permille);
        bar->setProperty("tone", permille >= 900 ? QStringLiteral("danger")
                              : permille >= 700 ? QStringLiteral("warning")
                                                : QStringLiteral("success"));
        theme::repolish(bar);
        value->setText(allowed > 0 ? QStringLiteral("%1 / %2 %3")
                                         .arg(ui::groupDigits(used), ui::groupDigits(allowed), unit)
                                   : QStringLiteral("%1 %2 · quota illimité").arg(ui::groupDigits(used), unit));
    };
    update(QStringLiteral("Vms"),
           static_cast<qint64>(usage.value(QStringLiteral("vms")).toDouble()),
           static_cast<qint64>(quota.value(QStringLiteral("maxVms")).toDouble()), QStringLiteral("VM"));
    update(QStringLiteral("Cpu"),
           static_cast<qint64>(usage.value(QStringLiteral("cpuMilli")).toDouble()),
           static_cast<qint64>(quota.value(QStringLiteral("maxCpuMilli")).toDouble()), QStringLiteral("mCPU"));
    update(QStringLiteral("Ram"),
           static_cast<qint64>(usage.value(QStringLiteral("ramMiB")).toDouble()),
           static_cast<qint64>(quota.value(QStringLiteral("maxRamMiB")).toDouble()), QStringLiteral("MiB"));
    update(QStringLiteral("Storage"),
           static_cast<qint64>(usage.value(QStringLiteral("storageMiB")).toDouble()),
           static_cast<qint64>(quota.value(QStringLiteral("maxStorageMiB")).toDouble()), QStringLiteral("MiB"));
    update(QStringLiteral("Networks"),
           static_cast<qint64>(usage.value(QStringLiteral("networks")).toDouble()),
           static_cast<qint64>(quota.value(QStringLiteral("maxNetworks")).toDouble()), QStringLiteral("réseau(x)"));
    quotasLoaded_ = true;
    quotaStatus_->setText(QStringLiteral("Consommation observée · dépense : %1 unités")
                              .arg(ui::groupDigits(static_cast<qint64>(usage.value(QStringLiteral("spent")).toDouble()))));
}

void BillingPage::loadInvoice() {
    const auto from = from_->dateTime().toMSecsSinceEpoch();
    const auto to = to_->dateTime().toMSecsSinceEpoch();
    if (from < 0 || to <= from) {
        recomputeStatus_->setText(QStringLiteral("La période doit être positive et croissante."));
        return;
    }
    invoiceDigest_->setText(QStringLiteral("Calcul de la facture sur la période demandée…"));
    api_.call(QStringLiteral("GET"), QStringLiteral("/billing/invoice"),
              QJsonObject{{QStringLiteral("from"), from}, {QStringLiteral("to"), to}},
              [this, from, to](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      invoiceDigest_->setText(error);
                      return;
                  }
                  bool ok = false;
                  const auto object = pages::parseObject(body, &ok);
                  if (!ok || !object.contains(QStringLiteral("total"))) {
                      invoiceDigest_->setText(QStringLiteral("Réponse de facture illisible."));
                      return;
                  }
                  applyInvoice(body);
                  invoiceFrom_ = from;
                  invoiceTo_ = to;
              });
}

void BillingPage::applyInvoice(const QByteArray& body) {
    bool ok = false;
    const auto object = pages::parseObject(body, &ok);
    if (!ok) return;
    const auto lines = object.value(QStringLiteral("lines")).toArray();
    invoiceLines_->setRowCount(lines.size());
    for (int row = 0; row < lines.size(); ++row) {
        const auto line = lines.at(row).toObject();
        const auto quantity = static_cast<qint64>(line.value(QStringLiteral("quantity")).toDouble());
        const auto unitPrice = static_cast<qint64>(line.value(QStringLiteral("unitPrice")).toDouble());
        const auto amount = static_cast<qint64>(line.value(QStringLiteral("amount")).toDouble());
        pages::setCell(invoiceLines_, row, 0, line.value(QStringLiteral("label")).toString());
        pages::setCell(invoiceLines_, row, 1, ui::groupDigits(quantity));
        pages::setCell(invoiceLines_, row, 2, ui::groupDigits(unitPrice));
        pages::setCell(invoiceLines_, row, 3, ui::groupDigits(amount));
    }
    const auto subtotal = static_cast<qint64>(object.value(QStringLiteral("subtotal")).toDouble());
    const auto tax = static_cast<qint64>(object.value(QStringLiteral("tax")).toDouble());
    const auto total = static_cast<qint64>(object.value(QStringLiteral("total")).toDouble());
    invoiceTotalValue_ = total;
    invoiceSubtotal_->setText(ui::groupDigits(subtotal));
    invoiceTax_->setText(ui::groupDigits(tax));
    invoiceTotal_->setText(ui::groupDigits(total));
    const auto digest = object.value(QStringLiteral("verificationDigest")).toString();
    invoiceDigest_->setText(QStringLiteral("Empreinte de vérification : %1").arg(digest.isEmpty()
                                                                                   ? QStringLiteral("non fournie")
                                                                                   : digest));
    recomputeStatus_->setText(QStringLiteral("Facture calculée sur %1 ligne(s).")
                                  .arg(lines.size()));
}

void BillingPage::downloadPdf() {
    const auto from = from_->dateTime().toMSecsSinceEpoch();
    const auto to = to_->dateTime().toMSecsSinceEpoch();
    if (from < 0 || to <= from) {
        recomputeStatus_->setText(QStringLiteral("La période doit être positive et croissante."));
        return;
    }
    api_.call(QStringLiteral("GET"), QStringLiteral("/billing/invoice.pdf"),
              QJsonObject{{QStringLiteral("from"), from}, {QStringLiteral("to"), to}},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      recomputeStatus_->setText(error);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  const auto encoded = object.value(QStringLiteral("pdfBase64")).toVariant().toByteArray();
                  const auto bytes = QByteArray::fromBase64(encoded);
                  if (!bytes.startsWith("%PDF")) {
                      recomputeStatus_->setText(QStringLiteral("Le service n’a pas renvoyé un PDF valide."));
                      return;
                  }
                  const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("Enregistrer la facture"),
                                                                 QStringLiteral("nimbus-facture.pdf"),
                                                                 QStringLiteral("PDF (*.pdf)"));
                  if (path.isEmpty()) return;
                  QFile file(path);
                  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size()) {
                      recomputeStatus_->setText(QStringLiteral("Impossible d’écrire la facture PDF."));
                      return;
                  }
                  recomputeStatus_->setText(QStringLiteral("Facture PDF enregistrée : %1").arg(path));
              });
}

void BillingPage::recompute() {
    const auto from = invoiceFrom_ > 0 ? invoiceFrom_ : from_->dateTime().toMSecsSinceEpoch();
    const auto to = invoiceTo_ > 0 ? invoiceTo_ : to_->dateTime().toMSecsSinceEpoch();
    if (to <= from) {
        recomputeStatus_->setText(QStringLiteral("Calculez d’abord une facture sur une période valide."));
        return;
    }
    recomputeStatus_->setText(QStringLiteral("Recalcul indépendant en cours…"));
    api_.call(QStringLiteral("GET"), QStringLiteral("/billing/recompute"),
              QJsonObject{{QStringLiteral("from"), from}, {QStringLiteral("to"), to}},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      recomputeStatus_->setText(error);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  const auto total = static_cast<qint64>(object.value(QStringLiteral("total")).toDouble());
                  if (invoiceTotalValue_ >= 0 && total == invoiceTotalValue_) {
                      recomputeStatus_->setText(QStringLiteral("Concordant · le recalcul indépendant donne %1 unités.")
                                                    .arg(ui::groupDigits(total)));
                      recomputeStatus_->setProperty("tone", QStringLiteral("success"));
                  } else {
                      recomputeStatus_->setText(QStringLiteral("Écart détecté · facture %1 unités, recalcul %2 unités.")
                                                    .arg(ui::groupDigits(invoiceTotalValue_), ui::groupDigits(total)));
                      recomputeStatus_->setProperty("tone", QStringLiteral("danger"));
                  }
                  theme::repolish(recomputeStatus_);
              });
}

}  // namespace nimbus::console
