#pragma once

#include <cerrno>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <string>

struct IngestReading {
    std::string source;
    std::string metric;
    double value = 0.0;
};

namespace http_ingest_detail {

inline int hexDigit(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

inline bool decodeComponent(const std::string& input, std::string& output) {
    output.clear();
    for (std::size_t i = 0; i < input.size(); ++i) {
        const char ch = input[i];
        if (ch == '+') {
            output.push_back(' ');
        } else if (ch == '%') {
            if (i + 2 >= input.size()) {
                return false;
            }
            const int high = hexDigit(input[i + 1]);
            const int low = hexDigit(input[i + 2]);
            if (high < 0 || low < 0) {
                return false;
            }
            output.push_back(static_cast<char>((high << 4) | low));
            i += 2;
        } else {
            output.push_back(ch);
        }
    }
    return true;
}

inline bool validName(const std::string& name) {
    if (name.empty() || name.size() > 64) {
        return false;
    }
    for (char ch : name) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (!std::isalnum(byte) && ch != '.' && ch != '_' && ch != '-' &&
            ch != ':') {
            return false;
        }
    }
    return true;
}

inline bool parseDouble(const std::string& text, double& value) {
    if (text.empty()) {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const double parsed = std::strtod(text.c_str(), &end);
    if (errno == ERANGE || end == text.c_str() || *end != '\0' ||
        !std::isfinite(parsed)) {
        return false;
    }
    value = parsed;
    return true;
}

}  // namespace http_ingest_detail

// Form body: source=http.sensor&metric=temperature&value=26.5
inline bool parseIngestBody(const std::string& body, IngestReading& out) {
    if (body.empty()) {
        return false;
    }

    std::string source;
    std::string metric;
    std::string value_text;
    bool have_source = false;
    bool have_metric = false;
    bool have_value = false;

    std::size_t begin = 0;
    while (begin < body.size()) {
        const std::size_t amp = body.find('&', begin);
        const std::size_t end = (amp == std::string::npos) ? body.size() : amp;
        if (end == begin) {
            return false;
        }

        std::string part = body.substr(begin, end - begin);
        const std::size_t eq = part.find('=');
        if (eq == std::string::npos || eq == 0) {
            return false;
        }

        std::string key;
        std::string value;
        if (!http_ingest_detail::decodeComponent(part.substr(0, eq), key) ||
            !http_ingest_detail::decodeComponent(part.substr(eq + 1), value)) {
            return false;
        }

        if (key == "source") {
            if (have_source) {
                return false;
            }
            have_source = true;
            source = value;
        } else if (key == "metric") {
            if (have_metric) {
                return false;
            }
            have_metric = true;
            metric = value;
        } else if (key == "value") {
            if (have_value) {
                return false;
            }
            have_value = true;
            value_text = value;
        }
        // Unknown form fields are ignored for forward compatibility.

        if (amp == std::string::npos) {
            break;
        }
        begin = amp + 1;
        if (begin == body.size()) {
            return false;
        }
    }

    if (!have_source || !have_metric || !have_value) {
        return false;
    }
    if (!http_ingest_detail::validName(source) ||
        !http_ingest_detail::validName(metric)) {
        return false;
    }

    double value = 0.0;
    if (!http_ingest_detail::parseDouble(value_text, value)) {
        return false;
    }

    out.source = source;
    out.metric = metric;
    out.value = value;
    return true;
}