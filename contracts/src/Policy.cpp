#include "nimbus/contracts/Policy.hpp"

#include <QJsonArray>
#include <QString>

namespace nimbus::contracts {

const char* toString(Effect effect) noexcept {
    return effect == Effect::Allow ? "Allow" : "Deny";
}

const char* toString(ConditionKind kind) noexcept {
    switch (kind) {
        case ConditionKind::None: return "none";
        case ConditionKind::SourceAddress: return "sourceAddress";
        case ConditionKind::TimeWindow: return "timeWindow";
        case ConditionKind::ResourceTag: return "resourceTag";
        case ConditionKind::MfaRequired: return "mfaRequired";
        case ConditionKind::MaxResources: return "maxResources";
    }
    return "none";
}

QJsonObject PolicyDocument::toJson() const {
    QJsonObject root;
    root.insert(QStringLiteral("version"), QString::fromStdString(version));
    root.insert(QStringLiteral("id"), QString::fromStdString(id.toString()));
    root.insert(QStringLiteral("name"), QString::fromStdString(name));
    root.insert(QStringLiteral("tenant"), QString::fromStdString(tenant.toString()));

    QJsonArray statementArray;
    for (const auto& statement : statements) {
        QJsonObject item;
        item.insert(QStringLiteral("sid"), QString::fromStdString(statement.sid));
        item.insert(QStringLiteral("effect"), QString::fromStdString(toString(statement.effect)));

        QJsonArray actions;
        for (const auto& action : statement.actions) {
            actions.append(QString::fromStdString(action));
        }
        QJsonArray resources;
        for (const auto& resource : statement.resources) {
            resources.append(QString::fromStdString(resource));
        }
        QJsonArray conditions;
        for (const auto& condition : statement.conditions) {
            QJsonObject c;
            c.insert(QStringLiteral("kind"), QString::fromStdString(toString(condition.kind)));
            c.insert(QStringLiteral("key"), QString::fromStdString(condition.key));
            c.insert(QStringLiteral("value"), QString::fromStdString(condition.value));
            conditions.append(c);
        }
        item.insert(QStringLiteral("actions"), actions);
        item.insert(QStringLiteral("resources"), resources);
        item.insert(QStringLiteral("conditions"), conditions);
        statementArray.append(item);
    }
    root.insert(QStringLiteral("statements"), statementArray);
    return root;
}

}  // namespace nimbus::contracts
