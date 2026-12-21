#pragma once

#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>

namespace harness {

inline std::string jsonBool(bool value) {
    return value ? "true" : "false";
}

inline std::string jsonNumber(double value, int precision = 8) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::ostringstream out;
    out << std::setprecision(precision) << value;
    std::string s = out.str();
    if (s == "-0") {
        s = "0";
    }
    return s;
}

inline std::string jsonString(const std::string& value) {
    std::ostringstream out;
    out << '"';
    for (char c : value) {
        switch (c) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                    << static_cast<int>(static_cast<unsigned char>(c)) << std::dec;
            } else {
                out << c;
            }
            break;
        }
    }
    out << '"';
    return out.str();
}

// Command entry points. Each returns 0 on success.
int runRender(const std::string& outDir);
int runVerify(const std::string& outFile);
int runBench(const std::string& outFile);
int runProfile(const std::string& outFile);

} // namespace harness
