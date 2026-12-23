#include "core/Json.h"

#include <cmath>

namespace bitlody {

namespace {

bool isFlat(const Json& v) {
    if (!v.is_array()) return false;
    for (const auto& e : v)
        if (e.is_structured() && !e.empty()) return false;
    return true;
}

void write(const Json& v, std::string& out, int indent) {
    const std::string pad(static_cast<std::size_t>(indent) * 2, ' ');
    const std::string padIn(static_cast<std::size_t>(indent + 1) * 2, ' ');
    if (v.is_object() && !v.empty()) {
        out += "{\n";
        bool first = true;
        for (auto it = v.begin(); it != v.end(); ++it) {
            if (!first) out += ",\n";
            first = false;
            out += padIn + Json(it.key()).dump() + ": ";
            write(it.value(), out, indent + 1);
        }
        out += "\n" + pad + "}";
    } else if (v.is_array() && !v.empty() && !isFlat(v)) {
        out += "[\n";
        bool first = true;
        for (const auto& e : v) {
            if (!first) out += ",\n";
            first = false;
            out += padIn;
            write(e, out, indent + 1);
        }
        out += "\n" + pad + "]";
    } else if (v.is_array() && !v.empty()) {
        out += "[";
        bool first = true;
        for (const auto& e : v) {
            if (!first) out += ", ";
            first = false;
            out += e.dump(-1, ' ', false, Json::error_handler_t::replace);
        }
        out += "]";
    } else {
        out += v.dump(-1, ' ', false, Json::error_handler_t::replace);
    }
}

}  // namespace

std::string prettyJson(const Json& value) {
    std::string out;
    write(value, out, 0);
    out += "\n";
    return out;
}

double roundTo(double value, int digits) {
    const double p = std::pow(10.0, digits);
    const double r = std::round(value * p) / p;
    return r == 0.0 ? 0.0 : r;   // no "-0.0"
}

}  // namespace bitlody
