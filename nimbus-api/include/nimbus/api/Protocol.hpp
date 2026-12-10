#pragma once

#include <QByteArray>
#include <map>
#include <variant>
#include <vector>
#include "nimbus/contracts/Api.hpp"

namespace nimbus::api {
// Integer-preserving bounded JSON, not Qt's double-based JSON representation.
struct Json {
    using Object = std::map<QByteArray, Json>;
    using Array = std::vector<Json>;
    std::variant<std::nullptr_t, bool, std::int64_t, QByteArray, Object, Array> value{nullptr};
    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool v) : value(v) {}
    Json(std::int64_t v) : value(v) {}
    Json(int v) : value(std::int64_t(v)) {}
    Json(QByteArray v) : value(std::move(v)) {}
    Json(const char* v) : value(QByteArray(v)) {}
    Json(Object v) : value(std::move(v)) {}
    Json(Array v) : value(std::move(v)) {}
    const Object* object() const { return std::get_if<Object>(&value); }
    const QByteArray* string() const { return std::get_if<QByteArray>(&value); }
    const std::int64_t* integer() const { return std::get_if<std::int64_t>(&value); }
};
bool parse(const QByteArray& bytes, Json& result);
// Client responses only: larger aggregate field budget, identical other bounds.
bool parseResponse(const QByteArray& bytes, Json& result);
QByteArray canonical(const Json& value);
QByteArray hmac(const QByteArray& secret, const QByteArray& bytes);
bool equalSignature(const QByteArray& expected, const QByteArray& supplied);
QByteArray randomNonce();
QByteArray signedBytes(const Json::Object& envelope);
QByteArray frame(const QByteArray& bytes);
constexpr std::uint32_t MaxFrame = 1048576;
}
