#include "nimbus/console/Pages.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

QLabel* bullet(const QString& text, QWidget* parent) {
    auto* label = ui::label(QStringLiteral("•   ") + text, QStringLiteral("loginBullet"), parent);
    label->setWordWrap(true);
    return label;
}

}  // namespace

LoginPage::LoginPage(quint16 port, const QByteArray& keyId, const QByteArray& secretHex,
                     QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("loginRoot"));
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* brand = new QFrame(this);
    brand->setObjectName(QStringLiteral("loginBrandPanel"));
    brand->setMinimumWidth(430);
    brand->setMaximumWidth(680);
    auto* brandLayout = new QVBoxLayout(brand);
    brandLayout->setContentsMargins(56, 46, 56, 38);
    brandLayout->setSpacing(14);

    auto* identity = new QHBoxLayout;
    identity->setSpacing(12);
    auto* mark = new QLabel(brand);
    mark->setPixmap(QPixmap(QStringLiteral(":/assets/brand/logo-mark.svg"))
                        .scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    mark->setFixedSize(44, 44);
    identity->addWidget(mark);
    auto* names = new QVBoxLayout;
    names->setSpacing(1);
    names->addWidget(ui::label(QStringLiteral("Nimbus"), QStringLiteral("brandNameLight"), brand));
    names->addWidget(ui::label(QStringLiteral("CLOUD CONTROL PLATFORM"), QStringLiteral("brandTagLight"), brand));
    identity->addLayout(names);
    identity->addStretch();
    brandLayout->addLayout(identity);
    brandLayout->addStretch();

    auto* slogan = ui::label(QStringLiteral("Complex infrastructure.\nSimple control."),
                             QStringLiteral("loginSlogan"), brand);
    slogan->setWordWrap(true);
    brandLayout->addWidget(slogan);
    auto* lead = ui::label(QStringLiteral("Pilotez vos ressources, identités et secrets depuis une console locale, "
                                         "auditée et entièrement hors ligne."),
                           QStringLiteral("loginLead"), brand);
    lead->setWordWrap(true);
    brandLayout->addWidget(lead);
    brandLayout->addSpacing(10);
    brandLayout->addWidget(bullet(QStringLiteral("Isolation stricte du locataire et des politiques"), brand));
    brandLayout->addWidget(bullet(QStringLiteral("Journal durable, rejeu idempotent des commandes"), brand));
    brandLayout->addWidget(bullet(QStringLiteral("Secrets chiffrés, jamais affichés dans les journaux"), brand));
    brandLayout->addStretch();

    auto* illustration = new QLabel(brand);
    illustration->setPixmap(QPixmap(QStringLiteral(":/assets/brand/login-illustration.svg"))
                                .scaled(430, 270, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    illustration->setAlignment(Qt::AlignCenter);
    brandLayout->addWidget(illustration, 0, Qt::AlignHCenter);
    auto* local = ui::label(QStringLiteral("100 % local  ·  hors ligne  ·  plan de contrôle simulé"),
                            QStringLiteral("loginBullet"), brand);
    local->setAlignment(Qt::AlignCenter);
    brandLayout->addWidget(local);
    root->addWidget(brand, 5);

    auto* formSide = new QWidget(this);
    formSide->setObjectName(QStringLiteral("pageCanvas"));
    auto* formLayout = new QVBoxLayout(formSide);
    formLayout->setContentsMargins(48, 40, 48, 40);
    formLayout->addStretch();
    auto* card = ui::card(formSide, QStringLiteral("loginCard"));
    card->setMaximumWidth(430);
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(32, 30, 32, 28);
    cardLayout->setSpacing(6);
    cardLayout->addWidget(ui::label(QStringLiteral("CONNEXION SÉCURISÉE"), QStringLiteral("eyebrow"), card));
    cardLayout->addWidget(ui::label(QStringLiteral("Bienvenue sur Nimbus"), QStringLiteral("loginCardTitle"), card));
    auto* hint = ui::label(QStringLiteral("Ouvrez une session signée avec le service local. "
                                         "La clé et le secret ne quittent pas cette machine."),
                           QStringLiteral("loginCardHint"), card);
    hint->setWordWrap(true);
    cardLayout->addWidget(hint);
    cardLayout->addSpacing(18);

    const auto field = [&](const QString& caption, const QString& objectName,
                           const QString& placeholder) {
        cardLayout->addWidget(ui::label(caption, QStringLiteral("detailLabel"), card));
        auto* input = new QLineEdit(card);
        input->setObjectName(objectName);
        input->setPlaceholderText(placeholder);
        input->setMinimumHeight(38);
        cardLayout->addWidget(input);
        cardLayout->addSpacing(12);
        return input;
    };
    portInput_ = field(QStringLiteral("Port du service"), QStringLiteral("portInput"),
                       QStringLiteral("4545"));
    portInput_->setText(QString::number(port));
    portInput_->setMaximumWidth(130);
    keyInput_ = field(QStringLiteral("Identifiant de clé"), QStringLiteral("keyInput"),
                      QStringLiteral("fourni par l’administrateur"));
    keyInput_->setText(QString::fromUtf8(keyId));
    keyInput_->setMaxLength(128);
    secretInput_ = field(QStringLiteral("Secret de signature · hexadécimal"),
                         QStringLiteral("secretInput"), QStringLiteral("64 à 256 caractères hexadécimaux"));
    secretInput_->setEchoMode(QLineEdit::Password);
    secretInput_->setText(QString::fromLatin1(secretHex));

    connectButton_ = ui::button(QStringLiteral("Se connecter"), QStringLiteral("primary"),
                                QStringLiteral("lock"), card);
    connectButton_->setObjectName(QStringLiteral("connectButton"));
    connectButton_->setMinimumHeight(40);
    connectButton_->setDefault(true);
    cardLayout->addWidget(connectButton_);
    cardLayout->addSpacing(8);
    status_ = ui::label(QStringLiteral("Connexion requise pour charger des données réelles."),
                        QStringLiteral("loginStatus"), card);
    status_->setWordWrap(true);
    cardLayout->addWidget(status_);
    cardLayout->addSpacing(4);
    auto* footnote = ui::label(QStringLiteral("Aucun secret n’est enregistré. La signature HMAC reste en mémoire "
                                              "jusqu’à la fermeture de la session."),
                               QStringLiteral("tiny"), card);
    footnote->setWordWrap(true);
    cardLayout->addWidget(footnote);
    formLayout->addWidget(card, 0, Qt::AlignHCenter);
    formLayout->addStretch();
    root->addWidget(formSide, 6);

    connect(connectButton_, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const auto port = portInput_->text().trimmed().toUShort(&ok);
        if (onSubmit) onSubmit(ok ? port : 0, keyInput_->text().trimmed(), secretInput_->text().trimmed());
    });
}

void LoginPage::setStatus(const QString& text, bool error) {
    if (status_ == nullptr) return;
    status_->setText(text);
    status_->setProperty("tone", error ? QStringLiteral("error") : QStringLiteral("success"));
    theme::repolish(status_);
}

void LoginPage::setBusy(bool busy) {
    connectButton_->setEnabled(!busy);
    connectButton_->setText(busy ? QStringLiteral("Connexion en cours…") : QStringLiteral("Se connecter"));
}

}  // namespace nimbus::console
