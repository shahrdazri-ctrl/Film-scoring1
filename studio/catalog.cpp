// Export UI metadata from the same parameter definitions and patch library as the DAW.
#include "strata/patch.h"
#include <iomanip>
#include <iostream>

int main() {
    using namespace strata;
    using std::cout;
    using std::quoted;
    cout << std::setprecision(9) << R"({"params":[)";
    bool first = true;
    for (const auto& p : parameters) {
        if (!first)
            cout << ',';
        first = false;
        cout << R"({"key":)" << quoted(p.key) << R"(,"group":)" << quoted(p.group) << R"(,"name":)"
             << quoted(p.name) << R"(,"init":)" << p.initial << R"(,"choices":)" << quoted(p.choices)
             << R"(,"help":)" << quoted(p.help) << '}';
    }
    cout << R"(],"presets":[)";
    first = true;
    for (const auto& preset : factory()) {
        if (!first)
            cout << ',';
        first = false;
        cout << R"({"name":)" << quoted(preset.name) << R"(,"role":)" << quoted(preset.role)
             << R"(,"description":)" << quoted(preset.description) << R"(,"root":)" << preset.root
             << R"(,"values":[)";
        for (int i = 0; i < parameterCount; ++i) {
            if (i)
                cout << ',';
            cout << preset.patch.values[i];
        }
        cout << "]}";
    }
    cout << "]}\n";
}
